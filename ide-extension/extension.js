// Zero-dependency local status bar companion for Antigravity Quick Switcher.
// Reads local config.json, cli_bindings.json & pending_handoff.json, writes VS Code globalState for handoff deduplication, and launches AntigravityQuickSwitcher.exe on user click.
const vscode = require("vscode");
const fs = require("fs");
const path = require("path");
const { spawn } = require("child_process");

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
  const cfg = readJsonSafe(path.join(dir, "config.json")) || { profiles: [] };
  const binds = readJsonSafe(path.join(dir, "cli_bindings.json")) || {};
  const map = binds.bindings || binds || {};
  return {
    activeId: cfg.last_selected_profile_id || "",
    profiles: Array.isArray(cfg.profiles) ? cfg.profiles : [],
    bindings: map,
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

  const updateBar = () => {
    checkPendingHandoff();
    const st = loadState();
    const active = st.profiles.find((p) => p.id === st.activeId) || st.profiles[0];
    if (!active) {
      item.text = "$(account) AQS";
      item.tooltip = "Antigravity Quick Switcher — no saved profiles yet";
      item.show();
      return;
    }
    const q = active.quota || {};
    const wk = (q.weekly && typeof q.weekly.remaining_pct === "number") ? q.weekly.remaining_pct : -1;
    const fh = (q.five_hour && typeof q.five_hour.remaining_pct === "number") ? q.five_hour.remaining_pct : -1;
    const em = maskEmail(st.bindings[active.id] || "");
    const starterOnly = (wk >= 0 && fh < 0);
    item.text = starterOnly
      ? `$(account) ${active.label} · W:${fmtPct(wk)} (Starter)`
      : `$(account) ${active.label} · W:${fmtPct(wk)} 5h:${fmtPct(fh)}`;
    item.tooltip = starterOnly
      ? `Antigravity Quick Switcher\n${active.label}${em ? ` (${em})` : ""}\nWeekly: ${fmtPct(wk)} | Starter (Weekly Only)\nClick to view accounts`
      : `Antigravity Quick Switcher\n${active.label}${em ? ` (${em})` : ""}\nWeekly: ${fmtPct(wk)} | 5-Hour: ${fmtPct(fh)}\nClick to view accounts`;
    if (wk === 0 || fh === 0) {
      item.backgroundColor = new vscode.ThemeColor("statusBarItem.errorBackground");
    } else if ((wk > 0 && wk <= 20) || (fh > 0 && fh <= 20)) {
      item.backgroundColor = new vscode.ThemeColor("statusBarItem.warningBackground");
    } else {
      item.backgroundColor = undefined;
    }
    item.show();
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
      const picks = st.profiles.map((p) => {
        const q = p.quota || {};
        const wk = (q.weekly && typeof q.weekly.remaining_pct === "number") ? q.weekly.remaining_pct : -1;
        const fh = (q.five_hour && typeof q.five_hour.remaining_pct === "number") ? q.five_hour.remaining_pct : -1;
        const em = maskEmail(st.bindings[p.id] || "");
        const starterOnly = (wk >= 0 && fh < 0);
        return {
          label: `${p.id === st.activeId ? "$(check) " : ""}${p.label}`,
          description: starterOnly
            ? `Weekly: ${fmtPct(wk)} · Starter (Weekly Only)`
            : `Weekly: ${fmtPct(wk)} · 5h: ${fmtPct(fh)}`,
          detail: em ? `Bound email: ${em} — Click to switch safely` : "Click to switch safely",
          profileId: p.id,
        };
      });
      picks.push({
        label: "$(link-external) Open Antigravity Quick Switcher",
        description: "Launch desktop app",
        openApp: true,
      });
      const sel = await vscode.window.showQuickPick(picks, {
        placeHolder: "Antigravity Quick Switcher — Pick an account to switch safely",
      });
      if (sel && sel.openApp) launchSwitcherApp();
      else if (sel && sel.profileId) launchSwitcherApp(sel.profileId);
    }),
    vscode.commands.registerCommand("aqsCompanion.openApp", launchSwitcherApp)
  );

  updateBar();
  const timer = setInterval(updateBar, 5000);
  context.subscriptions.push({ dispose: () => clearInterval(timer) });
}

function deactivate() {}

module.exports = { activate, deactivate };
