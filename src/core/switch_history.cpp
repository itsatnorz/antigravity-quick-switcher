#include "switch_history.hpp"
#include "profile_engine.hpp"
#include "json_mini.hpp"
#include "task_checkpoint.hpp"

#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace aqs {

namespace {

std::string to_lower_str(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool atomic_write_file(const fs::path& target, const std::string& content) {
    std::error_code ec;
    if (target.has_parent_path()) {
        fs::create_directories(target.parent_path(), ec);
        if (ec) return false;
    }
    fs::path tmp = target;
    tmp += ".tmp";
    if (fs::is_directory(tmp, ec)) return false;

    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs << content;
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            std::error_code rm_ec;
            fs::remove(tmp, rm_ec);
            return false;
        }
    }

#ifdef _WIN32
    if (!MoveFileExW(tmp.wstring().c_str(), target.wstring().c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        return false;
    }
    return true;
#else
    fs::rename(tmp, target, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        return false;
    }
    return true;
#endif
}

bool read_json_object_if_exists(const fs::path& p, JsonValue& out_obj, bool& out_exists) {
    out_exists = false;
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) {
        return true;
    }
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string raw = oss.str();
    if (raw.empty()) return true;
    try {
        JsonValue v = JsonParser::parse(raw);
        if (!v.is_object()) return false;
        out_obj = std::move(v);
        out_exists = true;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

SwitchHistoryStore::SwitchHistoryStore(fs::path file_path)
    : file_path_(std::move(file_path)) {}

std::string SwitchHistoryStore::current_iso() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

std::string SwitchHistoryStore::make_id() {
    static std::atomic<uint32_t> seq{0};
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    std::ostringstream oss;
    oss << "sw_" << std::put_time(&tm_buf, "%Y%m%d_%H%M%S") << "_" << (++seq);
    return oss.str();
}

bool SwitchHistoryStore::load() {
    entries_.clear();
    std::error_code ec;
    if (!fs::exists(file_path_, ec)) return true;

    std::ifstream ifs(file_path_, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string raw = oss.str();
    if (raw.empty()) return true;

    try {
        JsonValue root = JsonParser::parse(raw);
        if (!root.is_object()) return false;
        const JsonValue* arr = root.get("events");
        if (!arr || !arr->is_array()) return true;

        for (const auto& item : arr->arr_val) {
            if (!item.is_object()) continue;
            SwitchHistoryEntry e;
            e.id = item.get_string("id");
            e.timestamp = item.get_string("timestamp");
            e.from_profile_id = item.get_string("from_profile_id");
            e.from_label = item.get_string("from_label");
            e.to_profile_id = item.get_string("to_profile_id");
            e.to_label = item.get_string("to_label");
            e.trigger = item.get_string("trigger", "manual");
            e.outcome = item.get_string("outcome", "switched");
            e.checkpoint_created = item.get_bool("checkpoint_created", false);
            e.note = item.get_string("note");
            if (!e.id.empty()) {
                entries_.push_back(std::move(e));
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool SwitchHistoryStore::save() const {
    JsonValue root = JsonValue::make_object();
    root.obj_val["version"] = JsonValue::make_string("1.0");
    JsonValue arr = JsonValue::make_array();
    for (const auto& e : entries_) {
        JsonValue item = JsonValue::make_object();
        item.obj_val["id"] = JsonValue::make_string(e.id);
        item.obj_val["timestamp"] = JsonValue::make_string(e.timestamp);
        item.obj_val["from_profile_id"] = JsonValue::make_string(e.from_profile_id);
        item.obj_val["from_label"] = JsonValue::make_string(e.from_label);
        item.obj_val["to_profile_id"] = JsonValue::make_string(e.to_profile_id);
        item.obj_val["to_label"] = JsonValue::make_string(e.to_label);
        item.obj_val["trigger"] = JsonValue::make_string(e.trigger);
        item.obj_val["outcome"] = JsonValue::make_string(e.outcome);
        item.obj_val["checkpoint_created"] = JsonValue::make_bool(e.checkpoint_created);
        item.obj_val["note"] = JsonValue::make_string(redact_sensitive_text(e.note));
        arr.arr_val.push_back(std::move(item));
    }
    root.obj_val["events"] = std::move(arr);
    return atomic_write_file(file_path_, root.dump(2) + "\n");
}

bool SwitchHistoryStore::record_event(SwitchHistoryEntry entry) {
    if (entry.id.empty()) entry.id = make_id();
    if (entry.timestamp.empty()) entry.timestamp = current_iso();

    std::vector<SwitchHistoryEntry> backup = entries_;
    entries_.insert(entries_.begin(), std::move(entry));
    if (entries_.size() > kMaxEntries) {
        entries_.resize(kMaxEntries);
    }
    if (!save()) {
        entries_ = std::move(backup);
        return false;
    }
    return true;
}

bool validate_backup_bundle_path(const fs::path& p, std::string& out_error) {
    out_error.clear();
    if (p.empty()) {
        out_error = "empty_path";
        return false;
    }
    for (const auto& part : p) {
        if (part == "..") {
            out_error = "path_traversal";
            return false;
        }
    }
    if (to_lower_str(p.extension().string()) != ".json") {
        out_error = "invalid_extension";
        return false;
    }
    std::error_code ec;
    if (fs::is_directory(p, ec)) {
        out_error = "is_directory";
        return false;
    }
    return true;
}

UnifiedBackupSummary export_unified_backup(const fs::path& storage_root,
                                           const fs::path& dst_bundle_path) {
    UnifiedBackupSummary res;
    if (!validate_backup_bundle_path(dst_bundle_path, res.error_code)) {
        return res;
    }

    JsonValue bundle = JsonValue::make_object();
    bundle.obj_val["schema"] = JsonValue::make_string("aqs.unified_backup");
    bundle.obj_val["version"] = JsonValue::make_string("1.0");
    bundle.obj_val["redacted"] = JsonValue::make_bool(true);

    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    std::ostringstream ts;
    ts << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    bundle.obj_val["exported_at"] = JsonValue::make_string(ts.str());

    JsonValue cfg, chk, qh, sh;
    bool has_cfg = false, has_chk = false, has_qh = false, has_sh = false;

    if (!read_json_object_if_exists(storage_root / "config.json", cfg, has_cfg) ||
        !read_json_object_if_exists(storage_root / "checkpoints.json", chk, has_chk) ||
        !read_json_object_if_exists(storage_root / "quota_history.json", qh, has_qh) ||
        !read_json_object_if_exists(storage_root / "history.json", sh, has_sh)) {
        res.error_code = "source_read_failed";
        return res;
    }

    if (has_cfg) {
        bundle.obj_val["config"] = std::move(cfg);
        res.has_config = true;
    }
    if (has_chk) {
        if (const JsonValue* a = chk.get("checkpoints"); a && a->is_array()) {
            res.checkpoint_count = a->arr_val.size();
        }
        bundle.obj_val["checkpoints"] = std::move(chk);
    }
    if (has_qh) {
        if (const JsonValue* a = qh.get("entries"); a && a->is_array()) {
            res.quota_history_count = a->arr_val.size();
        }
        bundle.obj_val["quota_history"] = std::move(qh);
    }
    if (has_sh) {
        if (const JsonValue* a = sh.get("events"); a && a->is_array()) {
            res.switch_history_count = a->arr_val.size();
        }
        bundle.obj_val["switch_history"] = std::move(sh);
    }

    std::string safe_payload = redact_sensitive_text(bundle.dump(2) + "\n");
    if (!atomic_write_file(dst_bundle_path, safe_payload)) {
        res.error_code = "write_failed";
        return res;
    }
    res.ok = true;
    return res;
}

UnifiedBackupSummary restore_unified_backup(const fs::path& src_bundle_path,
                                            const fs::path& storage_root,
                                            bool allow_overwrite) {
    UnifiedBackupSummary res;
    if (!validate_backup_bundle_path(src_bundle_path, res.error_code)) {
        return res;
    }

    std::error_code ec;
    if (!fs::exists(src_bundle_path, ec) || !fs::is_regular_file(src_bundle_path, ec)) {
        res.error_code = "file_not_found";
        return res;
    }
    auto fsize = fs::file_size(src_bundle_path, ec);
    if (ec || fsize == 0 || fsize > 10 * 1024 * 1024) {
        res.error_code = "invalid_file_size";
        return res;
    }

    std::ifstream ifs(src_bundle_path, std::ios::binary);
    if (!ifs) {
        res.error_code = "read_failed";
        return res;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();

    JsonValue bundle;
    try {
        bundle = JsonParser::parse(oss.str());
    } catch (...) {
        res.error_code = "parse_failed";
        return res;
    }
    if (!bundle.is_object() || bundle.get_string("schema") != "aqs.unified_backup") {
        res.error_code = "invalid_schema";
        return res;
    }

    const JsonValue* cfg = bundle.get("config");
    const JsonValue* chk = bundle.get("checkpoints");
    const JsonValue* qh  = bundle.get("quota_history");
    const JsonValue* sh  = bundle.get("switch_history");

    if (!allow_overwrite) {
        bool any_conflict = (cfg && fs::exists(storage_root / "config.json", ec)) ||
                            (chk && fs::exists(storage_root / "checkpoints.json", ec)) ||
                            (qh  && fs::exists(storage_root / "quota_history.json", ec)) ||
                            (sh  && fs::exists(storage_root / "history.json", ec));
        if (any_conflict) {
            res.error_code = "overwrite_confirm_required";
            return res;
        }
    }

    fs::create_directories(storage_root, ec);
    if (ec) {
        res.error_code = "dir_create_failed";
        return res;
    }

    JsonValue sanitized_cfg;
    bool write_cfg = false;
    if (cfg) {
        if (!cfg->is_object()) {
            res.error_code = "invalid_config_schema";
            return res;
        }
        sanitized_cfg = *cfg;
        // Never allow an imported backup bundle to overwrite executable or data paths (anti-hijack)
        std::string existing_exe, existing_data;
        JsonValue cur_cfg;
        bool has_cur = false;
        if (read_json_object_if_exists(storage_root / "config.json", cur_cfg, has_cur) && has_cur) {
            existing_exe = cur_cfg.get_string("antigravity_exe_path", "");
            existing_data = cur_cfg.get_string("antigravity_data_dir", "");
        }
        if (const JsonValue* ep = cfg->get("antigravity_exe_path"); ep && ep->is_string() && !ep->str_val.empty()) {
            std::string low = ep->str_val;
            for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            bool looks_valid = (low.find("antigravity") != std::string::npos &&
                                low.size() > 4 && low.substr(low.size() - 4) == ".exe");
            if (!looks_valid) {
                res.error_code = "unsafe_exe_path_in_import";
                return res;
            }
        }
        sanitized_cfg.obj_val["antigravity_exe_path"] = JsonValue::make_string(existing_exe);
        sanitized_cfg.obj_val["antigravity_data_dir"] = JsonValue::make_string(existing_data);

        if (const JsonValue* profs = sanitized_cfg.get("profiles"); profs) {
            if (!profs->is_array() || profs->arr_val.size() > ProfileEngine::kMaxProfiles) {
                res.error_code = "invalid_config_profiles";
                return res;
            }
            for (const auto& item : profs->arr_val) {
                if (!item.is_object() || !ProfileEngine::is_valid_profile_id(item.get_string("id", ""))) {
                    res.error_code = "invalid_profile_id_in_import";
                    return res;
                }
            }
        }
        write_cfg = true;
    }

    if (write_cfg) {
        if (!atomic_write_file(storage_root / "config.json", sanitized_cfg.dump(2) + "\n")) {
            res.error_code = "restore_config_failed";
            return res;
        }
        res.has_config = true;
    }
    if (chk && chk->is_object()) {
        if (const JsonValue* a = chk->get("checkpoints"); a && a->is_array()) {
            res.checkpoint_count = a->arr_val.size();
        }
        if (!atomic_write_file(storage_root / "checkpoints.json", chk->dump(2) + "\n")) {
            res.error_code = "restore_checkpoints_failed";
            return res;
        }
    }
    if (qh && qh->is_object()) {
        if (const JsonValue* a = qh->get("entries"); a && a->is_array()) {
            res.quota_history_count = a->arr_val.size();
        }
        if (!atomic_write_file(storage_root / "quota_history.json", qh->dump(2) + "\n")) {
            res.error_code = "restore_quota_history_failed";
            return res;
        }
    }
    if (sh && sh->is_object()) {
        if (const JsonValue* a = sh->get("events"); a && a->is_array()) {
            res.switch_history_count = a->arr_val.size();
        }
        if (!atomic_write_file(storage_root / "history.json", sh->dump(2) + "\n")) {
            res.error_code = "restore_switch_history_failed";
            return res;
        }
    }

    res.ok = true;
    return res;
}

} // namespace aqs
