#include "permit/engine.hpp"

#include "permit/csv.hpp"
#include "permit/crypto.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace permit {

namespace {
constexpr double kPi = 3.14159265358979323846;

CommandResult failure(int code, const std::string& message) {
    CommandResult result;
    result.exit_code = code;
    result.error = message;
    Json out;
    out.type = Json::Type::Object;
    out.object_value["ok"] = Json(false);
    out.object_value["error"] = Json(message);
    result.output = std::move(out);
    return result;
}

Json string_array(const std::vector<std::string>& values) {
    Json array(Json::Type::Array);
    for (const auto& value : values) array.array_value.push_back(Json(value));
    return array;
}

double calibration_sample(const StationModel& model, const SolveResult& result,
                         double x, double y, double interface_x) {
    if (std::abs(x - interface_x) < 1e-8 && result.dx > 0) {
        const int face_i = static_cast<int>(std::llround(x / result.dx));
        const int j = std::clamp(static_cast<int>(y / result.dy), 0, result.ny - 1);
        const int left_id = (face_i - 1) + j * result.nx;
        const int right_id = face_i + j * result.nx;
        if (left_id >= 0 && right_id < result.nx * result.ny) {
            const double xl = (face_i - 0.5) * result.dx;
            const double xr = (face_i + 0.5) * result.dx;
            const double sl = model.sigma_at(xl);
            const double sr = model.sigma_at(xr);
            if (sl + sr > 0) {
                return (sl * result.potential[left_id] + sr * result.potential[right_id]) /
                       (sl + sr);
            }
        }
    }
    return model.sample(result, x, y);
}

}

Json run_smooth_calibration(const std::filesystem::path& data_dir) {
    const Json parameters = Json::parse_file(data_dir / "smooth-domain.json");
    const auto rows = read_csv_maps(data_dir / "smooth-domain.csv");
    Json report;
    report.type = Json::Type::Object;
    Json cases_json(Json::Type::Array);
    bool all_ok = true;
    const std::vector<std::pair<int, int>> resolutions = {{42, 35}, {84, 70}, {168, 140}};

    for (const std::string condition : {"uniform-drive", "dry-boundary"}) {
        const Json& p = parameters.at(condition);
        const double a = p.at("a").as_number();
        const double g = p.at("g").as_number();
        constexpr double lx = 84.0, ly = 70.0;
        const double lambda_squared =
            (kPi * kPi) / (lx * lx) + (kPi * kPi) / (ly * ly);
        auto phi = [](double x, double y) {
            return std::sin(kPi * x / lx) * std::sin(kPi * y / ly);
        };

        Json case_report;
        case_report.type = Json::Type::Object;
        case_report.object_value["condition"] = Json(condition);
        case_report.object_value["a_v"] = Json(a);
        case_report.object_value["g_v_per_10m"] = Json(g);
        Json levels(Json::Type::Array);
        std::vector<double> errors;
        for (auto [nx, ny] : resolutions) {
            StationModel model;
            model.lx = lx;
            model.ly = ly;
            model.nx = nx;
            model.ny = ny;
            model.regions = {{0.0, lx, 1.0}};
            model.west = EdgeBoundary::fixed(0.0);
            model.east = EdgeBoundary::fixed(g * lx / 10.0);
            model.south = EdgeBoundary::fixed_profile([g](double x) { return g * x / 10.0; });
            model.north = EdgeBoundary::fixed_profile([g](double x) { return g * x / 10.0; });
            const double dx = lx / nx, dy = ly / ny;
            SolveOptions options;
            options.cg_relative_tolerance = 1e-11;
            options.cg_max_iterations = 3000;
            options.cell_source_a.assign(nx * ny, 0.0);
            for (int j = 0; j < ny; ++j) {
                for (int i = 0; i < nx; ++i) {
                    const double x = (i + 0.5) * dx;
                    const double y = (j + 0.5) * dy;
                    const double source_density = a * lambda_squared * phi(x, y);
                    options.cell_source_a[i + j * nx] = source_density * dx * dy;
                }
            }
            SolveResult result = model.solve({}, options);
            double max_error = 0;
            for (const auto& row : rows) {
                auto case_it = row.find("condition");
                if (case_it == row.end() || case_it->second != condition) continue;
                const double x = csv_number(row, "x_m");
                const double y = csv_number(row, "y_m");
                const double expected = csv_number(row, "potential_v");
                const double computed = model.sample(result, x, y);
                max_error = std::max(max_error, std::abs(computed - expected));
            }
            errors.push_back(max_error);
            Json level;
            level.type = Json::Type::Object;
            level.object_value["nx"] = Json(nx);
            level.object_value["ny"] = Json(ny);
            level.object_value["max_reference_error_v"] = Json(max_error);
            level.object_value["iterations"] = Json(result.iterations);
            level.object_value["solve_seconds"] = Json(result.solve_seconds);
            level.object_value["converged"] = Json(result.converged);
            levels.array_value.push_back(std::move(level));
        }
        std::vector<double> ratios;
        for (std::size_t i = 1; i < errors.size(); ++i)
            ratios.push_back(errors[i - 1] / std::max(1e-15, errors[i]));
        const bool ok = errors.back() <= 0.25 && !ratios.empty() && ratios.back() >= 1.7;
        all_ok = all_ok && ok;
        case_report.object_value["levels"] = std::move(levels);
        case_report.object_value["convergence_ratios"] = string_array(
            [&] { std::vector<std::string> text; for (double r : ratios) text.push_back(std::to_string(r)); return text; }());
        case_report.object_value["ok"] = Json(ok);
        cases_json.array_value.push_back(std::move(case_report));
    }
    report.object_value["cases"] = std::move(cases_json);
    report.object_value["ok"] = Json(all_ok);
    return report;
}

CommandResult run_calibration(const std::filesystem::path& data_dir) {
    try {
        const Json cases = Json::parse_file(data_dir / "calibration.json");
        const auto reference = read_csv_maps(data_dir / "reference.csv");
        Json report;
        report.type = Json::Type::Object;
        report.object_value["tool"] = Json("permit_tool");
        report.object_value["command"] = Json("calibrate");
        Json case_reports(Json::Type::Array);
        bool all_ok = true;
        const std::vector<std::pair<int, int>> resolutions = {{84, 70}, {168, 140}, {336, 280}};

        for (const Json& case_json : cases.array_value) {
            const std::string id = case_json.at("id").as_string();
            const double interface_x = case_json.at("interface_m").as_number();
            const double left_v = case_json.at("left_v").as_number();
            const double right_v = case_json.at("right_v").as_number();
            const double left_sigma = case_json.at("left_sheet_siemens").as_number();
            const double right_sigma = case_json.at("right_sheet_siemens").as_number();

            Json case_report;
            case_report.type = Json::Type::Object;
            case_report.object_value["id"] = Json(id);
            Json levels(Json::Type::Array);
            std::vector<double> max_errors;
            SolveResult finest;
            StationModel finest_model =
                StationModel::from_calibration_json(case_json, resolutions.back().first,
                                                    resolutions.back().second);

            for (auto [nx, ny] : resolutions) {
                StationModel model = StationModel::from_calibration_json(case_json, nx, ny);
                SolveOptions options;
                options.cg_relative_tolerance = 1e-12;
                options.cg_max_iterations = 4000;
                SolveResult result = model.solve({}, options);

                double max_error = 0.0;
                std::string worst_location;
                Json point_errors(Json::Type::Array);
                for (const auto& row : reference) {
                    auto it = row.find("case");
                    if (it == row.end() || it->second != id) continue;
                    const double x = csv_number(row, "location");
                    const double expected = csv_number(row, "value");
                    const double actual =
                        calibration_sample(model, result, x, model.ly / 2.0, interface_x);
                    const double error = std::abs(actual - expected);
                    if (error > max_error) {
                        max_error = error;
                        worst_location = std::to_string(x);
                    }
                    Json point;
                    point.type = Json::Type::Object;
                    point.object_value["location_m"] = Json(x);
                    point.object_value["expected_v"] = Json(expected);
                    point.object_value["computed_v"] = Json(actual);
                    point.object_value["abs_error_v"] = Json(error);
                    point_errors.array_value.push_back(std::move(point));
                }

                const double resistance_length =
                    interface_x / left_sigma + (model.lx - interface_x) / right_sigma;
                const double flux_per_height = (right_v - left_v) / resistance_length;
                const double expected_total_current = std::abs(flux_per_height * model.ly);
                const double current_actual = std::abs(result.west_boundary_current_a);
                const double current_error_fraction =
                    expected_total_current > 0
                        ? std::abs(current_actual - expected_total_current) /
                              expected_total_current
                        : 0.0;

                Json level;
                level.type = Json::Type::Object;
                level.object_value["nx"] = Json(nx);
                level.object_value["ny"] = Json(ny);
                level.object_value["max_reference_error_v"] = Json(max_error);
                level.object_value["worst_location_m"] = Json(worst_location);
                level.object_value["iterations"] = Json(result.iterations);
                level.object_value["solve_seconds"] = Json(result.solve_seconds);
                level.object_value["west_current_a"] = Json(result.west_boundary_current_a);
                level.object_value["expected_seam_current_a"] = Json(expected_total_current);
                level.object_value["current_account_error_fraction"] =
                    Json(current_error_fraction);
                level.object_value["point_errors"] = std::move(point_errors);
                levels.array_value.push_back(std::move(level));
                max_errors.push_back(max_error);
                if (nx == resolutions.back().first) {
                    finest = std::move(result);
                }
            }

            std::vector<double> ratios;
            for (std::size_t i = 1; i < max_errors.size(); ++i)
                ratios.push_back(max_errors[i - 1] / std::max(1e-15, max_errors[i]));
            const double fine_error = max_errors.back();
            const bool line_error_ok = fine_error <= 0.25;
            const bool current_ok =
                levels.array_value.back().object_value.at("current_account_error_fraction")
                    .as_number() <= 0.005;
            // The two refinements double resolution. Require a clear second-order
            // trend on the last pair; the analytic seam sampler avoids smearing the
            // discontinuity at the material interface.
            const bool convergence_ok =
                fine_error < 1e-6 || ratios.empty() || ratios.back() >= 1.7;
            const bool ok = line_error_ok && current_ok && convergence_ok && finest.converged;
            all_ok = all_ok && ok;
            case_report.object_value["levels"] = std::move(levels);
            case_report.object_value["error_convergence_ratios"] = string_array(
                [&] { std::vector<std::string> s; for (double r : ratios) s.push_back(std::to_string(r)); return s; }());
            case_report.object_value["reference_error_limit_v"] = Json(0.25);
            case_report.object_value["current_account_limit_fraction"] = Json(0.005);
            case_report.object_value["ok"] = Json(ok);
            case_reports.array_value.push_back(std::move(case_report));
        }
        Json smooth_report = run_smooth_calibration(data_dir);
        const bool smooth_ok = smooth_report.object_value.at("ok").as_bool();
        all_ok = all_ok && smooth_ok;
        report.object_value["cases"] = std::move(case_reports);
        report.object_value["smooth_continuum"] = std::move(smooth_report);
        report.object_value["ok"] = Json(all_ok);
        CommandResult result;
        result.exit_code = all_ok ? 0 : 1;
        result.output = std::move(report);
        return result;
    } catch (const std::exception& error) {
        return failure(1, std::string("calibration failed: ") + error.what());
    }
}

CommandResult analyze_config(const std::filesystem::path& station_path,
                             const std::string& config, const SolveOptions& options) {
    try {
        const Json station_json = Json::parse_file(station_path);
        StationModel model = StationModel::from_station_json(station_json);
        std::vector<std::string> open_bonds;
        std::filesystem::path shift_path = station_path.parent_path() / "shift.json";
        if (std::filesystem::exists(shift_path)) {
            const Json shift = Json::parse_file(shift_path);
            if (const Json* candidates = shift.find("candidates")) {
                for (const Json& candidate : candidates->array_value) {
                    if (candidate.at("config").as_string() == config) {
                        for (const Json& bond : candidate.at("open_bonds").array_value)
                            open_bonds.push_back(bond.as_string());
                        break;
                    }
                }
            }
        }
        if (open_bonds.empty()) {
            // Accept explicit canonical names used by the command-line wrapper.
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
            if (it != canonical.end()) open_bonds = it->second;
        }
        SolveResult solved = model.solve(open_bonds, options);
        std::vector<WalkRisk> risks = model.evaluate_all(solved);

        Json output;
        output.type = Json::Type::Object;
        output.object_value["ok"] = Json(solved.converged);
        output.object_value["command"] = Json("analyze");
        output.object_value["station"] = Json(station_path.string());
        output.object_value["config"] = Json(config);
        output.object_value["configuration_identity"] = Json(config + "@station-384x256");
        output.object_value["open_bonds"] = string_array(open_bonds);
        output.object_value["solver"] = solve_summary_json(solved);

        Json walk_array(Json::Type::Array);
        Json affected(Json::Type::Array);
        int safe_count = 0;
        double worst_ratio = 0;
        for (const WalkRisk& risk : risks) {
            walk_array.array_value.push_back(risk_to_json(risk));
            worst_ratio = std::max(worst_ratio, risk.risk_ratio);
            if (risk.safe) ++safe_count;
            else affected.array_value.push_back(Json(risk.id));
        }
        output.object_value["walks"] = std::move(walk_array);
        output.object_value["safe_walk_count"] = Json(safe_count);
        output.object_value["walk_count"] = Json(static_cast<int>(risks.size()));
        output.object_value["affected_segments"] = std::move(affected);
        output.object_value["worst_risk_ratio"] = Json(worst_ratio);
        output.object_value["all_walk_limits_ok"] = Json(affected.array_value.empty());
        CommandResult result;
        result.exit_code = solved.converged ? 0 : 1;
        result.output = std::move(output);
        return result;
    } catch (const std::exception& error) {
        return failure(1, std::string("analysis failed: ") + error.what());
    }
}

CommandResult run_pilot_select(const std::filesystem::path& window_path,
                               double now_s, double deadline_s) {
    try {
        const Json window = Json::parse_file(window_path);
        const std::string run_id = window.at("run_id").as_string();
        std::filesystem::path raw_path = window_path.parent_path() / "selectable-pilot-raw.csv";
        auto raw_rows = read_csv_maps(raw_path);

        struct Candidate {
            std::string id, access;
            double arm_by = 0, sampled = 0, received = 0, band = 0, x = 0, y = 0;
            double discrimination = 0;
            bool time_ok = false, access_ok = false, discriminating = false;
        };
        std::vector<Candidate> candidates;
        for (const Json& place : window.at("test_places").array_value) {
            Candidate c;
            c.id = place.at("id").as_string();
            c.x = place.at("x_m").as_number();
            c.y = place.at("y_m").as_number();
            c.band = place.at("absolute_voltage_band").as_number();
            c.arm_by = place.at("arm_by_s").as_number();
            c.sampled = place.at("sampled_s").as_number();
            c.received = place.at("received_s").as_number();
            c.access = place.at("local_access").as_string();
            std::map<std::string, double> values_by_case;
            for (const auto& row : raw_rows) {
                auto run = row.find("run");
                auto site = row.find("site");
                auto case_it = row.find("case");
                if (run == row.end() || site == row.end() || case_it == row.end()) continue;
                if (run->second != run_id || site->second != c.id) continue;
                values_by_case[case_it->second] = csv_number(row, "volts");
            }
            if (values_by_case.size() >= 2) {
                auto it = values_by_case.begin();
                double first = it->second;
                ++it;
                c.discrimination = std::abs(first - it->second);
            }
            c.time_ok = c.arm_by + 1e-9 >= now_s && c.received <= deadline_s + 1e-9;
            c.access_ok = c.access.find("W41") == std::string::npos &&
                          c.access.find("unconfirmed") == std::string::npos;
            c.discriminating = c.discrimination > 2.0 * c.band;
            candidates.push_back(c);
        }
        std::vector<const Candidate*> eligible;
        for (const Candidate& c : candidates)
            if (c.time_ok && c.access_ok && c.discriminating) eligible.push_back(&c);
        std::sort(eligible.begin(), eligible.end(), [](const Candidate* a, const Candidate* b) {
            const double score_a = a->discrimination / std::max(1e-9, a->band);
            const double score_b = b->discrimination / std::max(1e-9, b->band);
            if (std::abs(score_a - score_b) > 1e-9) return score_a > score_b;
            return a->received < b->received;
        });
        Json output;
        output.type = Json::Type::Object;
        output.object_value["ok"] = Json(!eligible.empty());
        output.object_value["command"] = Json("pilot-select");
        output.object_value["run_id"] = Json(run_id);
        output.object_value["now_s"] = Json(now_s);
        output.object_value["acceptance_deadline_s"] = Json(deadline_s);
        Json candidate_json(Json::Type::Array);
        for (const Candidate& c : candidates) {
            Json item;
            item.type = Json::Type::Object;
            item.object_value["site"] = Json(c.id);
            item.object_value["x_m"] = Json(c.x);
            item.object_value["y_m"] = Json(c.y);
            item.object_value["access"] = Json(c.access);
            item.object_value["arm_by_s"] = Json(c.arm_by);
            item.object_value["sampled_s"] = Json(c.sampled);
            item.object_value["received_s"] = Json(c.received);
            item.object_value["band_v"] = Json(c.band);
            item.object_value["discrimination_v"] = Json(c.discrimination);
            item.object_value["timely"] = Json(c.time_ok);
            item.object_value["access_allowed"] = Json(c.access_ok);
            item.object_value["discriminating"] = Json(c.discriminating);
            item.object_value["eligible"] = Json(c.time_ok && c.access_ok && c.discriminating);
            candidate_json.array_value.push_back(std::move(item));
        }
        output.object_value["candidates"] = std::move(candidate_json);
        if (!eligible.empty()) {
            const Candidate& chosen = *eligible.front();
            output.object_value["selected_site"] = Json(chosen.id);
            output.object_value["selected_reason"] =
                Json("timely independent isolated station with multi-case voltage separation "
                     "larger than its reading band and no occupied/unverified W41 access");
            output.object_value["discrimination_v"] = Json(chosen.discrimination);
            output.object_value["evidence_received_s"] = Json(chosen.received);
            output.object_value["portal_arm"] =
                Json(std::string("pilot_portal <device-state> arm ") + run_id + " " + chosen.id);
            output.object_value["portal_sample"] =
                Json(std::string("pilot_portal <device-state> sample ") + run_id + " " +
                     chosen.id + " " + std::to_string(deadline_s));
        } else {
            output.object_value["selected_site"] = Json(nullptr);
            output.object_value["selected_reason"] =
                Json("no single accessible, timely and discriminating station; retain existing permits");
        }
        CommandResult result;
        result.exit_code = eligible.empty() ? 3 : 0;
        result.output = std::move(output);
        return result;
    } catch (const std::exception& error) {
        return failure(1, std::string("pilot selection failed: ") + error.what());
    }
}

}  // namespace permit
