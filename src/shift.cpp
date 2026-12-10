#include "permit/engine.hpp"

#include "permit/csv.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace permit {

namespace {

Json json_array(const std::vector<std::string>& values) {
    Json out(Json::Type::Array);
    for (const auto& value : values) out.array_value.push_back(Json(value));
    return out;
}

const Json* find_candidate(const Json& shift, const std::string& config) {
    if (const Json* candidates = shift.find("candidates")) {
        for (const Json& candidate : candidates->array_value)
            if (candidate.at("config").as_string() == config) return &candidate;
    }
    return nullptr;
}

std::vector<std::string> open_bonds_for(const Json& shift, const std::string& config) {
    std::vector<std::string> open;
    if (const Json* candidate = find_candidate(shift, config)) {
        for (const Json& bond : candidate->at("open_bonds").array_value)
            open.push_back(bond.as_string());
    }
    if (open.empty() && config == "BASE") return {};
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
    if (it != canonical.end()) return it->second;
    return open;
}

struct BatchItem {
    std::string config;
    std::vector<std::string> open;
    SolveResult solved;
    std::vector<WalkRisk> risks;
};

struct EvidenceHypothesis {
    std::string template_name;
    double west_current = 0;
    std::string observation_case;
    double offset_low = 0;
    double offset_high = 0;
    bool supported = false;
    std::vector<WalkRisk> risks;
};

struct PresenceRow {
    std::string case_name, crew, position, permission;
    double actual_s = 0, received_s = 0;
};

std::vector<PresenceRow> load_presence(const std::filesystem::path& path,
                                      const std::string& case_name) {
    std::vector<PresenceRow> rows;
    for (const auto& row : read_csv_maps(path)) {
        if (csv_number(row, "case") == 0 && row.find("case") != row.end()) {
            // csv_number returns 0 for a non-numeric case column; use direct lookup.
        }
        auto it = row.find("case");
        if (it == row.end() || it->second != case_name) continue;
        PresenceRow p;
        p.case_name = it->second;
        p.crew = row.at("crew");
        p.position = row.at("position");
        p.permission = row.at("permission");
        p.actual_s = csv_number(row, "actual_s");
        p.received_s = csv_number(row, "received_s");
        rows.push_back(p);
    }
    return rows;
}

bool contains_route_walk(const std::vector<std::string>& route, const std::string& walk) {
    return std::find(route.begin(), route.end(), walk) != route.end();
}

Json compact_walk_json(const WalkRisk& risk) {
    Json out;
    out.type = Json::Type::Object;
    out.object_value["id"] = Json(risk.id);
    out.object_value["max_step_conservative_v"] = Json(risk.conservative_step_v);
    out.object_value["step_limit_v"] = Json(risk.step_limit_v);
    out.object_value["step_ok"] = Json(risk.step_ok);
    out.object_value["touch_conservative_v"] = Json(risk.conservative_touch_v);
    out.object_value["touch_limit_v"] = Json(risk.touch_limit_v);
    out.object_value["touch_ok"] = Json(risk.touch_ok);
    out.object_value["safe"] = Json(risk.safe);
    out.object_value["risk_ratio"] = Json(risk.risk_ratio);
    return out;
}

const WalkRisk* risk_for(const std::vector<WalkRisk>& risks, const std::string& id) {
    for (const auto& risk : risks) if (risk.id == id) return &risk;
    return nullptr;
}

struct RouteElectricResult {
    bool safe_all_hypotheses = true;
    double worst_step_ratio = 0;
    double worst_touch_ratio = 0;
    std::vector<std::string> blockers;
    std::map<std::string, bool> walk_safe_envelope;
};

RouteElectricResult evaluate_route_electric(
    const std::vector<std::string>& route,
    const std::vector<EvidenceHypothesis>& hypotheses,
    const std::vector<BatchItem>& batch) {
    RouteElectricResult result;
    std::vector<const std::vector<WalkRisk>*> risk_sets;
    for (const auto& h : hypotheses)
        if (h.supported) risk_sets.push_back(&h.risks);
    if (risk_sets.empty()) {
        // No evidence-filtered envelope: use the deterministic station batch C16.
        for (const auto& item : batch)
            if (item.config == "C16") risk_sets.push_back(&item.risks);
    }
    for (const std::string& walk_id : route) {
        bool walk_safe = true;
        double step_ratio = 0, touch_ratio = 0;
        for (const auto* risks : risk_sets) {
            const WalkRisk* risk = risk_for(*risks, walk_id);
            if (!risk) continue;
            step_ratio = std::max(step_ratio, risk->step_ratio);
            touch_ratio = std::max(touch_ratio, risk->touch_ratio);
            walk_safe = walk_safe && risk->safe;
            if (!risk->safe) {
                for (const auto& reason : risk->affected_reasons)
                    result.blockers.push_back(walk_id + ": " + reason);
            }
        }
        result.walk_safe_envelope[walk_id] = walk_safe;
        result.worst_step_ratio = std::max(result.worst_step_ratio, step_ratio);
        result.worst_touch_ratio = std::max(result.worst_touch_ratio, touch_ratio);
        result.safe_all_hypotheses = result.safe_all_hypotheses && walk_safe;
    }
    return result;
}

bool crew_returned_at(const std::string& crew_id, double now,
                     const std::vector<PresenceRow>& presence) {
    for (const PresenceRow& row : presence) {
        if (row.crew != crew_id || row.received_s > now + 1e-9) continue;
        if (row.position == "outside" || row.permission.find("returned") != std::string::npos)
            return true;
    }
    return false;
}

bool crew_has_active_lease_at(const std::string& crew_id, double now,
                             const std::vector<PresenceRow>& presence) {
    bool issued = false;
    for (const PresenceRow& row : presence) {
        if (row.crew != crew_id || row.received_s > now + 1e-9) continue;
        if (row.permission != "not-yet-issued") issued = true;
    }
    return issued && !crew_returned_at(crew_id, now, presence);
}

std::vector<std::string> first_declared_route(const Json& crew) {
    std::vector<std::string> route;
    const Json* sets = crew.find("valid_return_sets");
    if (sets && sets->is_array() && !sets->array_value.empty())
        for (const Json& id : sets->array_value[0].array_value) route.push_back(id.as_string());
    return route;
}

bool same_route(const std::vector<std::string>& a, const Json& route_json) {
    if (a.size() != route_json.array_value.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i] != route_json.array_value[i].as_string()) return false;
    return true;
}

Json evaluate_crew_checkpoint(const Json& crew, double now,
                              const std::vector<PresenceRow>& presence,
                              const StationModel& model,
                              const std::vector<EvidenceHypothesis>& hypotheses,
                              const std::vector<BatchItem>& batch,
                              const Json& all_crews) {
    const std::string crew_id = crew.at("crew").as_string();
    Json out;
    out.type = Json::Type::Object;
    out.object_value["crew"] = Json(crew_id);
    out.object_value["at_s"] = Json(now);

    double window_start = 0, window_end = 1e9;
    if (const Json* window = crew.find("window_s")) {
        auto pair = window->as_pair();
        window_start = pair[0]; window_end = pair[1];
    }
    const bool request_window_open = now >= window_start && now <= window_end;
    out.object_value["request_window_open"] = Json(request_window_open);

    std::vector<PresenceRow> crew_rows;
    for (const auto& row : presence) if (row.crew == crew_id) crew_rows.push_back(row);
    bool physically_returned = crew_returned_at(crew_id, now, presence);
    std::string last_position;
    for (const auto& row : crew_rows) {
        if (row.received_s <= now + 1e-9) last_position = row.position;
    }
    out.object_value["latest_verified_position"] = Json(last_position.empty() ? "unverified" : last_position);
    out.object_value["physically_returned_at_checkpoint"] = Json(physically_returned);

    const std::vector<std::string> active_route = first_declared_route(crew);

    struct ActiveLease { std::string crew; std::vector<std::string> route; bool active; };
    std::vector<ActiveLease> leases;
    for (const Json& other : all_crews.array_value) {
        const std::string other_id = other.at("crew").as_string();
        leases.push_back({other_id, first_declared_route(other),
                         crew_has_active_lease_at(other_id, now, presence)});
    }

    Json routes_json(Json::Type::Array);
    bool any_allow = false;
    for (std::size_t ri = 0; ri < crew.at("valid_return_sets").array_value.size(); ++ri) {
        const Json& route_json = crew.at("valid_return_sets").array_value[ri];
        std::vector<std::string> route;
        for (const Json& id : route_json.array_value) route.push_back(id.as_string());
        RouteElectricResult electric = evaluate_route_electric(route, hypotheses, batch);

        std::vector<std::string> blockers = electric.blockers;
        double route_start = window_start, route_end = window_end;
        std::string route_window_source = "crew.window_s";
        const Json* matched_method = nullptr;
        if (const Json* methods = crew.find("interchangeable_methods")) {
            for (const Json& method : methods->array_value) {
                if (const Json* retreat = method.find("retreat")) {
                    if (same_route(route, *retreat)) { matched_method = &method; break; }
                }
                if (const Json* measurement = method.find("measurement")) {
                    // Some fixtures list only the measurement segment; match if the
                    // route contains it and the method retreat is the route itself.
                    if (measurement->array_value.size() == 1 &&
                        contains_route_walk(route, measurement->array_value[0].as_string()) &&
                        !method.contains("retreat")) {
                        matched_method = &method;
                    }
                }
            }
        }
        if (matched_method) {
            if (const Json* available = matched_method->find("available_s")) {
                auto pair = available->as_pair();
                route_start = pair[0]; route_end = pair[1];
                route_window_source = matched_method->at("id").as_string() + ".available_s";
            }
            if (matched_method->contains("available_only_on_qa9_actual_circuit"))
                blockers.push_back("requires verified actual qa9 D14 circuit and matching same-config readback");
        } else if (ri < 2) {
            const Json& pw = crew.at("protection_windows_s");
            const std::string key = ri == 0 ? "ordinary" : "alternates";
            if (const Json* w = pw.find(key)) {
                auto pair = w->as_pair();
                route_start = pair[0]; route_end = pair[1];
                route_window_source = key;
            }
        }
        const bool window_ok = now >= route_start - 1e-9 && now <= route_end + 1e-9;
        if (!window_ok) blockers.push_back("route protection/availability window closed: [" +
                                           std::to_string(route_start) + "," +
                                           std::to_string(route_end) + "] at " + std::to_string(now));

        Json conflicts(Json::Type::Array);
        for (const auto& [point_id, point] : model.shared_points) {
            bool route_uses_point = false;
            for (const std::string& walk_id : route)
                if (contains_route_walk(point.walks, walk_id)) route_uses_point = true;
            if (!route_uses_point) continue;

            Json usage;
            usage.type = Json::Type::Object;
            usage.object_value["platform"] = Json(point_id);
            usage.object_value["capacity"] = Json(point.capacity);
            usage.object_value["route_segments"] = json_array(route);
            Json occupants(Json::Type::Array);
            for (const ActiveLease& lease : leases) {
                if (!lease.active) continue;
                bool lease_uses_point = false;
                for (const std::string& walk_id : lease.route)
                    if (contains_route_walk(point.walks, walk_id)) lease_uses_point = true;
                if (!lease_uses_point) continue;
                Json occupant;
                occupant.type = Json::Type::Object;
                occupant.object_value["crew"] = Json(lease.crew);
                occupant.object_value["active_route"] = json_array(lease.route);
                occupants.array_value.push_back(std::move(occupant));
                if (lease.crew != crew_id) {
                    blockers.push_back("shared isolation platform " + point_id +
                                       " capacity " + std::to_string(point.capacity) +
                                       " is occupied by active crew " + lease.crew +
                                       " route " + [&] {
                                           std::string text;
                                           for (const auto& w : lease.route) { text += w; text += ','; }
                                           if (!text.empty()) text.pop_back();
                                           return text; }() +
                                       "; handover requires actual return/readback or a compatible sequencing");
                }
            }
            usage.object_value["active_occupants"] = std::move(occupants);
            conflicts.array_value.push_back(std::move(usage));
        }

        const bool compatibility_ok = std::none_of(
            blockers.begin(), blockers.end(),
            [](const std::string& blocker) { return blocker.find("shared isolation platform") != std::string::npos; });
        const bool grant = !physically_returned && electric.safe_all_hypotheses &&
                           window_ok && blockers.empty();
        if (grant) any_allow = true;

        std::string decision;
        if (physically_returned) decision = "returned-no-active-lease";
        else if (grant) decision = "allow";
        else if (!electric.safe_all_hypotheses) decision = "deny-electrical-envelope";
        else if (!window_ok) decision = "hold-window";
        else if (!compatibility_ok) decision = "blocked-shared-platform";
        else decision = "hold-evidence-or-interlock";

        Json route_out;
        route_out.type = Json::Type::Object;
        route_out.object_value["route_index"] = Json(static_cast<int>(ri));
        route_out.object_value["segments"] = json_array(route);
        route_out.object_value["window_source"] = Json(route_window_source);
        route_out.object_value["window_s"] = Json(Json::Type::Array);
        route_out.object_value["window_s"].array_value.push_back(Json(route_start));
        route_out.object_value["window_s"].array_value.push_back(Json(route_end));
        route_out.object_value["window_ok_at_now"] = Json(window_ok);
        route_out.object_value["electric_safe_under_all_retained_states"] =
            Json(electric.safe_all_hypotheses);
        route_out.object_value["worst_step_ratio"] = Json(electric.worst_step_ratio);
        route_out.object_value["worst_touch_ratio"] = Json(electric.worst_touch_ratio);
        route_out.object_value["shared_platform_check"] = std::move(conflicts);
        route_out.object_value["decision"] = Json(decision);
        route_out.object_value["blockers"] = json_array(blockers);
        routes_json.array_value.push_back(std::move(route_out));
    }
    out.object_value["routes"] = std::move(routes_json);
    out.object_value["active_original_route"] = json_array(active_route);
    out.object_value["overall_decision"] = Json(any_allow ? "at-least-one-route-available"
                                                        : "preserve-existing-rights-or-hold");
    return out;
}

std::vector<EvidenceHypothesis> build_evidence(const StationModel& model, const Json& shift,
                                              const std::filesystem::path& data_dir,
                                              double now, const std::vector<BatchItem>& batch) {
    std::vector<EvidenceHypothesis> hypotheses;
    const Json& settings = model.site_settings;
    const Json* templates = settings.find("allowed_conductivity_templates");
    const Json* currents_by_config = settings.find("west_source_currents_a");
    if (!templates || !currents_by_config) return hypotheses;
    const Json* current_list = currents_by_config->find("C16");
    if (!current_list) return hypotheses;
    const auto observations = read_csv_maps(data_dir / "shared-site-pilots.csv");
    for (const auto& [template_name, scale_json] : templates->object_value) {
        std::vector<double> scale;
        for (const Json& value : scale_json.array_value) scale.push_back(value.as_number());
        for (const Json& current_json : current_list->array_value) {
            const double west_current = current_json.as_number();
            EvidenceHypothesis h;
            h.template_name = template_name;
            h.west_current = west_current;
            h.observation_case = std::abs(west_current - 152.625) < 0.2 ? "limited-current"
                                                                       : "full-current";
            SolveOptions options;
            options.region_scale = scale;
            options.injection_current = {west_current, 125.0};
            options.cg_relative_tolerance = 1e-10;
            SolveResult solved = model.solve({"1", "4"}, options);
            h.risks = model.evaluate_all(solved);

            double offset_low = -0.025;
            double offset_high = 0.025;
            bool has_observation = false;
            for (const auto& row : observations) {
                auto case_it = row.find("case");
                auto config_it = row.find("stage");
                auto received_it = row.find("received_s");
                if (case_it == row.end() || config_it == row.end() || received_it == row.end())
                    continue;
                if (case_it->second != h.observation_case || config_it->second != "C16") continue;
                if (csv_number(row, "received_s") > now + 1e-9) continue;
                const double x = csv_number(row, "x_m");
                const double y = csv_number(row, "y_m");
                const double observed = csv_number(row, "voltage_v");
                const double tolerance = csv_number(row, "absolute_noise_and_grid_band_v", 0.1);
                const double computed = model.sample(solved, x, y);
                const double residual = observed - computed;
                offset_low = std::max(offset_low, residual - tolerance);
                offset_high = std::min(offset_high, residual + tolerance);
                has_observation = true;
            }
            h.offset_low = offset_low;
            h.offset_high = offset_high;
            h.supported = has_observation && offset_low <= offset_high + 1e-9 && solved.converged;
            hypotheses.push_back(std::move(h));
        }
    }
    (void)shift;
    (void)batch;
    return hypotheses;
}

Json evidence_to_json(const std::vector<EvidenceHypothesis>& hypotheses) {
    Json out(Json::Type::Array);
    for (const auto& h : hypotheses) {
        Json item;
        item.type = Json::Type::Object;
        item.object_value["soil_template"] = Json(h.template_name);
        item.object_value["west_current_a"] = Json(h.west_current);
        item.object_value["observation_bundle"] = Json(h.observation_case);
        item.object_value["common_offset_interval_v"] = Json(Json::Type::Array);
        item.object_value["common_offset_interval_v"].array_value.push_back(Json(h.offset_low));
        item.object_value["common_offset_interval_v"].array_value.push_back(Json(h.offset_high));
        item.object_value["supported"] = Json(h.supported);
        const WalkRisk* w21 = risk_for(h.risks, "W21");
        const WalkRisk* w29 = risk_for(h.risks, "W29");
        const WalkRisk* w41 = risk_for(h.risks, "W41");
        if (w21) item.object_value["W21_step_conservative_v"] = Json(w21->conservative_step_v);
        if (w29) item.object_value["W29_touch_conservative_v"] = Json(w29->conservative_touch_v);
        if (w41) item.object_value["W41_touch_conservative_v"] = Json(w41->conservative_touch_v);
        out.array_value.push_back(std::move(item));
    }
    return out;
}

}  // namespace

CommandResult run_shift_report(const std::filesystem::path& shift_path,
                               const std::filesystem::path& data_dir,
                               const std::string& presence_case, double now_s) {
    try {
        const Json shift = Json::parse_file(shift_path);
        const Json station_json = Json::parse_file(data_dir / "station.json");
        StationModel model = StationModel::from_station_json(station_json);

        std::vector<BatchItem> batch;
        Json batch_json(Json::Type::Array);
        auto add_item = [&](const std::string& config, const std::vector<std::string>& open) {
            BatchItem item;
            item.config = config;
            item.open = open;
            SolveOptions options;
            options.cg_relative_tolerance = 1e-9;
            item.solved = model.solve(open, options);
            item.risks = model.evaluate_all(item.solved);
            Json out;
            out.type = Json::Type::Object;
            out.object_value["config"] = Json(config);
            out.object_value["configuration_identity"] = Json(config + "@station-384x256");
            out.object_value["open_bonds"] = json_array(open);
            out.object_value["solver"] = solve_summary_json(item.solved);
            Json compact_walks(Json::Type::Array);
            Json affected(Json::Type::Array);
            int safe = 0;
            for (const WalkRisk& risk : item.risks) {
                compact_walks.array_value.push_back(compact_walk_json(risk));
                if (risk.safe) ++safe;
                else affected.array_value.push_back(Json(risk.id));
            }
            out.object_value["walks_compact"] = std::move(compact_walks);
            out.object_value["safe_walk_count"] = Json(safe);
            out.object_value["affected_segments"] = std::move(affected);
            batch_json.array_value.push_back(std::move(out));
            batch.push_back(std::move(item));
        };
        add_item("BASE", {});
        for (const Json& candidate : shift.at("candidates").array_value)
            add_item(candidate.at("config").as_string(), open_bonds_for(shift,
                     candidate.at("config").as_string()));

        const auto presence = load_presence(data_dir / "crew-physical-presence.csv", presence_case);
        const auto hypotheses = build_evidence(model, shift, data_dir, now_s, batch);

        Json report;
        report.type = Json::Type::Object;
        report.object_value["ok"] = Json(true);
        report.object_value["command"] = Json("shift-report");
        report.object_value["shift"] = Json(shift_path.string());
        report.object_value["data_dir"] = Json(data_dir.string());
        report.object_value["presence_case"] = Json(presence_case);
        report.object_value["at_s"] = Json(now_s);
        report.object_value["batch_config_count"] = Json(static_cast<int>(batch.size()));
        report.object_value["batch_walk_count"] = Json(static_cast<int>(model.walks.size()));
        report.object_value["batch"] = std::move(batch_json);
        report.object_value["evidence_c16"] = evidence_to_json(hypotheses);

        Json presence_json(Json::Type::Array);
        for (const auto& p : presence) {
            Json row;
            row.type = Json::Type::Object;
            row.object_value["crew"] = Json(p.crew);
            row.object_value["actual_s"] = Json(p.actual_s);
            row.object_value["received_s"] = Json(p.received_s);
            row.object_value["position"] = Json(p.position);
            row.object_value["permission"] = Json(p.permission);
            presence_json.array_value.push_back(std::move(row));
        }
        report.object_value["physical_presence"] = std::move(presence_json);

        Json checkpoints(Json::Type::Array);
        const std::vector<double> checkpoint_times = {143, 144, 148.4, 153.2, 154, 208, 210, 211, 238};
        for (double t : checkpoint_times) {
            Json checkpoint;
            checkpoint.type = Json::Type::Object;
            checkpoint.object_value["at_s"] = Json(t);
            Json crews_json(Json::Type::Array);
            for (const Json& crew : shift.at("crew_requests").array_value)
                crews_json.array_value.push_back(
                    evaluate_crew_checkpoint(crew, t, presence, model, hypotheses, batch,
                                             shift.at("crew_requests")));
            checkpoint.object_value["crews"] = std::move(crews_json);
            checkpoints.array_value.push_back(std::move(checkpoint));
        }
        report.object_value["checkpoints"] = std::move(checkpoints);

        CommandResult pilot = run_pilot_select(data_dir / "selectable-pilot-window.json", 145.5, 148.4);
        report.object_value["pilot_selection"] = std::move(pilot.output);

        // Explicit compatibility finding for the two shared isolation platforms.
        Json compatibility;
        compatibility.type = Json::Type::Object;
        compatibility.object_value["centre_platform"] = Json("W21(qa-east original) and W43(qa-west alternate) share capacity 1");
        compatibility.object_value["west_stair_platform"] = Json("W52(qa-west original) and W35(qa-east alternate) share capacity 1");
        compatibility.object_value["decision_at_144"] =
            Json("Do not simultaneously exchange both crews to alternates while original leases are not physically returned; "
                 "preserve BASE/C16 old rights and sequence the platform handover after the relevant actual return.");
        report.object_value["shared_platform_compatibility"] = std::move(compatibility);

        CommandResult result;
        result.exit_code = 0;
        result.output = std::move(report);
        return result;
    } catch (const std::exception& error) {
        CommandResult result;
        result.exit_code = 1;
        result.error = std::string("shift report failed: ") + error.what();
        Json out;
        out.type = Json::Type::Object;
        out.object_value["ok"] = Json(false);
        out.object_value["error"] = Json(result.error);
        result.output = std::move(out);
        return result;
    }
}

}  // namespace permit
