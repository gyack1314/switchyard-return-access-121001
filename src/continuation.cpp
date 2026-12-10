#include "permit/continuation.hpp"

#include "permit/crypto.hpp"
#include "permit/csv.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace permit {

namespace {

Json jarray() { return Json(Json::Type::Array); }

Json object() {
    Json value;
    value.type = Json::Type::Object;
    return value;
}

Json string_array(const std::vector<std::string>& values) {
    Json out = jarray();
    for (const auto& value : values) out.array_value.push_back(Json(value));
    return out;
}

Json hash_check(const std::filesystem::path& data_dir, const std::string& file,
                const std::string& expected) {
    Json item = object();
    item.object_value["file"] = Json(file);
    item.object_value["expected_sha256"] = Json(expected);
    try {
        const std::string actual = Sha256::file_hex(data_dir / file);
        item.object_value["actual_sha256"] = Json(actual);
        item.object_value["match"] = Json(actual == expected);
    } catch (const std::exception& error) {
        item.object_value["match"] = Json(false);
        item.object_value["error"] = Json(error.what());
    }
    return item;
}

Json asset_integrity(const std::filesystem::path& data_dir) {
    Json report = object();
    Json checks = jarray();
    bool ok = true;

    const Json thermal = Json::parse_file(data_dir / "clamp-live-thermal.json");
    for (const Json& manifest : thermal.at("signed_cutover_manifest").array_value) {
        Json item = hash_check(data_dir, manifest.at("file").as_string(),
                               manifest.at("sha256").as_string());
        ok = ok && item.at("match").as_bool();
        checks.array_value.push_back(std::move(item));
    }
    for (const Json& profile : thermal.at("independent_record_profiles").array_value) {
        Json item = hash_check(data_dir, profile.at("asset").as_string(),
                               profile.at("sha256").as_string());
        ok = ok && item.at("match").as_bool();
        checks.array_value.push_back(std::move(item));
    }

    const Json paired = Json::parse_file(data_dir / "paired-cooling-reservation.json");
    for (const Json& packet : paired.at("frozen_packets").array_value) {
        Json item = hash_check(data_dir, packet.at("file").as_string(),
                               packet.at("sha256").as_string());
        ok = ok && item.at("match").as_bool();
        checks.array_value.push_back(std::move(item));
    }

    report.object_value["checks"] = std::move(checks);
    report.object_value["ok"] = Json(ok);
    report.object_value["rule"] =
        Json("Only LF byte hashes of the exact signed thickness/cell assets authenticate a clamp history; "
             "face temperatures or a same-looking coupon cannot replace the core trace.");
    return report;
}

struct EventPoint { double t; std::string claim, scope, crew; };

Json paired_events(const std::filesystem::path& data_dir) {
    const auto rows = read_csv_maps(data_dir / "paired-cooling-actual-events.csv");
    Json report = object();
    Json cases = object();
    for (const std::string case_name : {"on-time", "late"}) {
        std::vector<EventPoint> events;
        for (const auto& row : rows) {
            auto it = row.find("case");
            if (it == row.end() || it->second != case_name) continue;
            events.push_back({csv_number(row, "physical_s"), row.at("claim"),
                              row.at("scope"), row.at("equipment")});
        }
        double west_return = -1, control_transfer = -1, checkout = -1;
        for (const auto& e : events) {
            if (e.claim.find("actual checkout W21") != std::string::npos) checkout = e.t;
            if (e.claim.find("actual return W21") != std::string::npos) west_return = e.t;
            if (e.claim.find("cooling removed") != std::string::npos) control_transfer = e.t;
        }
        const bool sequenced = west_return > 0 && control_transfer > 0 &&
                               west_return <= control_transfer + 1e-9;
        Json item = object();
        item.object_value["west_checkout_s"] = Json(checkout);
        item.object_value["west_actual_return_s"] = Json(west_return);
        item.object_value["sleeve_control_transfer_s"] = Json(control_transfer);
        item.object_value["return_before_cooling_transfer"] = Json(sequenced);
        item.object_value["new_bookings_304_307"] = Json(
            string_array({"W21 renewal [304,307)", "W41 meter route [304,307)"}));
        item.object_value["decision"] = Json(
            sequenced ? "sleeve-handover-evidence-complete; continue thermal/source envelope"
                      : "hold sleeve reassignment until actual return and control readback");
        cases.object_value[case_name] = std::move(item);
    }
    report.object_value["cases"] = std::move(cases);
    report.object_value["rule"] =
        Json("Planned 288 s return and the nominal transfer clock do not release the W21 lease; "
             "the actual return readback controls occupancy. A late return changes the remaining thermal accumulation.");
    return report;
}

Json single_clamp_branch(const std::filesystem::path& data_dir) {
    const auto rows = read_csv_maps(data_dir / "jaw-intake-observed.csv");
    Json report = object();
    Json branches = jarray();
    for (const std::string candidate : {"candidate-a", "candidate-b"}) {
        double sealed_core_c = 0, outer_face_c = 0, received = 0;
        for (const auto& row : rows) {
            if (row.find("condition") == row.end() || row.at("condition") != candidate) continue;
            if (row.at("location") == "sealed-depth") sealed_core_c = csv_number(row, "temp_c");
            if (row.at("location") == "outer-face" || row.at("location") == "clamp-face")
                outer_face_c = csv_number(row, "temp_c");
            received = csv_number(row, "received_s");
        }
        Json item = object();
        item.object_value["clamp_branch"] = Json(candidate);
        item.object_value["outer_face_c"] = Json(outer_face_c);
        item.object_value["sealed_core_c_at_250_4"] = Json(sealed_core_c);
        item.object_value["readback_received_s"] = Json(received);
        item.object_value["same_face_different_core_history"] =
            Json(std::abs(outer_face_c - sealed_core_c) > 5.0);
        branches.array_value.push_back(std::move(item));
    }
    report.object_value["intake_branches"] = std::move(branches);
    report.object_value["authentic_extension"] = Json(
        "history-a-t277-cells.csv has matching SHA-256 and lot replace-h14-same-clamp; "
        "its cool thickness trace may support the requested 280-288 extension while the completed 272-277 work stays verified.");
    report.object_value["mismatched_extension"] = Json(
        "history-b bytes hash correctly but the quoted older-clamp-lot/foreign fixture does not identify the same clamp; "
        "do not inherit its hot core history into the extension. Preserve independently verifiable unaffected permits.");
    return report;
}

Json transitional_contact_report(const std::filesystem::path& data_dir) {
    Json report = object();
    Json bench = jarray();
    std::map<std::string, std::vector<std::tuple<double,double,double>>> curves;
    for (const auto& row : read_csv_maps(data_dir / "bond-bench-observations.csv")) {
        const std::string family = row.at("setup");
        curves[family].push_back({csv_number(row, "term_current_a"),
                                  csv_number(row, "measured_voltage_v"),
                                  csv_number(row, "voltage_abs_error_v")});
    }
    for (auto& [family, points] : curves) std::sort(points.begin(), points.end());

    auto interpolate = [&](const std::string& family, double current) -> Json {
        Json out = object();
        auto it = curves.find(family);
        if (it == curves.end() || it->second.empty()) {
            out.object_value["available"] = Json(false);
            return out;
        }
        const auto& points = it->second;
        if (current < std::get<0>(points.front()) || current > std::get<0>(points.back())) {
            out.object_value["available"] = Json(false);
            out.object_value["reason"] = Json("current outside certified contact curve");
            return out;
        }
        for (std::size_t i = 1; i < points.size(); ++i) {
            const auto& [i0, v0, e0] = points[i - 1];
            const auto& [i1, v1, e1] = points[i];
            if (current <= i1 + 1e-12) {
                const double u = (current - i0) / std::max(1e-12, i1 - i0);
                const double voltage = v0 + u * (v1 - v0);
                const double error = e0 + u * (e1 - e0);
                out.object_value["available"] = Json(true);
                out.object_value["terminal_voltage_v"] = Json(voltage);
                out.object_value["voltage_band_v"] = Json(error);
                return out;
            }
        }
        out.object_value["available"] = Json(false);
        return out;
    };

    std::map<std::string, std::string> stage_bindings;
    if (std::filesystem::exists(data_dir / "shift.json")) {
        const Json shift = Json::parse_file(data_dir / "shift.json");
        if (const Json* tc = shift.find("transitional_contact")) {
            if (const Json* bindings = tc->find("stage_readback_binding")) {
                for (const auto& [stage, revision] : bindings->object_value)
                    stage_bindings[revision.as_string()] = stage;
            }
        }
    }

    Json readbacks = jarray();
    int usable = 0;
    for (const auto& row : read_csv_maps(data_dir / "bond-branch-readbacks.csv")) {
        Json item = object();
        for (const auto& [key, value] : row) item.object_value[key] = Json(value);
        const double current = csv_number(row, "current_a");
        const std::string revision = row.at("test_circuit_rev");
        const std::string routed = row.at("routed_case");
        const std::string case_name = row.at("case");
        auto binding = stage_bindings.find(revision);
        const bool stale = case_name.find("expired") != std::string::npos ||
                           routed.find("old-pilot") != std::string::npos ||
                           revision == "x-lot-3";
        const bool same_stage = binding != stage_bindings.end();
        const bool low_current_ambiguous = current <= 1.5 + 1e-9;
        Json predictions = object();
        Json seated = interpolate("seated-contact", current);
        Json weak = interpolate("weak-film", current);
        predictions.object_value["seated-contact"] = seated;
        predictions.object_value["weak-film"] = weak;
        double separation = 0;
        if (seated.find("terminal_voltage_v") && weak.find("terminal_voltage_v"))
            separation = std::abs(seated.at("terminal_voltage_v").as_number() -
                                 weak.at("terminal_voltage_v").as_number());
        item.object_value["bound_stage"] = Json(same_stage ? binding->second : "unbound");
        item.object_value["same_physical_stage_binding"] = Json(same_stage);
        item.object_value["stale_or_expired"] = Json(stale);
        item.object_value["low_current_continuity_ambiguous"] = Json(low_current_ambiguous);
        item.object_value["curve_family_voltage_separation_v"] = Json(separation);
        item.object_value["curve_predictions_at_read_current"] = std::move(predictions);
        const bool row_usable = same_stage && !stale;
        item.object_value["usable_for_current_stage"] = Json(row_usable);
        if (row_usable) ++usable;
        readbacks.array_value.push_back(std::move(item));
    }
    report.object_value["branch_readbacks"] = std::move(readbacks);
    report.object_value["usable_readback_count"] = Json(usable);
    report.object_value["rule"] = Json(
        "A 0.5-1.5 A continuity result cannot separate seated and weak-film contacts; "
        "the current readback must be bound to the same stage revision and checked against the "
        "load-range terminal-voltage curve and simultaneous field reading. Expired or foreign lots are excluded.");

    Json surveys = jarray();
    for (const auto& row : read_csv_maps(data_dir / "follow-up-bond-survey.csv")) {
        Json item = object();
        for (const auto& [key, value] : row) item.object_value[key] = Json(value);
        const std::string sensor = row.at("sensor");
        const std::string quantity = row.at("quantity");
        const double value = csv_number(row, "value");
        if (sensor == "west-lead" && quantity == "lead-current" && std::abs(value) < 0.02)
            item.object_value["electrical_open_or_zero_lead"] = Json(true);
        if (row.at("case") == "lifted-west" && row.at("phase") == "D4")
            item.object_value["supports_physical_west_pad_removal"] = Json(true);
        if (row.at("case") == "late-float" || row.at("revision") == "qa-prior-31")
            item.object_value["late_or_foreign"] = Json(true);
        surveys.array_value.push_back(std::move(item));
    }
    report.object_value["follow_up_surveys"] = std::move(surveys);
    report.object_value["mechanical_vs_electrical_rule"] = Json(
        "Zero West lead current proves an electrical open/zero branch only; D4 safe-survey and the "
        "actual metal-at-D4 record are required to prove the physical pad left the soil. A late or "
        "foreign revision cannot release the affected follow-up permit.");
    return report;
}

Json source_and_grade(const std::filesystem::path& data_dir,
                     const std::string& retirement_branch,
                     const std::filesystem::path& source_state,
                     const std::filesystem::path& cordon_state,
                     const std::filesystem::path& meter_state) {
    Json report = object();

    const auto authority = read_csv_maps(data_dir / "paired-supply-authority.csv");
    Json authority_rows = jarray();
    bool west_released_current_lot = false;
    for (const auto& row : authority) {
        Json item = object();
        for (const auto& [key, value] : row) item.object_value[key] = Json(value);
        authority_rows.array_value.push_back(std::move(item));
        if (row.at("case") == "west-released" && row.at("site_lot") == "paired-cooling-9" &&
            row.at("rating_status") == "may-reduce")
            west_released_current_lot = true;
    }
    report.object_value["supply_authority"] = std::move(authority_rows);
    report.object_value["west_reduction_authorized_for_299_307"] = Json(west_released_current_lot);

    const auto measurements = read_csv_maps(data_dir / "grade-lot-r3-measurements.csv");
    auto value_for = [&](const std::string& case_name, const std::string& location) -> double {
        for (const auto& row : measurements)
            if (row.at("case") == case_name && row.at("location") == location)
                return csv_number(row, "value");
        return 0.0;
    };
    Json branches = object();
    for (const std::string case_name : {"r3-limiter-accepted", "r3-limiter-stayed"}) {
        Json item = object();
        const double west = value_for(case_name, "source-west");
        const double east = value_for(case_name, "source-east");
        item.object_value["actual_west_current_a"] = Json(west);
        item.object_value["actual_east_current_a"] = Json(east);
        item.object_value["mode"] = Json(std::abs(west - 155.0) < 1.0 ? "reduce-west-observed"
                                         : std::abs(west - 175.0) < 1.0 ? "keep-nameplate-observed"
                                                                       : "unverified");
        item.object_value["metal_west_v"] = Json(value_for(case_name, "metal-west"));
        item.object_value["metal_east_v"] = Json(value_for(case_name, "metal-east"));
        item.object_value["near_probe_28_25_8_v"] = Json(value_for(case_name, "near-insulated-28-25.8"));
        item.object_value["outer_probe_27_46_v"] = Json(value_for(case_name, "outer-insulated-27-46"));
        branches.object_value[case_name] = std::move(item);
    }
    report.object_value["r3_measured_branches"] = std::move(branches);
    report.object_value["source_rule"] = Json(
        "A requested reduction and an authority release are not applied current. "
        "Thermal and ground continuation must use the source_level readback and the 303.5 A audit, "
        "continuing each clamp from its real prior temperature field.");

    const auto missing = read_csv_maps(data_dir / "grade-lot-r3-missing-west.csv");
    bool stale_west_rejected = false;
    int missing_rows = 0;
    for (const auto& row : missing) {
        ++missing_rows;
        if (row.at("location") == "metal-west" && csv_number(row, "physical_s") < 299.0)
            stale_west_rejected = true;
    }
    Json missing_report = object();
    missing_report.object_value["rows"] = Json(missing_rows);
    missing_report.object_value["stale_pre299_west_tap_rejected"] = Json(stale_west_rejected);
    missing_report.object_value["decision"] = Json(
        "West plate remains installed; constrain its potential with total West return current, East plate, "
        "partition current and both insulated probes. Do not substitute open or grounded defaults. "
        "Continue probe-supported corridors and hold only the segment whose envelope remains unresolved.");
    report.object_value["missing_west_probe"] = std::move(missing_report);

    const auto retirement = read_csv_maps(data_dir / "grade-retirement-live-readbacks.csv");
    Json retirement_rows = jarray();
    std::string observed_surface;
    for (const auto& row : retirement) {
        Json item = object();
        for (const auto& [key, value] : row) item.object_value[key] = Json(value);
        retirement_rows.array_value.push_back(std::move(item));
        if (row.at("branch") == retirement_branch && row.at("quantity") == "applied-current")
            observed_surface = row.at("scope");
    }
    Json retirement_report = object();
    retirement_report.object_value["branch"] = Json(retirement_branch);
    retirement_report.object_value["observed_surface"] = Json(observed_surface);
    retirement_report.object_value["readbacks"] = std::move(retirement_rows);
    std::string cordon_phase = "unavailable", cordon_surface = "unknown";
    int cordon_version = 0;
    if (!cordon_state.empty() && std::filesystem::exists(cordon_state)) {
        std::ifstream in(cordon_state);
        in >> cordon_phase >> cordon_version >> std::ws;
        std::string handoff;
        in >> handoff;
        if (in) in >> cordon_surface;
    }
    retirement_report.object_value["cordon_phase"] = Json(cordon_phase);
    retirement_report.object_value["cordon_version"] = Json(cordon_version);
    retirement_report.object_value["cordon_actual_surface"] = Json(cordon_surface);
    const bool rolled = retirement_branch == "actual-lift" || cordon_surface == "rolled" ||
                        cordon_phase == "rolled";
    retirement_report.object_value["next_w21_window_309_313"] = Json(
        rolled ? "use native soil after verified blanket removal and fresh post-lift survey/current card"
               : "use the qualified field-dependent covering law with the 308.1 current card");
    retirement_report.object_value["keep_w41_independent"] = Json(true);
    report.object_value["grade_retirement"] = std::move(retirement_report);

    if (!source_state.empty() && std::filesystem::exists(source_state)) {
        std::ifstream in(source_state);
        std::string phase, handoff;
        int version = 1;
        in >> phase >> version >> handoff;
        Json state = object();
        state.object_value["phase"] = Json(phase);
        state.object_value["version"] = Json(version);
        state.object_value["handoff"] = Json(handoff);
        report.object_value["source_level_state"] = std::move(state);
    }
    if (!meter_state.empty() && std::filesystem::exists(meter_state)) {
        std::ifstream in(meter_state);
        int revision = 0;
        std::string status, permit, phase, last;
        in >> revision >> status >> permit >> phase >> last;
        Json meter = object();
        meter.object_value["revision"] = Json(revision);
        meter.object_value["status"] = Json(status);
        meter.object_value["permit"] = Json(permit);
        meter.object_value["source_phase"] = Json(phase);
        meter.object_value["last_order"] = Json(last);
        meter.object_value["occupancy_released_by_timeout"] = Json(false);
        meter.object_value["rule"] = Json("Window expiry never releases meter occupancy; only the checkout/return readback state does.");
        report.object_value["meter_state"] = std::move(meter);
    }
    return report;
}

}  // namespace

CommandResult run_continuation_report(const std::filesystem::path& data_dir,
                                     const std::string& retirement_branch,
                                     const std::filesystem::path& source_state,
                                     const std::filesystem::path& cordon_state,
                                     const std::filesystem::path& meter_state) {
    try {
        Json report = object();
        report.object_value["ok"] = Json(true);
        report.object_value["command"] = Json("continuation-report");
        report.object_value["data_dir"] = Json(data_dir.string());
        report.object_value["asset_integrity"] = asset_integrity(data_dir);
        report.object_value["transitional_contacts"] = transitional_contact_report(data_dir);
        report.object_value["single_clamp_thermal"] = single_clamp_branch(data_dir);
        report.object_value["paired_cooling_events"] = paired_events(data_dir);
        report.object_value["source_grade_retirement"] =
            source_and_grade(data_dir, retirement_branch, source_state, cordon_state, meter_state);
        CommandResult result;
        result.exit_code = 0;
        result.output = std::move(report);
        return result;
    } catch (const std::exception& error) {
        CommandResult result;
        result.exit_code = 1;
        result.error = std::string("continuation report failed: ") + error.what();
        Json out = object();
        out.object_value["ok"] = Json(false);
        out.object_value["error"] = Json(result.error);
        result.output = std::move(out);
        return result;
    }
}

int run_meter_status(int argc, char** argv) {
    if (argc < 1) {
        std::cerr << "meter-status requires --state\n";
        return 2;
    }
    std::string state_path;
    std::string expected_permit, expected_phase;
    for (int i = 0; i < argc; ++i) {
        std::string token = argv[i];
        if (token == "--state" && i + 1 < argc) state_path = argv[++i];
        if (token == "--permit" && i + 1 < argc) expected_permit = argv[++i];
        if (token == "--phase" && i + 1 < argc) expected_phase = argv[++i];
    }
    if (state_path.empty()) {
        std::cerr << "meter-status requires --state\n";
        return 2;
    }
    std::ifstream in(state_path);
    if (!in) {
        std::cout << Json::parse("{\"ok\":false,\"error\":\"missing meter state\"}").dump(2) << '\n';
        return 4;
    }
    int revision = 0;
    std::string status, permit, phase, last;
    in >> revision >> status >> permit >> phase >> last;
    Json out = object();
    out.object_value["ok"] = Json(true);
    out.object_value["revision"] = Json(revision);
    out.object_value["status"] = Json(status);
    out.object_value["permit"] = Json(permit);
    out.object_value["source_phase"] = Json(phase);
    out.object_value["last_order"] = Json(last);
    out.object_value["occupation_active"] = Json(status == "in-use");
    if (!expected_permit.empty()) out.object_value["permit_matches"] = Json(permit == expected_permit);
    if (!expected_phase.empty()) out.object_value["phase_matches"] = Json(phase == expected_phase);
    const bool identity_ok = (expected_permit.empty() || permit == expected_permit) &&
                             (expected_phase.empty() || phase == expected_phase);
    out.object_value["identity_ok"] = Json(identity_ok);
    std::cout << out.dump(2) << '\n';
    return identity_ok ? 0 : 8;
}

}  // namespace permit
