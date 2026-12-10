#include "permit/engine.hpp"
#include "permit/model.hpp"

#include <cassert>
#include <iostream>
#include <string>

int main() {
    using namespace permit;
    const std::string data = "/workspace/data";
    Json station_json = Json::parse_file(data + "/station.json");
    StationModel model = StationModel::from_station_json(station_json);
    assert(model.nx == 384 && model.ny == 256);
    assert(model.walks.size() == 64);

    SolveOptions options;
    options.cg_relative_tolerance = 1e-9;
    SolveResult result = model.solve({"1", "4"}, options);
    assert(result.converged);
    assert(result.balance_error_fraction < 0.01);
    double cabinet = model.sample(result, 57, 41.1);
    assert(std::abs(cabinet - 25.8) < 0.6);
    double west_rim = model.sample(result, 27, 46);
    assert(std::abs(west_rim - 8.15) < 0.2);

    auto risks = model.evaluate_all(result);
    const WalkRisk* w29 = nullptr;
    const WalkRisk* w41 = nullptr;
    for (const auto& risk : risks) {
        if (risk.id == "W29") w29 = &risk;
        if (risk.id == "W41") w41 = &risk;
    }
    assert(w29 && w41);
    assert(w29->touch_voltage_v > 23.0 && w29->touch_voltage_v < 25.0);
    assert(!w41->touch_ok);
    (void)west_rim;
    (void)w41;

    CommandResult calibration = run_calibration(data);
    assert(calibration.exit_code == 0);
    std::cout << "permit unit tests passed; C16 cabinet=" << cabinet
              << " W29 touch=" << w29->touch_voltage_v << '\n';
    return 0;
}
