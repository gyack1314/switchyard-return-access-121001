#pragma once

#include "permit/json.hpp"

#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace permit {

struct Rect {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool contains(double x, double y) const {
        return x >= x0 - 1e-12 && x <= x1 + 1e-12 &&
               y >= y0 - 1e-12 && y <= y1 + 1e-12;
    }
};

struct Region {
    double x0 = 0, x1 = 0;
    double sheet_siemens = 1;
};

struct EdgeBoundary {
    enum class Kind { Fixed, Insulated };
    Kind kind = Kind::Insulated;
    double value = 0.0;
    std::function<double(double)> profile;
    static EdgeBoundary fixed(double v) { return {Kind::Fixed, v, {}}; }
    static EdgeBoundary fixed_profile(std::function<double(double)> f) {
        EdgeBoundary edge;
        edge.kind = Kind::Fixed;
        edge.profile = std::move(f);
        return edge;
    }
    static EdgeBoundary insulated() { return {Kind::Insulated, 0.0, {}}; }
    double at(double coordinate) const { return profile ? profile(coordinate) : value; }
};

struct Pad {
    std::string id;
    Rect rect;
    double potential_v = 0.0;
};

struct Injection {
    double x = 0, y = 0, radius_m = 1, current_a = 0;
};

struct Walk {
    std::string id;
    std::array<double, 2> entry{};
    std::array<double, 2> exit{};
    double equipment_potential_v = 0;
    double max_step_v = 4;
    double max_touch_v = 24;
    double step_length_m = 1;
    double touch_band_v = 0;
    double step_band_v = 0;
};

struct SharedPoint {
    std::string id;
    int capacity = 1;
    std::vector<std::string> walks;
};

struct SolveOptions {
    std::vector<double> region_scale;
    std::vector<double> injection_current;
    double cg_relative_tolerance = 1e-11;
    int cg_max_iterations = 2500;
    int source_subdivisions = 8;
    bool use_ilu = true;
    double scan_step_m = 0.005;
    std::vector<double> cell_source_a;  // Optional explicit source current per global cell.
};

struct SolveResult {
    int nx = 0, ny = 0;
    double lx = 0, ly = 0, dx = 0, dy = 0;
    std::vector<double> potential;  // cell centers, size nx*ny; fixed cells hold BC value
    std::vector<char> fixed_cell;
    std::vector<double> fixed_value;
    int iterations = 0;
    double residual_norm = 0;
    double solve_seconds = 0;
    double source_current_a = 0;
    double active_source_a = 0;
    double boundary_outflow_a = 0;
    double pad_outflow_a = 0;
    double source_to_fixed_a = 0;
    double balance_error_fraction = 0;
    double seam_current_difference_a = 0;
    double west_boundary_current_a = 0;
    double east_boundary_current_a = 0;
    double south_boundary_current_a = 0;
    double north_boundary_current_a = 0;
    bool converged = false;
};

struct WalkRisk {
    std::string id;
    double length_m = 0;
    double max_step_v = 0;
    double max_step_location_m = 0;
    double step_band_v = 0;
    double conservative_step_v = 0;
    double step_limit_v = 0;
    double step_ratio = 0;
    bool step_ok = true;

    double ground_at_exit_v = 0;
    double equipment_potential_v = 0;
    double touch_voltage_v = 0;
    double touch_band_v = 0;
    double conservative_touch_v = 0;
    double touch_limit_v = 0;
    double touch_ratio = 0;
    bool touch_ok = true;

    bool safe = true;
    double risk_ratio = 0;
    std::vector<std::string> violations;
    std::vector<std::string> affected_reasons;
};

class StationModel {
public:
    double lx = 84, ly = 70;
    int nx = 384, ny = 256;
    std::vector<Region> regions;
    EdgeBoundary west = EdgeBoundary::fixed(0);
    EdgeBoundary east = EdgeBoundary::insulated();
    EdgeBoundary north = EdgeBoundary::insulated();
    EdgeBoundary south = EdgeBoundary::fixed(0);
    std::vector<Pad> pads;
    std::vector<Injection> injections;
    std::vector<Walk> walks;
    std::map<std::string, SharedPoint> shared_points;
    std::map<std::string, std::vector<std::string>> exclusive_positions;
    Json site_settings;

    static StationModel from_station_json(const Json& root);
    static StationModel from_calibration_json(const Json& calibration, int nx, int ny);

    void prepare_source_weights();
    SolveResult solve(const std::vector<std::string>& open_pad_ids,
                      const SolveOptions& options = {}) const;
    double sample(const SolveResult& result, double x, double y) const;
    WalkRisk evaluate_walk(const SolveResult& result, const Walk& walk) const;
    std::vector<WalkRisk> evaluate_all(const SolveResult& result) const;

    const Walk* find_walk(const std::string& id) const;
    std::vector<std::string> route_walks(const std::vector<std::string>& route) const;

    double sigma_at(double x) const { return region_sigma_at(x, {}); }

private:
    std::vector<std::vector<double>> source_weights_;  // injection -> cell overlap weights
    double region_sigma_at(double x, const std::vector<double>& scale) const;
};

Json risk_to_json(const WalkRisk& risk);
Json solve_summary_json(const SolveResult& result);

// Analytical two-layer reference used by the calibration command.
double layered_reference_potential(double x, double interface_m, double left_v,
                                  double right_v, double left_sigma, double right_sigma);
}  // namespace permit
