#pragma once

#include "permit/json.hpp"
#include "permit/model.hpp"

#include <filesystem>
#include <string>

namespace permit {

struct CommandResult {
    int exit_code = 0;
    Json output;
    std::string error;
};

CommandResult run_calibration(const std::filesystem::path& data_dir);
CommandResult analyze_config(const std::filesystem::path& station_path,
                             const std::string& config,
                             const SolveOptions& options = {});
CommandResult run_shift_report(const std::filesystem::path& shift_path,
                               const std::filesystem::path& data_dir,
                               const std::string& presence_case,
                               double now_s);
CommandResult run_pilot_select(const std::filesystem::path& window_path,
                               double now_s, double deadline_s);

}  // namespace permit
