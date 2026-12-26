#pragma once

#include "profile_engine.hpp"
#include "agy_cli_quota.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace aqs {

struct CliInvocationResult {
    bool handled = false;  // true if args matched a CLI flag and GUI should NOT launch
    int exit_code = 0;
    std::string output;    // UTF-8 stdout text
};

// Pure, read-only CLI command dispatcher (testable without Win32 console).
// Supported flags:
//   --help, -h
//   --version, -v
//   --list            List saved accounts with masked email and quota %
//   --usage           Show detailed Weekly & 5-Hour quota table
//   --usage --json    Output structured JSON (safe for PowerShell ConvertFrom-Json)
//   --status          Show active account & IDE running status
// Strictly read-only: never modifies configs, snapshots, auth DBs, or tokens.
CliInvocationResult run_cli_command(const std::vector<std::string>& args,
                                    const ProfileEngine& engine,
                                    const CliAccountBindingStore& bindings,
                                    bool ide_running,
                                    int64_t now_epoch,
                                    const std::string& app_version);

} // namespace aqs
