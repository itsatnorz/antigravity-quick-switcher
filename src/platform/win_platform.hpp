#pragma once

#include "../core/profile_engine.hpp"
#include <filesystem>
#include <string>

namespace aqs {

class WinPlatformOps : public IPlatformOps {
public:
    bool is_antigravity_running() const override;
    bool close_antigravity_safely(int timeout_ms) override;
    bool launch_antigravity(const std::string& exe_path,
                            const std::vector<std::string>& args) override;
    std::string detect_antigravity_exe() const override;
    std::string detect_antigravity_data_dir() const override;

    bool capture_protected_credential(CredentialSnapshot& out_snap) const override;
    bool restore_protected_credential(const CredentialSnapshot& snap) const override;
    bool clear_active_credential() const override;

    static std::filesystem::path default_app_storage_dir();
};

} // namespace aqs
