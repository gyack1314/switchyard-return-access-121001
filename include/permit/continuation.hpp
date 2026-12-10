#pragma once

#include "permit/engine.hpp"

#include <filesystem>
#include <string>

namespace permit {

CommandResult run_continuation_report(const std::filesystem::path& data_dir,
                                     const std::string& retirement_branch,
                                     const std::filesystem::path& source_state,
                                     const std::filesystem::path& cordon_state,
                                     const std::filesystem::path& meter_state);

int run_meter_status(int argc, char** argv);

}  // namespace permit
