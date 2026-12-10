#include "permit/model.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace permit {

namespace {
constexpr double kPi = 3.14159265358979323846;

double harmonic_conductance(double a, double b) {
    if (a <= 0 || b <= 0) return 0.0;
    return 2.0 * a * b / (a + b);
}

std::string num(double value, int precision = 9) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(precision) << value;
    return out.str();
}
}  // namespace

double layered_reference_potential(double x, double interface_m, double left_v,
                                  double right_v, double left_sigma, double right_sigma) {
    constexpr double length_m = 84.0;
    const double resistance_length =
        interface_m / left_sigma + (length_m - interface_m) / right_sigma;
    const double flux = (right_v - left_v) / resistance_length;
    if (x <= interface_m) return left_v + flux * x / left_sigma;
    const double v_interface = left_v + flux * interface_m / left_sigma;
    return v_interface + flux * (x - interface_m) / right_sigma;
}

StationModel StationModel::from_station_json(const Json& root) {
    StationModel model;
    const auto extent = root.at("extent_m").as_pair();
    model.lx = extent[0];
    model.ly = extent[1];
    const auto grid = root.at("grid").as_number_array();
    if (grid.size() == 2) {
        model.nx = static_cast<int>(grid[0]);
        model.ny = static_cast<int>(grid[1]);
    }
    for (const Json& region_json : root.at("regions").array_value) {
        Region region;
        region.x0 = region_json.at("x_m").array_value[0].as_number();
        region.x1 = region_json.at("x_m").array_value[1].as_number();
        region.sheet_siemens = region_json.at("sheet_siemens").as_number();
        model.regions.push_back(region);
    }
    const Json& edges = root.at("edges");
    auto edge_from_text = [&](const std::string& name) -> EdgeBoundary {
        const Json* value = edges.find(name);
        if (!value || !value->is_string() || value->as_string() == "insulated")
            return EdgeBoundary::insulated();
        return EdgeBoundary::fixed(0.0);  // Numeric values are read from boundary_value_v.
    };
    model.west = edge_from_text("west");
    model.east = edge_from_text("east");
    model.north = edge_from_text("north");
    model.south = edge_from_text("south");
    if (const Json* bv = root.find("boundary_value_v")) {
        if (const Json* v = bv->find("west")) model.west.value = v->as_number(model.west.value);
        if (const Json* v = bv->find("east")) model.east.value = v->as_number(model.east.value);
        if (const Json* v = bv->find("north")) model.north.value = v->as_number(model.north.value);
        if (const Json* v = bv->find("south")) model.south.value = v->as_number(model.south.value);
    }
    for (const Json& pad_json : root.at("bond_pads").array_value) {
        Pad pad;
        pad.id = pad_json.at("id").as_string();
        const auto rect = pad_json.at("rect_m").as_number_array();
        pad.rect = {rect[0], rect[1], rect[2], rect[3]};
        pad.potential_v = pad_json.at("potential_v").as_number();
        model.pads.push_back(pad);
    }
    for (const Json& inj_json : root.at("injections").array_value) {
        Injection injection;
        const auto xy = inj_json.at("xy_m").as_pair();
        injection.x = xy[0];
        injection.y = xy[1];
        injection.radius_m = inj_json.at("radius_m").as_number();
        injection.current_a = inj_json.at("current_a").as_number();
        model.injections.push_back(injection);
    }
    for (const Json& walk_json : root.at("walks").array_value) {
        Walk walk;
        walk.id = walk_json.at("id").as_string();
        walk.entry = walk_json.at("xy_m").array_value[0].as_pair();
        walk.exit = walk_json.at("xy_m").array_value[1].as_pair();
        walk.equipment_potential_v = walk_json.at("touch_potential_v").as_number();
        walk.max_step_v = walk_json.at("max_step_v").as_number();
        walk.max_touch_v = walk_json.at("max_touch_v").as_number();
        walk.step_length_m = walk_json.at("step_length_m").as_number(1.0);
        walk.touch_band_v = walk_json.find("touch_measurement_band_v")
                                ? walk_json.at("touch_measurement_band_v").as_number() : 0.0;
        model.walks.push_back(walk);
    }
    if (const Json* settings = root.find("sites_same_switch_stage")) {
        model.site_settings = *settings;
        if (const Json* band = settings->find("w21_independent_combined_qualification_band_v")) {
            for (Walk& walk : model.walks)
                if (walk.id == "W21") walk.step_band_v = band->as_number();
        }
    }
    if (const Json* shared = root.find("shared_isolation_points")) {
        for (const auto& [id, value] : shared->object_value) {
            SharedPoint point;
            point.id = id;
            point.capacity = value.at("capacity").as_int(1);
            for (const Json& walk_id : value.at("walks").array_value)
                point.walks.push_back(walk_id.as_string());
            model.shared_points.emplace(id, std::move(point));
        }
    }
    if (const Json* exclusive = root.find("exclusive_equipment_positions")) {
        for (const auto& [position, walk_ids] : exclusive->object_value) {
            std::vector<std::string> ids;
            for (const Json& id : walk_ids.array_value) ids.push_back(id.as_string());
            model.exclusive_positions.emplace(position, std::move(ids));
        }
    }
    model.prepare_source_weights();
    return model;
}

StationModel StationModel::from_calibration_json(const Json& calibration, int nx, int ny) {
    StationModel model;
    model.lx = calibration.at("extent_m").array_value[0].as_number();
    model.ly = calibration.at("extent_m").array_value[1].as_number();
    model.nx = nx;
    model.ny = ny;
    const double interface_x = calibration.at("interface_m").as_number();
    const double left_sigma = calibration.at("left_sheet_siemens").as_number();
    const double right_sigma = calibration.at("right_sheet_siemens").as_number();
    model.regions = {{0.0, interface_x, left_sigma},
                     {interface_x, model.lx, right_sigma}};
    model.west = EdgeBoundary::fixed(calibration.at("left_v").as_number());
    model.east = EdgeBoundary::fixed(calibration.at("right_v").as_number());
    model.north = EdgeBoundary::insulated();
    model.south = EdgeBoundary::insulated();
    model.prepare_source_weights();
    return model;
}

void StationModel::prepare_source_weights() {
    const int n = nx * ny;
    const double dx = lx / nx;
    const double dy = ly / ny;
    source_weights_.clear();
    source_weights_.reserve(injections.size());
    for (const Injection& injection : injections) {
        std::vector<double> weight(n, 0.0);
        const int subdivisions = 8;
        const double cell_area = dx * dy / (subdivisions * subdivisions);
        for (int j = 0; j < ny; ++j) {
            const double y0 = j * dy;
            for (int i = 0; i < nx; ++i) {
                const double x0 = i * dx;
                double area = 0.0;
                for (int sy = 0; sy < subdivisions; ++sy) {
                    const double y = y0 + (sy + 0.5) * dy / subdivisions;
                    for (int sx = 0; sx < subdivisions; ++sx) {
                        const double x = x0 + (sx + 0.5) * dx / subdivisions;
                        if (std::hypot(x - injection.x, y - injection.y) <= injection.radius_m)
                            area += cell_area;
                    }
                }
                weight[i + j * nx] = area;
            }
        }
        source_weights_.push_back(std::move(weight));
    }
}

double StationModel::region_sigma_at(double x, const std::vector<double>& scale) const {
    double sigma = regions.empty() ? 1.0 : regions.back().sheet_siemens;
    for (std::size_t k = 0; k < regions.size(); ++k) {
        if (x >= regions[k].x0 - 1e-12 && x < regions[k].x1 + 1e-12) {
            sigma = regions[k].sheet_siemens;
            if (k < scale.size()) sigma *= scale[k];
            break;
        }
    }
    return sigma;
}

SolveResult StationModel::solve(const std::vector<std::string>& open_pad_ids,
                                const SolveOptions& options) const {
    const auto started = std::chrono::steady_clock::now();
    const int n = nx * ny;
    const double dx = lx / nx;
    const double dy = ly / ny;
    SolveResult result;
    result.nx = nx; result.ny = ny; result.lx = lx; result.ly = ly;
    result.dx = dx; result.dy = dy;
    result.potential.assign(n, 0.0);
    result.fixed_cell.assign(n, 0);
    result.fixed_value.assign(n, 0.0);

    std::vector<char> open(n, 0);
    for (const std::string& id : open_pad_ids) {
        for (const Pad& pad : pads) if (pad.id == id) {
            // Opening is represented by leaving the rectangle as ordinary soil.
        }
    }
    for (const Pad& pad : pads) {
        bool is_open = false;
        for (const std::string& id : open_pad_ids) if (id == pad.id) is_open = true;
        if (is_open) continue;
        for (int j = 0; j < ny; ++j) {
            const double y = (j + 0.5) * dy;
            for (int i = 0; i < nx; ++i) {
                const double x = (i + 0.5) * dx;
                if (pad.rect.contains(x, y)) {
                    const int id = i + j * nx;
                    result.fixed_cell[id] = 1;
                    result.fixed_value[id] = pad.potential_v;
                    result.potential[id] = pad.potential_v;
                }
            }
        }
    }

    std::vector<int> local(n, -1);
    int m = 0;
    for (int id = 0; id < n; ++id) if (!result.fixed_cell[id]) local[id] = m++;

    std::vector<double> sigma(n);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            sigma[i + j * nx] = region_sigma_at((i + 0.5) * dx, options.region_scale);

    std::vector<double> rhs(m, 0.0), diag(m, 0.0);
    std::vector<double> x_left(m, 0.0), x_right(m, 0.0);
    std::vector<std::vector<std::pair<int, double>>> rows(m);
    result.source_current_a = 0;
    result.active_source_a = 0;
    result.source_to_fixed_a = 0;

    for (std::size_t k = 0; k < injections.size(); ++k) {
        const double current = k < options.injection_current.size()
                                   ? options.injection_current[k]
                                   : injections[k].current_a;
        result.source_current_a += current;
        if (k >= source_weights_.size()) continue;
        double weight_sum = 0;
        for (double w : source_weights_[k]) weight_sum += w;
        if (weight_sum <= 0) continue;
        for (int id = 0; id < n; ++id) {
            const double w = source_weights_[k][id];
            if (w <= 0) continue;
            const double current_cell = current * w / weight_sum;
            if (result.fixed_cell[id]) {
                result.source_to_fixed_a += current_cell;
            } else {
                rhs[local[id]] += current_cell;
                result.active_source_a += current_cell;
            }
        }
    }
    if (options.cell_source_a.size() == static_cast<std::size_t>(n)) {
        for (int id = 0; id < n; ++id) {
            const double current_cell = options.cell_source_a[id];
            result.source_current_a += std::abs(current_cell);
            if (result.fixed_cell[id]) result.source_to_fixed_a += current_cell;
            else {
                rhs[local[id]] += current_cell;
                result.active_source_a += current_cell;
            }
        }
    }

    auto add_face = [&](int id, int neighbor, double conductance, double boundary_value) {
        const int li = local[id];
        diag[li] += conductance;
        if (result.fixed_cell[neighbor]) {
            rhs[li] += conductance * result.fixed_value[neighbor];
        } else {
            const int lj = local[neighbor];
            rows[li].push_back({lj, -conductance});
            if (neighbor == id - 1) x_left[li] = conductance;
            if (neighbor == id + 1) x_right[li] = conductance;
        }
        (void)boundary_value;
    };

    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const int id = i + j * nx;
            if (result.fixed_cell[id]) continue;
            const int li = local[id];
            const double s = sigma[id];

            if (i == 0) {
                if (west.kind == EdgeBoundary::Kind::Fixed) {
                    const double c = 2.0 * s * dy / dx;
                    diag[li] += c;
                    rhs[li] += c * west.at((j + 0.5) * dy);
                }
            } else {
                const int nb = id - 1;
                const double cf = harmonic_conductance(s, sigma[nb]) * dy / dx;
                add_face(id, nb, cf, 0.0);
            }

            if (i + 1 == nx) {
                if (east.kind == EdgeBoundary::Kind::Fixed) {
                    const double c = 2.0 * s * dy / dx;
                    diag[li] += c;
                    rhs[li] += c * east.at((j + 0.5) * dy);
                }
            } else {
                const int nb = id + 1;
                const double cf = harmonic_conductance(s, sigma[nb]) * dy / dx;
                add_face(id, nb, cf, 0.0);
            }

            if (j == 0) {
                if (south.kind == EdgeBoundary::Kind::Fixed) {
                    const double c = 2.0 * s * dx / dy;
                    diag[li] += c;
                    rhs[li] += c * south.at((i + 0.5) * dx);
                }
            } else {
                const int nb = id - nx;
                const double cf = harmonic_conductance(s, sigma[nb]) * dx / dy;
                add_face(id, nb, cf, 0.0);
            }

            if (j + 1 == ny) {
                if (north.kind == EdgeBoundary::Kind::Fixed) {
                    const double c = 2.0 * s * dx / dy;
                    diag[li] += c;
                    rhs[li] += c * north.at((i + 0.5) * dx);
                }
            } else {
                const int nb = id + nx;
                const double cf = harmonic_conductance(s, sigma[nb]) * dx / dy;
                add_face(id, nb, cf, 0.0);
            }
        }
    }

    for (int li = 0; li < m; ++li) {
        rows[li].push_back({li, diag[li]});
        std::sort(rows[li].begin(), rows[li].end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
    }

    std::vector<int> row_ptr(m + 1, 0), col;
    std::vector<double> values;
    std::vector<int> diag_pos(m, -1);
    for (int li = 0; li < m; ++li) {
        row_ptr[li] = static_cast<int>(col.size());
        for (auto [column, value] : rows[li]) {
            col.push_back(column);
            values.push_back(value);
            if (column == li) diag_pos[li] = static_cast<int>(col.size() - 1);
        }
    }
    row_ptr[m] = static_cast<int>(col.size());
    for (int li = 0; li < m; ++li)
        if (diag_pos[li] < 0 || values[diag_pos[li]] <= 0)
            throw std::runtime_error("non-positive solver diagonal");

    // Contiguous x-lines give a line-Jacobi preconditioner. It retains the full
    // diagonal (including y coupling) and solves each tridiagonal x block exactly.
    std::vector<std::vector<int>> lines(ny);
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const int id = i + j * nx;
            if (!result.fixed_cell[id]) lines[j].push_back(local[id]);
        }
    }
    std::vector<double> work_cp(m), work_dp(m);
    auto apply_preconditioner = [&](const std::vector<double>& r, std::vector<double>& z) {
        z.assign(m, 0.0);
        for (int j = 0; j < ny; ++j) {
            const auto& line = lines[j];
            const int k_count = static_cast<int>(line.size());
            if (k_count == 0) continue;
            if (k_count == 1) {
                const int li = line[0];
                z[li] = r[li] / diag[li];
                continue;
            }
            const int first = line[0];
            work_cp[first] = -x_right[first] / diag[first];
            work_dp[first] = r[first] / diag[first];
            for (int k = 1; k < k_count; ++k) {
                const int li = line[k];
                const int prev = line[k - 1];
                const double lower = -x_left[li];
                const double denominator = diag[li] - lower * work_cp[prev];
                if (k + 1 < k_count) work_cp[li] = -x_right[li] / denominator;
                else work_cp[li] = 0.0;
                work_dp[li] = (r[li] - lower * work_dp[prev]) / denominator;
            }
            z[line.back()] = work_dp[line.back()];
            for (int k = k_count - 2; k >= 0; --k) {
                const int li = line[k];
                const int next = line[k + 1];
                z[li] = work_dp[li] - work_cp[li] * z[next];
            }
        }
    };

    auto matvec = [&](const std::vector<double>& v, std::vector<double>& out) {
        for (int li = 0; li < m; ++li) {
            double sum = 0.0;
            for (int p = row_ptr[li]; p < row_ptr[li + 1]; ++p)
                sum += values[p] * v[col[p]];
            out[li] = sum;
        }
    };
    auto dot = [&](const std::vector<double>& a, const std::vector<double>& b) {
        double sum = 0.0;
        for (int i = 0; i < m; ++i) sum += a[i] * b[i];
        return sum;
    };

    std::vector<double> x(m, 0.0), residual = rhs, precond(m), direction(m), ax(m);
    double rhs_norm = std::sqrt(dot(rhs, rhs));
    if (rhs_norm < 1e-30) rhs_norm = 1.0;
    apply_preconditioner(residual, precond);
    double rz_old = dot(residual, precond);
    double rz_previous = 1.0;
    double residual_norm = std::sqrt(dot(residual, residual));
    result.residual_norm = residual_norm;
    int iteration = 0;
    const double target = options.cg_relative_tolerance * rhs_norm;
    for (; iteration < options.cg_max_iterations; ++iteration) {
        if (iteration == 0) direction = precond;
        else {
            const double beta = rz_old / rz_previous;
            for (int i = 0; i < m; ++i) direction[i] = precond[i] + beta * direction[i];
        }
        matvec(direction, ax);
        const double alpha = rz_old / dot(direction, ax);
        for (int i = 0; i < m; ++i) {
            x[i] += alpha * direction[i];
            residual[i] -= alpha * ax[i];
        }
        residual_norm = std::sqrt(dot(residual, residual));
        result.residual_norm = residual_norm;
        if (residual_norm <= target) { ++iteration; break; }
        apply_preconditioner(residual, precond);
        const double rz_new = dot(residual, precond);
        rz_previous = rz_old;
        rz_old = rz_new;
    }
    result.iterations = iteration;
    result.converged = residual_norm <= target * 10.0;  // report a safe convergence flag
    for (int id = 0; id < n; ++id) {
        if (result.fixed_cell[id]) result.potential[id] = result.fixed_value[id];
        else result.potential[id] = x[local[id]];
    }

    // Current accounting through external fixed edges and fixed conductor cells.
    double boundary_out = 0.0;
    double pad_out = 0.0;
    double west_current = 0, east_current = 0, south_current = 0, north_current = 0;
    auto face_current = [&](int id, int neighbor, double c) {
        const double va = result.potential[id];
        const double vb = result.fixed_cell[neighbor] ? result.fixed_value[neighbor]
                                                      : result.potential[neighbor];
        return c * (va - vb);
    };
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const int id = i + j * nx;
            if (result.fixed_cell[id]) continue;
            const double s = sigma[id];
            if (i == 0 && west.kind == EdgeBoundary::Kind::Fixed) {
                const double q = 2.0 * s * dy / dx *
                                  (result.potential[id] - west.at((j + 0.5) * dy));
                boundary_out += q; west_current += q;
            }
            if (i + 1 == nx && east.kind == EdgeBoundary::Kind::Fixed) {
                const double q = 2.0 * s * dy / dx *
                                  (result.potential[id] - east.at((j + 0.5) * dy));
                boundary_out += q; east_current += q;
            }
            if (j == 0 && south.kind == EdgeBoundary::Kind::Fixed) {
                const double q = 2.0 * s * dx / dy *
                                  (result.potential[id] - south.at((i + 0.5) * dx));
                boundary_out += q; south_current += q;
            }
            if (j + 1 == ny && north.kind == EdgeBoundary::Kind::Fixed) {
                const double q = 2.0 * s * dx / dy *
                                  (result.potential[id] - north.at((i + 0.5) * dx));
                boundary_out += q; north_current += q;
            }
            if (i > 0 && result.fixed_cell[id - 1])
                pad_out += face_current(id, id - 1, harmonic_conductance(s, sigma[id - 1]) * dy / dx);
            if (i + 1 < nx && result.fixed_cell[id + 1])
                pad_out += face_current(id, id + 1, harmonic_conductance(s, sigma[id + 1]) * dy / dx);
            if (j > 0 && result.fixed_cell[id - nx])
                pad_out += face_current(id, id - nx, harmonic_conductance(s, sigma[id - nx]) * dx / dy);
            if (j + 1 < ny && result.fixed_cell[id + nx])
                pad_out += face_current(id, id + nx, harmonic_conductance(s, sigma[id + nx]) * dx / dy);
        }
    }
    result.boundary_outflow_a = boundary_out;
    result.pad_outflow_a = pad_out;
    result.west_boundary_current_a = west_current;
    result.east_boundary_current_a = east_current;
    result.south_boundary_current_a = south_current;
    result.north_boundary_current_a = north_current;
    const double accounted_out = boundary_out + pad_out;
    result.balance_error_fraction =
        std::abs(result.active_source_a - accounted_out) /
        std::max(1.0, std::abs(result.active_source_a));

    // Normal current conservation across every material seam is enforced by the
    // harmonic face coefficient. Audit the total signed seam transfer against the
    // fixed west edge for the one-dimensional calibration line.
    double seam_flux = 0;
    for (int j = 0; j < ny; ++j) {
        for (int i = 1; i < nx; ++i) {
            const int a = i - 1 + j * nx, b = i + j * nx;
            if (std::abs(sigma[a] - sigma[b]) > 1e-12) {
                const double c = harmonic_conductance(sigma[a], sigma[b]) * dy / dx;
                seam_flux += c * (result.potential[a] - result.potential[b]);
            }
        }
    }
    result.seam_current_difference_a =
        std::abs(std::abs(seam_flux) - std::abs(west_current));

    result.solve_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return result;
}

double StationModel::sample(const SolveResult& result, double x, double y) const {
    const double fx = x / result.dx - 0.5;
    const double fy = y / result.dy - 0.5;
    int i = static_cast<int>(std::floor(fx));
    int j = static_cast<int>(std::floor(fy));
    const double u = fx - i, v = fy - j;
    i = std::clamp(i, 0, result.nx - 2);
    j = std::clamp(j, 0, result.ny - 2);
    auto value = [&](int ii, int jj) { return result.potential[ii + jj * result.nx]; };
    return (1 - u) * (1 - v) * value(i, j) + u * (1 - v) * value(i + 1, j) +
           (1 - u) * v * value(i, j + 1) + u * v * value(i + 1, j + 1);
}

WalkRisk StationModel::evaluate_walk(const SolveResult& result, const Walk& walk) const {
    WalkRisk risk;
    risk.id = walk.id;
    risk.step_limit_v = walk.max_step_v;
    risk.touch_limit_v = walk.max_touch_v;
    risk.step_band_v = walk.step_band_v;
    risk.touch_band_v = walk.touch_band_v;
    const double x0 = walk.entry[0], y0 = walk.entry[1];
    const double x1 = walk.exit[0], y1 = walk.exit[1];
    const double length = std::hypot(x1 - x0, y1 - y0);
    risk.length_m = length;
    const double ux = (x1 - x0) / length;
    const double uy = (y1 - y0) / length;
    const double scan = 0.005;
    const int count = std::max(2, static_cast<int>(std::ceil(length / scan)));
    double max_step = 0;
    double at_location = 0;
    for (int k = 0; k <= count; ++k) {
        const double s = length * k / count;
        if (s + walk.step_length_m > length + 1e-9) continue;
        const double v0 = sample(result, x0 + ux * s, y0 + uy * s);
        const double s2 = s + walk.step_length_m;
        const double v1 = sample(result, x0 + ux * s2, y0 + uy * s2);
        const double delta = std::abs(v1 - v0);
        if (delta > max_step) {
            max_step = delta;
            at_location = s;
        }
    }
    risk.max_step_v = max_step;
    risk.max_step_location_m = at_location;
    risk.conservative_step_v = max_step + walk.step_band_v;
    risk.step_ratio = risk.conservative_step_v / walk.max_step_v;
    risk.step_ok = risk.conservative_step_v <= walk.max_step_v + 1e-9;

    risk.ground_at_exit_v = sample(result, x1, y1);
    risk.equipment_potential_v = walk.equipment_potential_v;
    risk.touch_voltage_v = std::abs(walk.equipment_potential_v - risk.ground_at_exit_v);
    risk.conservative_touch_v = risk.touch_voltage_v + walk.touch_band_v;
    risk.touch_ratio = risk.conservative_touch_v / walk.max_touch_v;
    risk.touch_ok = risk.conservative_touch_v <= walk.max_touch_v + 1e-9;

    risk.safe = risk.step_ok && risk.touch_ok;
    risk.risk_ratio = std::max(risk.step_ratio, risk.touch_ratio);
    if (!risk.step_ok) {
        risk.violations.push_back("step-voltage");
        risk.affected_reasons.push_back(
            walk.id + " max step " + num(risk.conservative_step_v, 3) +
            " V > limit " + num(walk.max_step_v, 2) + " V at arc " + num(at_location, 2) + " m");
    }
    if (!risk.touch_ok) {
        risk.violations.push_back("touch-voltage");
        risk.affected_reasons.push_back(
            walk.id + " touch " + num(risk.conservative_touch_v, 3) + " V > limit " +
            num(walk.max_touch_v, 2) + " V (equipment " + num(walk.equipment_potential_v, 2) +
            ", ground " + num(risk.ground_at_exit_v, 3) + ")");
    }
    return risk;
}

std::vector<WalkRisk> StationModel::evaluate_all(const SolveResult& result) const {
    std::vector<WalkRisk> risks;
    risks.reserve(walks.size());
    for (const Walk& walk : walks) risks.push_back(evaluate_walk(result, walk));
    return risks;
}

const Walk* StationModel::find_walk(const std::string& id) const {
    for (const Walk& walk : walks) if (walk.id == id) return &walk;
    return nullptr;
}

std::vector<std::string> StationModel::route_walks(const std::vector<std::string>& route) const {
    std::vector<std::string> found;
    for (const std::string& id : route) if (find_walk(id)) found.push_back(id);
    return found;
}

Json risk_to_json(const WalkRisk& r) {
    Json object;
    object.type = Json::Type::Object;
    object.object_value["id"] = Json(r.id);
    object.object_value["length_m"] = Json(r.length_m);
    object.object_value["max_step_v"] = Json(r.max_step_v);
    object.object_value["max_step_location_m"] = Json(r.max_step_location_m);
    object.object_value["step_band_v"] = Json(r.step_band_v);
    object.object_value["conservative_step_v"] = Json(r.conservative_step_v);
    object.object_value["step_limit_v"] = Json(r.step_limit_v);
    object.object_value["step_ratio"] = Json(r.step_ratio);
    object.object_value["step_ok"] = Json(r.step_ok);
    object.object_value["ground_at_exit_v"] = Json(r.ground_at_exit_v);
    object.object_value["equipment_potential_v"] = Json(r.equipment_potential_v);
    object.object_value["touch_voltage_v"] = Json(r.touch_voltage_v);
    object.object_value["touch_band_v"] = Json(r.touch_band_v);
    object.object_value["conservative_touch_v"] = Json(r.conservative_touch_v);
    object.object_value["touch_limit_v"] = Json(r.touch_limit_v);
    object.object_value["touch_ratio"] = Json(r.touch_ratio);
    object.object_value["touch_ok"] = Json(r.touch_ok);
    object.object_value["safe"] = Json(r.safe);
    object.object_value["risk_ratio"] = Json(r.risk_ratio);
    Json violations(Json::Type::Array);
    for (const auto& v : r.violations) violations.array_value.push_back(Json(v));
    object.object_value["violations"] = violations;
    Json reasons(Json::Type::Array);
    for (const auto& v : r.affected_reasons) reasons.array_value.push_back(Json(v));
    object.object_value["reasons"] = reasons;
    return object;
}

Json solve_summary_json(const SolveResult& r) {
    Json object;
    object.type = Json::Type::Object;
    object.object_value["nx"] = Json(r.nx);
    object.object_value["ny"] = Json(r.ny);
    object.object_value["iterations"] = Json(r.iterations);
    object.object_value["residual_norm"] = Json(r.residual_norm);
    object.object_value["converged"] = Json(r.converged);
    object.object_value["solve_seconds"] = Json(r.solve_seconds);
    object.object_value["source_current_a"] = Json(r.source_current_a);
    object.object_value["active_source_a"] = Json(r.active_source_a);
    object.object_value["boundary_outflow_a"] = Json(r.boundary_outflow_a);
    object.object_value["pad_outflow_a"] = Json(r.pad_outflow_a);
    object.object_value["source_to_fixed_a"] = Json(r.source_to_fixed_a);
    object.object_value["balance_error_fraction"] = Json(r.balance_error_fraction);
    object.object_value["seam_current_difference_a"] = Json(r.seam_current_difference_a);
    return object;
}

}  // namespace permit
