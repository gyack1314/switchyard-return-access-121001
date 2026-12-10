#include "permit/engine.hpp"
#include "permit/crypto.hpp"
#include "permit/ledger.hpp"
#include "permit/continuation.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <atomic>
#include <chrono>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Args {
    std::string command;
    std::map<std::string, std::string> options;
    std::vector<std::string> positional;
};

Args parse_args(int argc, char** argv) {
    Args args;
    if (argc < 2) return args;
    args.command = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string token = argv[i];
        if (token.rfind("--", 0) == 0) {
            std::string key = token.substr(2);
            if (key.find('=') != std::string::npos) {
                auto pos = key.find('=');
                args.options[key.substr(0, pos)] = key.substr(pos + 1);
            } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                args.options[key] = argv[++i];
            } else {
                args.options[key] = "true";
            }
        } else {
            args.positional.push_back(token);
        }
    }
    return args;
}

std::vector<double> parse_double_list(const std::string& text) {
    std::vector<double> values;
    if (text.empty() || text == "true") return values;
    std::stringstream stream(text);
    std::string item;
    while (std::getline(stream, item, ',')) {
        if (!item.empty()) values.push_back(std::stod(item));
    }
    return values;
}

void emit(const permit::CommandResult& result, const Args& args) {
    const std::string text = result.output.dump(2) + "\n";
    auto json_path = args.options.find("json");
    if (json_path != args.options.end()) {
        std::ofstream out(json_path->second, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write JSON output: " + json_path->second);
        out << text;
        out.close();
    }
    if (args.options.count("quiet") == 0) std::cout << text;
    if (!result.error.empty() && args.options.count("quiet") == 0)
        std::cerr << result.error << '\n';
}

int run_hash(const Args& args) {
    if (args.positional.empty()) {
        std::cerr << "hash-file requires a path\n";
        return 2;
    }
    std::cout << permit::Sha256::file_hex(args.positional[0]) << ' ' << args.positional[0] << '\n';
    return 0;
}

struct BatchRow {
    std::string config;
    std::vector<std::string> open;
    permit::SolveResult solved;
    std::vector<permit::WalkRisk> risks;
};

int run_batch(const Args& args) {
    if (!args.options.count("station") || !args.options.count("shift")) {
        std::cerr << "batch requires --station and --shift\n";
        return 2;
    }
    const std::string station_path = args.options.at("station");
    const std::string shift_path = args.options.at("shift");
    const int threads = args.options.count("threads") ? std::stoi(args.options.at("threads")) : 2;
    const double tolerance = args.options.count("tolerance")
                                 ? std::stod(args.options.at("tolerance")) : 1e-5;
    const bool compact = !args.options.count("full-walks");

    const permit::Json station_json = permit::Json::parse_file(station_path);
    const permit::Json shift = permit::Json::parse_file(shift_path);
    permit::StationModel model = permit::StationModel::from_station_json(station_json);

    struct Job { std::string config; std::vector<std::string> open; };
    std::vector<Job> jobs;
    for (const permit::Json& candidate : shift.at("candidates").array_value) {
        Job job;
        job.config = candidate.at("config").as_string();
        for (const permit::Json& bond : candidate.at("open_bonds").array_value)
            job.open.push_back(bond.as_string());
        jobs.push_back(std::move(job));
    }
    std::vector<BatchRow> rows(jobs.size());
    std::atomic<std::size_t> next{0};
    const auto started = std::chrono::steady_clock::now();
    auto worker = [&]() {
        while (true) {
            const std::size_t index = next.fetch_add(1);
            if (index >= jobs.size()) break;
            permit::SolveOptions options;
            options.cg_relative_tolerance = tolerance;
            options.cg_max_iterations = 2500;
            rows[index].config = jobs[index].config;
            rows[index].open = jobs[index].open;
            rows[index].solved = model.solve(jobs[index].open, options);
            rows[index].risks = model.evaluate_all(rows[index].solved);
        }
    };
    std::vector<std::thread> pool;
    const int worker_count = std::max(1, threads);
    for (int i = 0; i < worker_count; ++i) pool.emplace_back(worker);
    for (auto& thread : pool) thread.join();
    const double wall_seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

    permit::Json output;
    output.type = permit::Json::Type::Object;
    output.object_value["ok"] = permit::Json(true);
    output.object_value["command"] = permit::Json("batch");
    output.object_value["grid"] = permit::Json(permit::Json::Type::Array);
    output.object_value["grid"].array_value.push_back(permit::Json(model.nx));
    output.object_value["grid"].array_value.push_back(permit::Json(model.ny));
    output.object_value["config_count"] = permit::Json(static_cast<int>(jobs.size()));
    output.object_value["walk_count"] = permit::Json(static_cast<int>(model.walks.size()));
    output.object_value["threads"] = permit::Json(worker_count);
    output.object_value["wall_seconds"] = permit::Json(wall_seconds);
    output.object_value["performance_limit_seconds"] = permit::Json(18.0);
    permit::Json configs(permit::Json::Type::Array);
    int total_affected = 0;
    bool all_converged = true;
    for (const BatchRow& row : rows) {
        all_converged = all_converged && row.solved.converged;
        permit::Json item;
        item.type = permit::Json::Type::Object;
        item.object_value["config"] = permit::Json(row.config);
        item.object_value["configuration_identity"] =
            permit::Json(row.config + "@station-384x256");
        permit::Json open_json(permit::Json::Type::Array);
        for (const auto& bond : row.open) open_json.array_value.push_back(permit::Json(bond));
        item.object_value["open_bonds"] = std::move(open_json);
        item.object_value["solver"] = permit::solve_summary_json(row.solved);
        permit::Json walks(permit::Json::Type::Array);
        permit::Json affected(permit::Json::Type::Array);
        int safe = 0;
        double worst = 0;
        for (const permit::WalkRisk& risk : row.risks) {
            worst = std::max(worst, risk.risk_ratio);
            if (risk.safe) ++safe;
            else affected.array_value.push_back(permit::Json(risk.id));
            if (!compact) walks.array_value.push_back(permit::risk_to_json(risk));
        }
        item.object_value["safe_walk_count"] = permit::Json(safe);
        item.object_value["worst_risk_ratio"] = permit::Json(worst);
        item.object_value["affected_segments"] = std::move(affected);
        if (!compact) item.object_value["walks"] = std::move(walks);
        configs.array_value.push_back(std::move(item));
        total_affected += static_cast<int>(affected.array_value.size());
    }
    output.object_value["configs"] = std::move(configs);
    output.object_value["total_affected_segment_occurrences"] = permit::Json(total_affected);
    output.object_value["all_solvers_converged"] = permit::Json(all_converged);
    const permit::CommandResult result{all_converged ? 0 : 1, std::move(output), ""};
    emit(result, args);
    return result.exit_code;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        Args args = parse_args(argc, argv);
        if (args.command.empty() || args.command == "help" || args.command == "--help" ||
            args.command == "-h") {
            std::cout <<
                "permit_tool - offline photovoltaic booster-yard return-permit tool\n"
                "Usage:\n"
                "  permit_tool calibrate --data-dir data [--json report.json]\n"
                "  permit_tool analyze --station data/station.json --config C16 "
                "[--template 1,1,1] [--current 165,125] [--json report.json]\n"
                "  permit_tool batch --station data/station.json --shift data/shift.json "
                "[--threads 2] [--tolerance 1e-5] [--full-walks] [--json batch.json]\n"
                "  permit_tool ledger <init|submit-config|confirm-config|activate-config|issue|return|query> [--state ledger.json ...]\n"
                "  permit_tool pilot-select --window data/selectable-pilot-window.json "
                "[--now 145.5] [--deadline 148.4] [--json selection.json]\n"
                "  permit_tool shift-report --shift data/shift.json --data-dir data "
                "[--presence-case paired-accepted] [--now 148.4] [--json report.json]\n"
                "  permit_tool continuation-report --data-dir data "
                "[--retirement-branch actual-lift|physical-stay] "
                "[--source-state source.state] [--cordon-state cordon.state] "
                "[--meter-state meter.state] [--json continuation.json]\n"
                "  permit_tool meter-status --state meter.state [--permit ID] [--phase C16]\n"
                "  permit_tool hash-file PATH\n"
                "  permit_tool version\n";
            return args.command.empty() ? 2 : 0;
        }
        if (args.command == "version") {
            std::cout << "permit_tool 1.0.0 (C++20, offline)\n";
            return 0;
        }
        if (args.command == "ledger") {
            // run_ledger receives the action and its options, i.e. argv[2...].
            return permit::run_ledger(argc - 2, argv + 2);
        }
        if (args.command == "meter-status") {
            return permit::run_meter_status(argc - 2, argv + 2);
        }
        if (args.command == "hash-file") return run_hash(args);
        if (args.command == "batch") return run_batch(args);

        permit::CommandResult result;
        if (args.command == "calibrate") {
            std::string data_dir = args.options.count("data-dir") ? args.options.at("data-dir") : "data";
            result = permit::run_calibration(data_dir);
        } else if (args.command == "analyze") {
            if (!args.options.count("station") || !args.options.count("config")) {
                std::cerr << "analyze requires --station and --config\n";
                return 2;
            }
            permit::SolveOptions options;
            if (args.options.count("template"))
                options.region_scale = parse_double_list(args.options.at("template"));
            if (args.options.count("current"))
                options.injection_current = parse_double_list(args.options.at("current"));
            if (args.options.count("tolerance"))
                options.cg_relative_tolerance = std::stod(args.options.at("tolerance"));
            result = permit::analyze_config(args.options.at("station"),
                                            args.options.at("config"), options);
        } else if (args.command == "pilot-select") {
            if (!args.options.count("window")) {
                std::cerr << "pilot-select requires --window\n";
                return 2;
            }
            double now = args.options.count("now") ? std::stod(args.options.at("now")) : 145.5;
            double deadline = args.options.count("deadline")
                                  ? std::stod(args.options.at("deadline")) : 148.4;
            result = permit::run_pilot_select(args.options.at("window"), now, deadline);
        } else if (args.command == "shift-report") {
            if (!args.options.count("shift") || !args.options.count("data-dir")) {
                std::cerr << "shift-report requires --shift and --data-dir\n";
                return 2;
            }
            std::string presence = args.options.count("presence-case")
                                       ? args.options.at("presence-case") : "paired-accepted";
            double now = args.options.count("now") ? std::stod(args.options.at("now")) : 148.4;
            result = permit::run_shift_report(args.options.at("shift"),
                                              args.options.at("data-dir"), presence, now);
        } else if (args.command == "continuation-report") {
            std::string data_dir = args.options.count("data-dir") ? args.options.at("data-dir") : "data";
            std::string branch = args.options.count("retirement-branch")
                                     ? args.options.at("retirement-branch") : "actual-lift";
            std::filesystem::path source_state =
                args.options.count("source-state") ? args.options.at("source-state") : "";
            std::filesystem::path cordon_state =
                args.options.count("cordon-state") ? args.options.at("cordon-state") : "";
            std::filesystem::path meter_state =
                args.options.count("meter-state") ? args.options.at("meter-state") : "";
            result = permit::run_continuation_report(data_dir, branch, source_state,
                                                     cordon_state, meter_state);
        } else {
            std::cerr << "unknown command: " << args.command << "\n";
            return 2;
        }
        emit(result, args);
        return result.exit_code;
    } catch (const std::exception& error) {
        std::cerr << "permit_tool fatal: " << error.what() << '\n';
        return 1;
    }
}
