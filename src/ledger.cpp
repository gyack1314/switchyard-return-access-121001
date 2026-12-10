#include "permit/ledger.hpp"

#include "permit/csv.hpp"
#include "permit/json.hpp"
#include "permit/model.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace permit {

namespace {

struct LedgerArgs {
    std::string action;
    std::map<std::string, std::string> value;
    bool has(const std::string& key) const { return value.find(key) != value.end(); }
    std::string get(const std::string& key, const std::string& fallback = "") const {
        auto it = value.find(key);
        return it == value.end() ? fallback : it->second;
    }
    double number(const std::string& key, double fallback = 0.0) const {
        auto it = value.find(key);
        if (it == value.end() || it->second.empty()) return fallback;
        return std::stod(it->second);
    }
};

LedgerArgs parse_ledger_args(int argc, char** argv) {
    LedgerArgs args;
    if (argc > 0) args.action = argv[0];
    for (int i = 1; i < argc; ++i) {
        std::string token = argv[i];
        if (token.rfind("--", 0) == 0) {
            std::string key = token.substr(2);
            if (key.find('=') != std::string::npos) {
                auto pos = key.find('=');
                args.value[key.substr(0, pos)] = key.substr(pos + 1);
            } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                args.value[key] = argv[++i];
            } else {
                args.value[key] = "true";
            }
        }
    }
    return args;
}

Json default_state() {
    Json state;
    state.type = Json::Type::Object;
    state.object_value["schema"] = Json(1);
    state.object_value["current_identity"] = Json("-");
    state.object_value["current_config"] = Json("BASE");
    state.object_value["revision"] = Json(1);
    state.object_value["configs"] = Json(Json::Type::Array);
    state.object_value["permits"] = Json(Json::Type::Array);
    state.object_value["events"] = Json(Json::Type::Array);
    return state;
}

Json load_state(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return default_state();
    return Json::parse_file(path);
}

void save_state(const std::filesystem::path& path, const Json& state) {
    const std::filesystem::path temp = path;
    const std::string temp_path = path.string() + ".tmp";
    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write ledger temporary file: " + temp_path);
        out << state.dump(2) << '\n';
        if (!out) throw std::runtime_error("failed writing ledger: " + path.string());
    }
    std::filesystem::rename(temp_path, path);
    (void)temp;
}

void append_event(Json& state, const std::string& type, const std::string& message, double at) {
    Json event;
    event.type = Json::Type::Object;
    event.object_value["type"] = Json(type);
    event.object_value["at_s"] = Json(at);
    event.object_value["message"] = Json(message);
    state.object_value["events"].array_value.push_back(std::move(event));
}

Json output(bool ok, int code, const Json& data = Json(nullptr), const std::string& error = "") {
    Json out;
    out.type = Json::Type::Object;
    out.object_value["ok"] = Json(ok);
    out.object_value["exit_code"] = Json(code);
    if (!error.empty()) out.object_value["error"] = Json(error);
    if (data.type != Json::Type::Null) out.object_value["data"] = data;
    return out;
}

std::vector<std::string> split_csv(const std::string& text) {
    std::vector<std::string> result;
    std::stringstream stream(text);
    std::string item;
    while (std::getline(stream, item, ',')) {
        if (!item.empty()) result.push_back(item);
    }
    return result;
}

std::vector<std::string> open_bonds_for(const LedgerArgs& args) {
    if (args.has("open")) return split_csv(args.get("open"));
    const std::string config = args.get("config");
    if (args.has("shift")) {
        const Json shift = Json::parse_file(args.get("shift"));
        if (const Json* candidates = shift.find("candidates")) {
            for (const Json& candidate : candidates->array_value) {
                if (candidate.at("config").as_string() == config) {
                    std::vector<std::string> open;
                    for (const Json& bond : candidate.at("open_bonds").array_value)
                        open.push_back(bond.as_string());
                    return open;
                }
            }
        }
    }
    static const std::map<std::string, std::vector<std::string>> canonical = {
        {"C00", {"5"}}, {"C01", {"4"}}, {"C02", {"4", "5"}}, {"C03", {"3"}},
        {"C04", {"3", "5"}}, {"C05", {"3", "4"}}, {"C06", {"3", "4", "5"}},
        {"C07", {"2"}}, {"C08", {"2", "5"}}, {"C09", {"2", "4"}},
        {"C10", {"2", "4", "5"}}, {"C11", {"2", "3"}}, {"C12", {"2", "3", "5"}},
        {"C13", {"2", "3", "4"}}, {"C14", {"1"}}, {"C15", {"1", "5"}},
        {"C16", {"1", "4"}}, {"C17", {"1", "4", "5"}}, {"C18", {"1", "3"}},
        {"C19", {"1", "3", "5"}}, {"C20", {"1", "3", "4"}}, {"C21", {"1", "2"}},
        {"C22", {"1", "2", "5"}}, {"C23", {"1", "2", "4"}}};
    auto it = canonical.find(config);
    return it == canonical.end() ? std::vector<std::string>{} : it->second;
}

const Json* find_config_record(const Json& state, const std::string& identity) {
    for (const Json& record : state.object_value.at("configs").array_value)
        if (record.find("identity") && record.at("identity").as_string() == identity)
            return &record;
    return nullptr;
}

Json* find_config_record_mutable(Json& state, const std::string& identity) {
    for (Json& record : state.object_value["configs"].array_value)
        if (record.find("identity") && record.at("identity").as_string() == identity)
            return &record;
    return nullptr;
}

Json* find_permit(Json& state, const std::string& permit_id) {
    for (Json& permit : state.object_value["permits"].array_value)
        if (permit.find("id") && permit.at("id").as_string() == permit_id)
            return &permit;
    return nullptr;
}

bool windows_overlap(double a0, double a1, double b0, double b1) {
    return a0 < b1 + 1e-9 && b0 < a1 + 1e-9;
}

int command_init(const LedgerArgs& args) {
    if (!args.has("state")) { std::cerr << "ledger init requires --state\n"; return 2; }
    std::filesystem::path path = args.get("state");
    if (std::filesystem::exists(path) && !args.has("force")) {
        std::cout << output(true, 0, Json::parse("{\"existed\":true}")).dump(2) << '\n';
        return 0;
    }
    Json state = default_state();
    save_state(path, state);
    append_event(state, "init", "ledger initialized", args.number("at", 0));
    save_state(path, state);
    std::cout << output(true, 0, state).dump(2) << '\n';
    return 0;
}

int command_submit_config(const LedgerArgs& args) {
    if (!args.has("state") || !args.has("identity") || !args.has("config")) {
        std::cerr << "submit-config requires --state --identity --config\n"; return 2;
    }
    Json state = load_state(args.get("state"));
    const std::string identity = args.get("identity");
    if (const Json* existing = find_config_record(state, identity)) {
        std::cout << output(true, 0, *existing).dump(2) << '\n';
        return 0;
    }
    Json record;
    record.type = Json::Type::Object;
    record.object_value["identity"] = Json(identity);
    record.object_value["config"] = Json(args.get("config"));
    Json open(Json::Type::Array);
    for (const auto& bond : open_bonds_for(args)) open.array_value.push_back(Json(bond));
    record.object_value["open_bonds"] = std::move(open);
    record.object_value["status"] = Json("submitted");
    record.object_value["submitted_at_s"] = Json(args.number("at", 0));
    state.object_value["configs"].array_value.push_back(record);
    append_event(state, "submit-config", identity + " " + args.get("config"), args.number("at", 0));
    save_state(args.get("state"), state);
    std::cout << output(true, 0, record).dump(2) << '\n';
    return 0;
}

int command_confirm_config(const LedgerArgs& args) {
    if (!args.has("state") || !args.has("identity") || !args.has("station")) {
        std::cerr << "confirm-config requires --state --identity --station\n"; return 2;
    }
    Json state = load_state(args.get("state"));
    Json* record = find_config_record_mutable(state, args.get("identity"));
    if (!record) {
        std::cout << output(false, 4, Json(nullptr), "unknown configuration identity").dump(2) << '\n';
        return 4;
    }
    const std::string config = record->at("config").as_string();
    Json station_json = Json::parse_file(args.get("station"));
    StationModel model = StationModel::from_station_json(station_json);
    SolveOptions options;
    options.cg_relative_tolerance = args.number("tolerance", 1e-7);
    std::vector<std::string> open;
    for (const Json& bond : record->at("open_bonds").array_value) open.push_back(bond.as_string());
    SolveResult solved = model.solve(open, options);
    std::vector<WalkRisk> risks = model.evaluate_all(solved);
    Json affected(Json::Type::Array);
    for (const WalkRisk& risk : risks)
        if (!risk.safe) affected.array_value.push_back(Json(risk.id));
    record->object_value["status"] = Json(solved.converged ? "confirmed" : "not-converged");
    record->object_value["confirmed_at_s"] = Json(args.number("at", 0));
    record->object_value["solver"] = solve_summary_json(solved);
    record->object_value["affected_segments"] = std::move(affected);
    append_event(state, "confirm-config", args.get("identity") + " risk checked", args.number("at", 0));
    save_state(args.get("state"), state);
    const bool ok = solved.converged;
    std::cout << output(ok, ok ? 0 : 1, *record, ok ? "" : "solver did not converge").dump(2) << '\n';
    return ok ? 0 : 1;
}

int command_activate_config(const LedgerArgs& args) {
    if (!args.has("state") || !args.has("identity")) {
        std::cerr << "activate-config requires --state --identity\n"; return 2;
    }
    Json state = load_state(args.get("state"));
    Json* record = find_config_record_mutable(state, args.get("identity"));
    if (!record || record->at("status").as_string() != "confirmed") {
        std::cout << output(false, 4, Json(nullptr), "configuration is not confirmed").dump(2) << '\n';
        return 4;
    }
    if (args.has("equipment-state")) {
        std::ifstream equipment(args.get("equipment-state"));
        std::string phase, handoff;
        int version = 1;
        if (equipment && (equipment >> phase >> version >> handoff)) {
            if (phase != record->at("config").as_string()) {
                Json data;
                data.type = Json::Type::Object;
                data.object_value["equipment_phase"] = Json(phase);
                data.object_value["equipment_version"] = Json(version);
                data.object_value["expected_config"] = record->at("config");
                std::cout << output(false, 8, data,
                                   "equipment actual stage does not match confirmed identity").dump(2) << '\n';
                return 8;
            }
        }
    }
    state.object_value["current_identity"] = record->at("identity");
    state.object_value["current_config"] = record->at("config");
    state.object_value["revision"] = Json(state.at("revision").as_int() + 1);
    record->object_value["status"] = Json("active");
    record->object_value["activated_at_s"] = Json(args.number("at", 0));
    append_event(state, "activate-config",
                 record->at("identity").as_string() + " actual controller version",
                 args.number("at", 0));
    save_state(args.get("state"), state);
    std::cout << output(true, 0, state).dump(2) << '\n';
    return 0;
}

int command_issue(const LedgerArgs& args) {
    if (!args.has("state") || !args.has("identity") || !args.has("crew") ||
        !args.has("routes") || !args.has("window") || !args.has("station")) {
        std::cerr << "issue requires --state --identity --crew --routes --window --station\n";
        return 2;
    }
    Json state = load_state(args.get("state"));
    const std::string identity = args.get("identity");
    const Json* config_record = find_config_record(state, identity);
    if (!config_record ||
        (config_record->at("status").as_string() != "confirmed" &&
         config_record->at("status").as_string() != "active")) {
        std::cout << output(false, 4, Json(nullptr),
                           "permit identity must be submitted and risk-confirmed before issue").dump(2) << '\n';
        return 4;
    }
    const std::vector<std::string> route = split_csv(args.get("routes"));
    const auto window = split_csv(args.get("window"));
    if (window.size() != 2) {
        std::cerr << "--window must be start,end\n"; return 2;
    }
    const double w0 = std::stod(window[0]), w1 = std::stod(window[1]);
    if (w1 <= w0) {
        std::cout << output(false, 2, Json(nullptr), "invalid permit window").dump(2) << '\n';
        return 2;
    }

    Json station_json = Json::parse_file(args.get("station"));
    StationModel model = StationModel::from_station_json(station_json);
    SolveOptions options;
    options.cg_relative_tolerance = args.number("tolerance", 1e-7);
    std::vector<std::string> open;
    if (args.has("open")) open = split_csv(args.get("open"));
    else {
        LedgerArgs open_args = args;
        open_args.value["config"] = config_record->at("config").as_string();
        open = open_bonds_for(open_args);
    }
    SolveResult solved = model.solve(open, options);
    std::vector<WalkRisk> risks = model.evaluate_all(solved);

    std::vector<std::string> blockers;
    Json route_checks(Json::Type::Array);
    for (const std::string& walk_id : route) {
        const WalkRisk* risk = nullptr;
        for (const auto& candidate : risks) if (candidate.id == walk_id) risk = &candidate;
        Json check;
        check.type = Json::Type::Object;
        check.object_value["walk"] = Json(walk_id);
        if (!risk) {
            check.object_value["found"] = Json(false);
            blockers.push_back("unknown walk segment " + walk_id);
        } else {
            check.object_value["found"] = Json(true);
            check.object_value["risk"] = risk_to_json(*risk);
            if (!risk->safe) {
                for (const auto& reason : risk->affected_reasons) blockers.push_back(reason);
            }
        }
        route_checks.array_value.push_back(std::move(check));
    }

    Json platform_checks(Json::Type::Array);
    for (const auto& [point_id, point] : model.shared_points) {
        bool uses = false;
        for (const std::string& walk_id : route)
            if (std::find(point.walks.begin(), point.walks.end(), walk_id) != point.walks.end())
                uses = true;
        if (!uses) continue;
        Json check;
        check.type = Json::Type::Object;
        check.object_value["platform"] = Json(point_id);
        check.object_value["capacity"] = Json(point.capacity);
        Json occupants(Json::Type::Array);
        for (const Json& permit : state.object_value["permits"].array_value) {
            if (permit.at("status").as_string() != "active") continue;
            if (permit.at("crew").as_string() == args.get("crew")) continue;
            auto permit_window = permit.at("window_s").as_pair();
            if (!windows_overlap(w0, w1, permit_window[0], permit_window[1])) continue;
            bool occupies = false;
            for (const Json& walk : permit.at("routes").array_value)
                if (std::find(point.walks.begin(), point.walks.end(), walk.as_string()) != point.walks.end())
                    occupies = true;
            if (!occupies) continue;
            occupants.array_value.push_back(permit);
            blockers.push_back("shared platform " + point_id + " capacity " +
                               std::to_string(point.capacity) + " already occupied by active permit " +
                               permit.at("id").as_string() + " crew " + permit.at("crew").as_string());
        }
        check.object_value["active_overlapping_permits"] = std::move(occupants);
        platform_checks.array_value.push_back(std::move(check));
    }

    if (!blockers.empty() || !solved.converged) {
        append_event(state, "issue-denied", args.get("crew") + " " + identity, args.number("at", 0));
        save_state(args.get("state"), state);
        Json data;
        data.type = Json::Type::Object;
        data.object_value["identity"] = Json(identity);
        data.object_value["routes"] = Json(Json::Type::Array);
        for (const auto& r : route) data.object_value["routes"].array_value.push_back(Json(r));
        data.object_value["route_checks"] = std::move(route_checks);
        data.object_value["platform_checks"] = std::move(platform_checks);
        std::cout << output(false, 4, data, [&] {
            std::string text; for (const auto& b : blockers) { text += b; text += "; "; } return text; }()).dump(2) << '\n';
        return 4;
    }

    const int permit_number = static_cast<int>(state.object_value["permits"].array_value.size()) + 1;
    const std::string permit_id = args.has("permit-id") ? args.get("permit-id")
                                                      : "P-" + std::to_string(permit_number);
    Json permit;
    permit.type = Json::Type::Object;
    permit.object_value["id"] = Json(permit_id);
    permit.object_value["config_identity"] = Json(identity);
    permit.object_value["config"] = config_record->at("config");
    permit.object_value["crew"] = Json(args.get("crew"));
    Json routes_json(Json::Type::Array);
    for (const auto& walk : route) routes_json.array_value.push_back(Json(walk));
    permit.object_value["routes"] = std::move(routes_json);
    permit.object_value["window_s"] = Json(Json::Type::Array);
    permit.object_value["window_s"].array_value.push_back(Json(w0));
    permit.object_value["window_s"].array_value.push_back(Json(w1));
    permit.object_value["issued_at_s"] = Json(args.number("at", 0));
    permit.object_value["status"] = Json("active");
    permit.object_value["returned_at_s"] = Json(nullptr);
    permit.object_value["return_evidence"] = Json("");
    permit.object_value["risk_worst_ratio"] = Json(0.0);
    state.object_value["permits"].array_value.push_back(permit);
    append_event(state, "issue", permit_id + " " + args.get("crew") + " " + identity, args.number("at", 0));
    save_state(args.get("state"), state);
    std::cout << output(true, 0, permit).dump(2) << '\n';
    return 0;
}

int command_return(const LedgerArgs& args) {
    if (!args.has("state") || !args.has("permit-id")) {
        std::cerr << "return requires --state --permit-id\n"; return 2;
    }
    Json state = load_state(args.get("state"));
    Json* permit = find_permit(state, args.get("permit-id"));
    if (!permit) {
        std::cout << output(false, 4, Json(nullptr), "unknown permit").dump(2) << '\n';
        return 4;
    }
    if (args.has("crew") && permit->at("crew").as_string() != args.get("crew")) {
        std::cout << output(false, 8, *permit, "crew does not match permit").dump(2) << '\n';
        return 8;
    }
    if (args.has("identity") && permit->at("config_identity").as_string() != args.get("identity")) {
        std::cout << output(false, 8, *permit,
                           "return query uses a different configuration identity; old permit cannot be closed by new config").dump(2) << '\n';
        return 8;
    }
    if (permit->at("status").as_string() == "returned") {
        std::cout << output(true, 0, *permit).dump(2) << '\n';
        return 0;
    }
    permit->object_value["status"] = Json("returned");
    permit->object_value["returned_at_s"] = Json(args.number("at", 0));
    permit->object_value["return_evidence"] = Json(args.get("evidence", "actual-return-readback"));
    append_event(state, "return", permit->at("id").as_string() + " released", args.number("at", 0));
    save_state(args.get("state"), state);
    std::cout << output(true, 0, *permit).dump(2) << '\n';
    return 0;
}

int command_query(const LedgerArgs& args) {
    if (!args.has("state")) { std::cerr << "query requires --state\n"; return 2; }
    Json state = load_state(args.get("state"));
    Json filtered = default_state();
    filtered.object_value["current_identity"] = state.at("current_identity");
    filtered.object_value["current_config"] = state.at("current_config");
    filtered.object_value["revision"] = state.at("revision");
    filtered.object_value["configs"] = state.at("configs");
    Json permits(Json::Type::Array);
    for (const Json& permit : state.object_value["permits"].array_value) {
        if (args.has("crew") && permit.at("crew").as_string() != args.get("crew")) continue;
        if (args.has("identity") &&
            permit.at("config_identity").as_string() != args.get("identity")) continue;
        if (args.has("active-only") && permit.at("status").as_string() != "active") continue;
        permits.array_value.push_back(permit);
    }
    filtered.object_value["permits"] = std::move(permits);
    filtered.object_value["events"] = state.at("events");
    std::cout << output(true, 0, filtered).dump(2) << '\n';
    return 0;
}

}  // namespace

int run_ledger(int argc, char** argv) {
    try {
        LedgerArgs args = parse_ledger_args(argc, argv);
        if (args.action.empty() || args.action == "help" || args.action == "--help") {
            std::cout <<
                "ledger actions: init | submit-config | confirm-config | activate-config | issue | return | query\n"
                "Common options: --state LEDGER.json\n"
                "Issue example: ledger issue --state L.json --identity QX334/C16 --config C16 "
                "--station data/station.json --shift data/shift.json --crew qa-east "
                "--routes W21,W03 --window 140,210 --at 144\n";
            return args.action.empty() ? 2 : 0;
        }
        if (args.action == "init") return command_init(args);
        if (args.action == "submit-config") return command_submit_config(args);
        if (args.action == "confirm-config") return command_confirm_config(args);
        if (args.action == "activate-config") return command_activate_config(args);
        if (args.action == "issue") return command_issue(args);
        if (args.action == "return") return command_return(args);
        if (args.action == "query") return command_query(args);
        std::cerr << "unknown ledger action: " << args.action << '\n';
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "ledger fatal: " << error.what() << '\n';
        return 1;
    }
}

}  // namespace permit
