// Standalone companion for Antigravity Quick Switcher.
// Reads local config.json, cli_bindings.json & pending_handoff.json, writes VS Code globalState for handoff deduplication,
// runs read-only `agy usage --json` (and `agy login --status` when needed) while the desktop app is closed,
// and launches AntigravityQuickSwitcher.exe on user click.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { spawn } = require("child_process");

const STALE_CONFIG_MS = 60 * 1000;
const CLI_POLL_COOLDOWN_MS = 60 * 1000;
const CLI_USAGE_TIMEOUT_MS = 12 * 1000;
const CLI_LOGIN_TIMEOUT_MS = 8 * 1000;

function maskEmail(email) {
  if (!email || typeof email !== "string") return "";
  const e = email.trim();
  const at = e.indexOf("@");
  if (at <= 0 || at + 1 >= e.length) return e;
  const local = e.slice(0, at);
  const domain = e.slice(at);
  if (local.includes("*")) return e;
  if (local.length <= 2) return local.slice(0, 1) + "***" + domain;
  if (local.length <= 4) return local.slice(0, 2) + "***" + domain;
  if (local.length <= 6) {
    return local.slice(0, 2) + "*".repeat(Math.max(2, local.length - 3)) + local.slice(-1) + domain;
  }
  const stars = "*".repeat(Math.max(3, Math.min(local.length - 5, 8)));
  return local.slice(0, 3) + stars + local.slice(-2) + domain;
}

function getStorageDir() {
  const localAppData = process.env.LOCALAPPDATA || "";
  return path.join(localAppData, "AntigravityQuickSwitcher");
}

function readJsonSafe(filePath) {
  try {
    if (!fs.existsSync(filePath)) return null;
    return JSON.parse(fs.readFileSync(filePath, "utf8"));
  } catch {
    return null;
  }
}

function loadState() {
  const dir = getStorageDir();
  const cfgPath = path.join(dir, "config.json");
  let configMtimeMs = 0;
  try {
    if (fs.existsSync(cfgPath)) {
      configMtimeMs = fs.statSync(cfgPath).mtimeMs || 0;
    }
  } catch {
    configMtimeMs = 0;
  }
  const cfg = readJsonSafe(cfgPath) || { profiles: [] };
  const binds = readJsonSafe(path.join(dir, "cli_bindings.json")) || {};
  const map = binds.bindings || binds || {};
  const profiles = Array.isArray(cfg.profiles) ? cfg.profiles : [];
  const activeId = cfg.last_selected_profile_id || "";
  const active = profiles.find((p) => p.id === activeId) || profiles[0] || null;
  const capturedAtEpoch = (active && active.quota && typeof active.quota.captured_at_epoch === "number")
    ? active.quota.captured_at_epoch
    : 0;
  return {
    activeId,
    profiles,
    bindings: map,
    configMtimeMs,
    capturedAtEpoch,
  };
}

function isConfigStale(st, nowMs) {
  if (!st || !st.configMtimeMs) return true;
  return (nowMs - st.configMtimeMs) > STALE_CONFIG_MS;
}

function formatSavedTime(st) {
  const ms = (st && st.capturedAtEpoch > 0)
    ? st.capturedAtEpoch * 1000
    : ((st && st.configMtimeMs > 0) ? st.configMtimeMs : 0);
  if (!ms) return "";
  try {
    return new Date(ms).toLocaleTimeString();
  } catch {
    return "";
  }
}

function findInPath(names) {
  const pathEnv = process.env.PATH || process.env.Path || "";
  const dirs = pathEnv.split(path.delimiter).filter(Boolean);
  for (const dir of dirs) {
    for (const name of names) {
      const candidate = path.join(dir, name);
      try {
        if (fs.existsSync(candidate) && fs.statSync(candidate).isFile()) {
          return candidate;
        }
      } catch {}
    }
  }
  return null;
}

function findAgyExecutable() {
  if (process.platform === "win32") {
    const inPath = findInPath(["agy.exe", "agy.cmd"]);
    if (inPath) return inPath;
    const la = process.env.LOCALAPPDATA || "";
    const up = process.env.USERPROFILE || "";
    const candidates = [
      la ? path.join(la, "agy", "bin", "agy.exe") : "",
      la ? path.join(la, "Programs", "Antigravity IDE", "bin", "agy.cmd") : "",
      la ? path.join(la, "Programs", "Antigravity IDE", "resources", "app", "bin", "agy.cmd") : "",
      up ? path.join(up, ".antigravity", "bin", "agy.exe") : "",
    ].filter(Boolean);
    for (const c of candidates) {
      try {
        if (fs.existsSync(c) && fs.statSync(c).isFile()) return c;
      } catch {}
    }
    return null;
  }
  return findInPath(["agy"]);
}

function execAgy(exe, args, timeoutMs) {
  return new Promise((resolve) => {
    if (!exe) {
      resolve({ ok: false, stdout: "", found: false, timedOut: false });
      return;
    }
    let settled = false;
    const finish = (res) => {
      if (settled) return;
      settled = true;
      if (timer) clearTimeout(timer);
      resolve(res);
    };

    let cmd = exe;
    let spawnArgs = args;
    const opts = {
      windowsHide: true,
      stdio: ["ignore", "pipe", "ignore"],
    };

    if (process.platform === "win32" && /\.(cmd|bat)$/i.test(exe)) {
      if (/[&|;<>^%"\r\n]/.test(exe) || !args.every((a) => /^[A-Za-z0-9_-]+$/.test(a))) {
        finish({ ok: false, stdout: "", found: false, timedOut: false });
        return;
      }
      cmd = process.env.COMSPEC || "cmd.exe";
      spawnArgs = ["/d", "/s", "/c", `"${exe}" ${args.join(" ")}`];
      opts.windowsVerbatimArguments = true;
    }

    let child;
    try {
      child = spawn(cmd, spawnArgs, opts);
    } catch {
      finish({ ok: false, stdout: "", found: false, timedOut: false });
      return;
    }

    let stdout = "";
    if (child.stdout) {
      child.stdout.on("data", (chunk) => {
        if (stdout.length < 256 * 1024) {
          stdout += chunk.toString("utf8");
        }
      });
    }

    const timer = setTimeout(() => {
      try { child.kill(); } catch {}
      finish({ ok: false, stdout: "", found: true, timedOut: true });
    }, timeoutMs);

    child.on("error", () => {
      finish({ ok: false, stdout: "", found: false, timedOut: false });
    });

    child.on("close", (code) => {
      finish({ ok: code === 0, stdout, found: true, timedOut: false });
    });
  });
}

function parseAgyLoginEmail(raw) {
  const m = String(raw || "").match(/([A-Za-z0-9._%+\-*]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,})/);
  return m ? m[1].trim().toLowerCase() : "";
}

function extractPctFromObj(obj) {
  if (!obj || typeof obj !== "object") return -1;
  const pctKeys = [
    "remaining_pct", "remainingPercent", "remainingPercentage",
    "percentRemaining", "remaining", "pct", "percent",
  ];
  for (const k of pctKeys) {
    const v = obj[k];
    if (typeof v === "number" && Number.isFinite(v)) {
      if (k === "remaining" && v >= 0 && v <= 1) {
        return Math.max(0, Math.min(100, Math.round(v * 100)));
      }
      if (v >= 0 && v <= 100) {
        return Math.max(0, Math.min(100, Math.round(v)));
      }
    }
  }
  const fracKeys = ["remainingFraction", "remaining_fraction", "fractionRemaining"];
  for (const k of fracKeys) {
    const v = obj[k];
    if (typeof v === "number" && Number.isFinite(v) && v >= 0 && v <= 1) {
      return Math.max(0, Math.min(100, Math.round(v * 100)));
    }
  }
  return -1;
}

function parseAgyUsage(raw) {
  const out = { ok: false, weeklyPct: -1, fiveHourPct: -1 };
  if (!raw || typeof raw !== "string") return out;
  const firstBrace = raw.indexOf("{");
  if (firstBrace < 0) return out;
  let root;
  try {
    root = JSON.parse(raw.slice(firstBrace));
  } catch {
    return out;
  }
  if (!root || typeof root !== "object") return out;

  const parseGroups = (groups) => {
    if (!Array.isArray(groups)) return;
    for (const grp of groups) {
      const buckets = grp && Array.isArray(grp.buckets) ? grp.buckets : [];
      for (const b of buckets) {
        if (!b || typeof b !== "object") continue;
        const tag = `${b.window || ""} ${b.id || ""} ${b.name || ""}`.toLowerCase();
        if (tag.includes("week") && out.weeklyPct < 0) {
          out.weeklyPct = extractPctFromObj(b);
        } else if (
          (tag.includes("5h") || tag.includes("five") || tag.includes("5-hour") || tag.includes("5 hour")) &&
          out.fiveHourPct < 0
        ) {
          out.fiveHourPct = extractPctFromObj(b);
        }
      }
    }
  };

  if (root.command && root.command.data) parseGroups(root.command.data.groups);
  if (root.data) parseGroups(root.data.groups);
  parseGroups(root.groups);

  for (const wk of ["weekly", "weeklyLimit", "weekly_limit", "weeklyQuota"]) {
    if (root[wk] && typeof root[wk] === "object" && out.weeklyPct < 0) {
      out.weeklyPct = extractPctFromObj(root[wk]);
      break;
    }
  }
  for (const fk of ["fiveHour", "five_hour", "fiveHourLimit", "five_hour_limit", "fiveHourQuota"]) {
    if (root[fk] && typeof root[fk] === "object" && out.fiveHourPct < 0) {
      out.fiveHourPct = extractPctFromObj(root[fk]);
      break;
    }
  }

  for (const ak of ["quotas", "modelGroups", "model_groups", "models"]) {
    const arr = root[ak];
    if (!Array.isArray(arr)) continue;
    for (const item of arr) {
      if (!item || typeof item !== "object") continue;
      const name = `${item.name || ""} ${item.group || ""} ${item.window || ""} ${item.type || ""}`.toLowerCase();
      if (item.weekly && typeof item.weekly === "object" && out.weeklyPct < 0) {
        out.weeklyPct = extractPctFromObj(item.weekly);
      }
      if (item.fiveHour && typeof item.fiveHour === "object" && out.fiveHourPct < 0) {
        out.fiveHourPct = extractPctFromObj(item.fiveHour);
      }
      if (item.five_hour && typeof item.five_hour === "object" && out.fiveHourPct < 0) {
        out.fiveHourPct = extractPctFromObj(item.five_hour);
      }
      if (name.includes("week") && out.weeklyPct < 0) {
        out.weeklyPct = extractPctFromObj(item);
      } else if ((name.includes("5") || name.includes("five")) && out.fiveHourPct < 0) {
        out.fiveHourPct = extractPctFromObj(item);
      }
    }
  }

  out.ok = out.weeklyPct >= 0 || out.fiveHourPct >= 0;
  return out;
}

function getProfileQuota(profile) {
  const q = (profile && profile.quota) ? profile.quota : {};
  return {
    wk: (q.weekly && typeof q.weekly.remaining_pct === "number") ? q.weekly.remaining_pct : -1,
    fh: (q.five_hour && typeof q.five_hour.remaining_pct === "number") ? q.five_hour.remaining_pct : -1,
  };
}

function fmtPct(v) {
  return typeof v === "number" && v >= 0 ? `${v}%` : "—";
}

function isValidSwitcherExe(exePath) {
  if (!exePath || typeof exePath !== "string") return false;
  if (!path.isAbsolute(exePath)) return false;
  return path.basename(exePath).toLowerCase() === "antigravityquickswitcher.exe";
}

function launchSwitcherApp(profileId) {
  const cfgPath = vscode.workspace.isTrusted
    ? (vscode.workspace.getConfiguration("aqsCompanion").get("exePath") || "")
    : "";
  const candidates = [
    isValidSwitcherExe(cfgPath) ? cfgPath : "",
    path.join(process.env.LOCALAPPDATA || "", "Programs", "Antigravity Quick Switcher", "AntigravityQuickSwitcher.exe"),
    path.join(process.env.LOCALAPPDATA || "", "Programs", "AntigravityQuickSwitcher", "AntigravityQuickSwitcher.exe"),
  ].filter(Boolean);

  const safeId = (typeof profileId === "string" && /^[A-Za-z0-9_-]{1,64}$/.test(profileId)) ? profileId : "";
  const args = safeId ? ["--focus-account", safeId] : [];

  for (const exe of candidates) {
    if (isValidSwitcherExe(exe) && fs.existsSync(exe)) {
      spawn(exe, args, { detached: true, stdio: "ignore" }).unref();
      return;
    }
  }
  vscode.window.showInformationMessage(
    "Set 'aqsCompanion.exePath' in Settings to launch AntigravityQuickSwitcher.exe directly."
  );
}

async function openHandoffPreview(h) {
  const files = Array.isArray(h.changed_files) ? h.changed_files : [];
  const md = [
    `# Antigravity Smart Handoff — Resume Where You Left Off`,
    ``,
    `- **From Account:** ${h.from_label || "Previous Account"} → **${h.to_label || "Current Account"}**`,
    h.project_dir ? `- **Workspace:** \`${h.project_dir}\`` : "",
    h.branch ? `- **Git Branch:** \`${h.branch}\`` : "",
    files.length > 0 ? `- **Modified / Recent Files (${files.length}):**\n${files.map((f) => `  - \`${f}\``).join("\n")}` : "",
    ``,
    `## Ready-to-Paste Resume Prompt (Copied to Clipboard — Press Ctrl+V in Chat)`,
    ``,
    "```markdown",
    h.prompt || "",
    "```",
  ].filter(Boolean).join("\n");

  const doc = await vscode.workspace.openTextDocument({ content: md, language: "markdown" });
  await vscode.window.showTextDocument(doc, { preview: true });
}

function activate(context) {
  const item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Right, 95);
  item.command = "aqsCompanion.showAccounts";
  context.subscriptions.push(item);

  // Persistent green "Resume Ready (Ctrl+V)" pill for 10 min after a Smart Handoff switch
  const handoffItem = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Right, 96);
  handoffItem.command = "aqsCompanion.openHandoff";
  context.subscriptions.push(handoffItem);

  let latestHandoff = null;
  let liveQuota = null; // { weeklyPct, fiveHourPct, profileId, email, fetchedAtMs }
  let cliSyncInFlight = false;
  let lastCliAttemptMs = 0;
  let disposed = false;

  const checkPendingHandoff = () => {
    const h = readJsonSafe(path.join(getStorageDir(), "pending_handoff.json"));
    const nowSec = Math.floor(Date.now() / 1000);
    if (!h || !h.id || !h.prompt || (typeof h.created_epoch === "number" && (nowSec - h.created_epoch > 600))) {
      latestHandoff = null;
      handoffItem.hide();
      return;
    }
    latestHandoff = h;
    handoffItem.text = "$(clippy) Resume Ready (Ctrl+V)";
    handoffItem.tooltip = `Smart Handoff from ${h.from_label || "previous account"}\nClick to copy Resume Prompt or view changed files`;
    handoffItem.show();

    const lastId = context.globalState.get("aqs.lastShownHandoffId", "");
    if (lastId === h.id) return;
    context.globalState.update("aqs.lastShownHandoffId", h.id);

    const filesPart = (typeof h.changed_files_count === "number" && h.changed_files_count > 0)
      ? ` (${h.changed_files_count} files)`
      : "";
    const msg = `Smart Handoff ready from ${h.from_label || "previous account"}${filesPart} — Press Ctrl+V in Antigravity chat to continue!`;
    vscode.window.showInformationMessage(msg, "Copy Prompt", "View Handoff Summary").then((choice) => {
      if (choice === "Copy Prompt") {
        vscode.env.clipboard.writeText(h.prompt);
      } else if (choice === "View Handoff Summary") {
        vscode.env.clipboard.writeText(h.prompt);
        openHandoffPreview(h);
      }
    });
  };

  const isLiveQuotaFresh = (nowMs) => {
    return Boolean(liveQuota && liveQuota.profileId && (nowMs - liveQuota.fetchedAtMs <= CLI_POLL_COOLDOWN_MS * 2));
  };

  const renderBar = (st, nowMs) => {
    const active = st.profiles.find((p) => p.id === st.activeId) || st.profiles[0];
    if (!active) {
      item.text = "$(account) AQS";
      item.tooltip = "Antigravity Quick Switcher — no saved profiles yet";
      item.backgroundColor = undefined;
      item.show();
      return;
    }

    const appClosed = isConfigStale(st, nowMs);
    const hasLive = appClosed && isLiveQuotaFresh(nowMs);
    let target = active;
    let { wk, fh } = getProfileQuota(active);
    let mode = "app";

    if (hasLive) {
      const matched = st.profiles.find((p) => p.id === liveQuota.profileId);
      if (matched) target = matched;
      wk = liveQuota.weeklyPct;
      fh = liveQuota.fiveHourPct;
      mode = "cli_live";
    } else if (appClosed) {
      mode = "offline";
    }

    const em = maskEmail(st.bindings[target.id] || (hasLive ? liveQuota.email : "") || "");
    const starterOnly = (wk >= 0 && fh < 0);
    const savedAt = formatSavedTime(st);

    if (mode === "offline") {
      item.text = starterOnly
        ? `$(history) ${target.label} · W:${fmtPct(wk)} (Offline)`
        : `$(history) ${target.label} · W:${fmtPct(wk)} 5h:${fmtPct(fh)} (Offline)`;
      item.tooltip = [
        "Antigravity Quick Switcher (Offline)",
        `${target.label}${em ? ` (${em})` : ""}`,
        starterOnly
          ? `Weekly: ${fmtPct(wk)} | Starter (Weekly Only)`
          : `Weekly: ${fmtPct(wk)} | 5-Hour: ${fmtPct(fh)}`,
        savedAt ? `Last saved: ${savedAt}` : "",
        "Quick Switcher is closed; showing last saved quota — click to open",
      ].filter(Boolean).join("\n");
    } else if (mode === "cli_live") {
      item.text = starterOnly
        ? `$(account) ${target.label} · W:${fmtPct(wk)} (Starter · Live)`
        : `$(account) ${target.label} · W:${fmtPct(wk)} 5h:${fmtPct(fh)} · Live`;
      item.tooltip = [
        "Antigravity Quick Switcher (Live via agy CLI)",
        `${target.label}${em ? ` (${em})` : ""}`,
        starterOnly
          ? `Weekly: ${fmtPct(wk)} | Starter (Weekly Only)`
          : `Weekly: ${fmtPct(wk)} | 5-Hour: ${fmtPct(fh)}`,
        "Quick Switcher is closed; quota synced directly via agy — click to open",
      ].join("\n");
    } else {
      item.text = starterOnly
        ? `$(account) ${target.label} · W:${fmtPct(wk)} (Starter)`
        : `$(account) ${target.label} · W:${fmtPct(wk)} 5h:${fmtPct(fh)}`;
      item.tooltip = starterOnly
        ? `Antigravity Quick Switcher\n${target.label}${em ? ` (${em})` : ""}\nWeekly: ${fmtPct(wk)} | Starter (Weekly Only)\nClick to view accounts`
        : `Antigravity Quick Switcher\n${target.label}${em ? ` (${em})` : ""}\nWeekly: ${fmtPct(wk)} | 5-Hour: ${fmtPct(fh)}\nClick to view accounts`;
    }

    if (wk === 0 || fh === 0) {
      item.backgroundColor = new vscode.ThemeColor("statusBarItem.errorBackground");
    } else if ((wk > 0 && wk <= 20) || (fh > 0 && fh <= 20)) {
      item.backgroundColor = new vscode.ThemeColor("statusBarItem.warningBackground");
    } else {
      item.backgroundColor = undefined;
    }
    item.show();
  };

  const maybeRefreshLiveQuota = async (st, active) => {
    const nowMs = Date.now();
    if (cliSyncInFlight || (nowMs - lastCliAttemptMs < CLI_POLL_COOLDOWN_MS)) return;
    cliSyncInFlight = true;
    lastCliAttemptMs = nowMs;
    try {
      const exe = findAgyExecutable();
      if (!exe) {
        liveQuota = null;
        return;
      }
      const usageRes = await execAgy(exe, ["usage", "--json"], CLI_USAGE_TIMEOUT_MS);
      const parsed = parseAgyUsage(usageRes.stdout);
      if (!usageRes.ok && !parsed.ok) {
        liveQuota = null;
        return;
      }
      if (!parsed.ok) {
        liveQuota = null;
        return;
      }

      let matchedId = active.id;
      let liveEmail = "";
      const hasBindings = Object.keys(st.bindings).length > 0;
      if (hasBindings) {
        const loginRes = await execAgy(exe, ["login", "--status"], CLI_LOGIN_TIMEOUT_MS);
        liveEmail = parseAgyLoginEmail(loginRes.stdout);
        if (liveEmail) {
          const boundEntry = Object.entries(st.bindings).find(
            ([, em]) => String(em || "").trim().toLowerCase() === liveEmail
          );
          if (boundEntry) {
            matchedId = boundEntry[0];
          } else if (st.bindings[active.id]) {
            // Active card is bound to a different email; do not mix up quotas.
            liveQuota = null;
            return;
          }
        }
      }

      liveQuota = {
        weeklyPct: parsed.weeklyPct,
        fiveHourPct: parsed.fiveHourPct,
        profileId: matchedId,
        email: liveEmail,
        fetchedAtMs: Date.now(),
      };
    } catch {
      liveQuota = null;
    } finally {
      cliSyncInFlight = false;
      if (!disposed) {
        renderBar(loadState(), Date.now());
      }
    }
  };

  const updateBar = () => {
    checkPendingHandoff();
    const st = loadState();
    const nowMs = Date.now();
    const active = st.profiles.find((p) => p.id === st.activeId) || st.profiles[0];
    if (active) {
      if (isConfigStale(st, nowMs)) {
        maybeRefreshLiveQuota(st, active);
      } else {
        liveQuota = null;
      }
    }
    renderBar(st, nowMs);
  };

  context.subscriptions.push(
    vscode.commands.registerCommand("aqsCompanion.openHandoff", async () => {
      if (!latestHandoff) return;
      await vscode.env.clipboard.writeText(latestHandoff.prompt || "");
      await openHandoffPreview(latestHandoff);
      vscode.window.showInformationMessage("Resume Prompt copied to Clipboard — press Ctrl+V in chat!");
    }),
    vscode.commands.registerCommand("aqsCompanion.showAccounts", async () => {
      const st = loadState();
      const nowMs = Date.now();
      const appClosed = isConfigStale(st, nowMs);
      const hasLive = appClosed && isLiveQuotaFresh(nowMs);
      const savedAt = formatSavedTime(st);
      const picks = st.profiles.map((p) => {
        const isLiveCard = hasLive && liveQuota.profileId === p.id;
        const saved = getProfileQuota(p);
        const wk = isLiveCard ? liveQuota.weeklyPct : saved.wk;
        const fh = isLiveCard ? liveQuota.fiveHourPct : saved.fh;
        const em = maskEmail(st.bindings[p.id] || (isLiveCard ? liveQuota.email : "") || "");
        const starterOnly = (wk >= 0 && fh < 0);
        let suffix = "";
        if (isLiveCard) suffix = " · Live (agy)";
        else if (appClosed) suffix = " · Offline (last saved)";
        const baseDetail = em ? `Bound email: ${em}` : "";
        const actionDetail = appClosed && !isLiveCard
          ? "Quick Switcher is closed; showing last saved quota — Click to open"
          : "Click to switch safely";
        return {
          label: `${p.id === st.activeId ? "$(check) " : ""}${p.label}`,
          description: starterOnly
            ? `Weekly: ${fmtPct(wk)} · Starter (Weekly Only)${suffix}`
            : `Weekly: ${fmtPct(wk)} · 5h: ${fmtPct(fh)}${suffix}`,
          detail: baseDetail ? `${baseDetail} — ${actionDetail}` : actionDetail,
          profileId: p.id,
        };
      });
      picks.push({
        label: "$(link-external) Open Antigravity Quick Switcher",
        description: appClosed
          ? `Quick Switcher is closed${savedAt ? ` (last saved ${savedAt})` : ""} — click to launch`
          : "Launch desktop app",
        openApp: true,
      });
      const sel = await vscode.window.showQuickPick(picks, {
        placeHolder: (appClosed && !hasLive)
          ? "Antigravity Quick Switcher (Offline — showing last saved quota) — Pick an account or open app"
          : (hasLive
            ? "Antigravity Quick Switcher (Live via agy CLI) — Pick an account to switch safely"
            : "Antigravity Quick Switcher — Pick an account to switch safely"),
      });
      if (sel && sel.openApp) launchSwitcherApp();
      else if (sel && sel.profileId) launchSwitcherApp(sel.profileId);
    }),
    vscode.commands.registerCommand("aqsCompanion.openApp", launchSwitcherApp)
  );

  updateBar();
  const timer = setInterval(updateBar, 5000);
  context.subscriptions.push({
    dispose: () => {
      disposed = true;
      clearInterval(timer);
    },
  });
}

function deactivate() {}

module.exports = { activate, deactivate };
