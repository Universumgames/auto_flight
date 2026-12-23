// Plans routes for several shapes (some with no-fly zones) with every available route algorithm, every lane
// alignment and every corner option, and writes them to route_planner_paths.json, so they can be compared
// visually with plot_route_paths.py:
//
//   ./build_native/flight_controller_test --gtest_filter='RoutePlannerVisualization*'
//   python3 test/route_planner/plot_route_paths.py route_planner_paths.json
//
// Algorithms, corner options and lane alignments are enumerated from the generated enums, so values added to
// packets.jtd.json show up automatically (algorithms only once RoutePlanner has an implementation for them).
//
// The output directory can be changed with the ROUTE_PLANNER_OUTPUT_DIR environment variable
// (defaults to the current working directory).

#include "route_planner.hpp"
#include "BoustrophedonCellDecomposition.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <type_traits>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "route_planner_test_helpers.hpp"

using namespace route_planner_test;

namespace {

struct VisualizedArea {
    std::string name;
    std::vector<Coordinate> shape;
    std::vector<NoFlyZone> noFlyZones;
};

std::vector<Coordinate> rectangleAt(float east, float north, float width, float height) {
    return {
        offsetMeters(east, north), offsetMeters(east + width, north),
        offsetMeters(east + width, north + height), offsetMeters(east, north + height),
    };
}

std::vector<VisualizedArea> visualizedAreas() {
    return {
        {"rectangle 200x200 m", rectangle(200, 200), {}},
        {"wide rectangle 400x120 m", rectangle(400, 120), {}},
        {"triangle 300x250 m", triangle(300, 250), {}},
        {"pentagon", {
            offsetMeters(40, 0), offsetMeters(260, 30), offsetMeters(300, 180),
            offsetMeters(150, 280), offsetMeters(0, 160)
        }, {}},
        {"concave U", {
            offsetMeters(0, 0), offsetMeters(300, 0), offsetMeters(300, 250), offsetMeters(200, 250),
            offsetMeters(200, 90), offsetMeters(100, 90), offsetMeters(100, 250), offsetMeters(0, 250)
        }, {}},
        {"square with no-fly zone", rectangle(300, 300), {NoFlyZone{.shape = rectangleAt(100, 100, 100, 100)}}},
        {"two no-fly zones", rectangle(400, 300), {
            NoFlyZone{.shape = rectangleAt(60, 60, 80, 120)},
            NoFlyZone{.shape = {offsetMeters(250, 120), offsetMeters(330, 200), offsetMeters(230, 260)}},
        }},
    };
}

/**
 * All values of a generated enum: every underlying value that survives the json round trip
 * (NLOHMANN_JSON_SERIALIZE_ENUM maps unknown values to the first entry).
 */
template <typename Enum>
std::vector<Enum> allEnumValues() {
    using Underlying = std::underlying_type_t<Enum>;
    std::vector<Enum> values;
    for (int raw = std::numeric_limits<Underlying>::min(); raw <= std::numeric_limits<Underlying>::max(); ++raw) {
        const auto value = static_cast<Enum>(raw);
        if (nlohmann::json(value).template get<Enum>() == value) values.push_back(value);
    }
    return values;
}

template <typename Enum>
std::string nameOf(Enum value) {
    return nlohmann::json(value).template get<std::string>();
}

template <typename Enum>
nlohmann::ordered_json namesOf(const std::vector<Enum>& values) {
    auto array = nlohmann::ordered_json::array();
    for (const auto value : values) array.push_back(nameOf(value));
    return array;
}

nlohmann::ordered_json toJson(const std::vector<Coordinate>& points) {
    auto array = nlohmann::ordered_json::array();
    for (const auto& p : points) {
        array.push_back({p.longitude, p.latitude});
    }
    return array;
}

std::filesystem::path outputDirectory() {
    if (const char* dir = std::getenv("ROUTE_PLANNER_OUTPUT_DIR"); dir && *dir) {
        return dir;
    }
    return std::filesystem::current_path();
}

} // namespace

TEST(RoutePlannerVisualization, writePathsForAllAlgorithmsAndOptions) {
    constexpr int overlap = 10;

    std::vector<RouteAlgorithm> algorithms;
    for (const auto algorithm : allEnumValues<RouteAlgorithm>()) {
        if (RoutePlanner.supportsAlgorithm(algorithm)) algorithms.push_back(algorithm);
    }
    const auto cornerOptions = allEnumValues<RouteCornerOption>();
    const auto laneAlignments = allEnumValues<LaneAlignment>();
    ASSERT_FALSE(algorithms.empty());

    nlohmann::ordered_json output;
    output["overlapPercentage"] = overlap;
    output["footprintMeters"] = kFootprintMeters;
    output["algorithms"] = namesOf(algorithms);
    output["cornerOptions"] = namesOf(cornerOptions);
    output["laneAlignments"] = namesOf(laneAlignments);
    output["shapes"] = nlohmann::ordered_json::array();

    for (const auto& area : visualizedAreas()) {
        nlohmann::ordered_json shapeJson;
        shapeJson["name"] = area.name;
        shapeJson["shape"] = toJson(area.shape);
        shapeJson["noFlyZones"] = nlohmann::ordered_json::array();
        for (const auto& zone : area.noFlyZones) {
            shapeJson["noFlyZones"].push_back(toJson(zone.shape));
        }

        // cells of the boustrophedon cell decomposition, drawn below its routes
        shapeJson["cells"] = nlohmann::ordered_json::array();
        BoustrophedonCellDecomposition bcd;
        for (const auto& cell : bcd.decompose(area.shape, area.noFlyZones, RouteSettings{})) {
            shapeJson["cells"].push_back(toJson(cell.toShape()));
        }

        shapeJson["routes"] = nlohmann::ordered_json::array();
        for (const auto algorithm : algorithms) {
            for (const auto alignment : laneAlignments) {
                for (const auto corner : cornerOptions) {
                    SCOPED_TRACE(area.name + " / " + nameOf(algorithm) + " / " + nameOf(alignment) + " / " +
                                 nameOf(corner));
                    auto settings = settingsWith(corner, overlap, algorithm);
                    settings.laneAlignment = alignment;

                    const auto route = RoutePlanner.planRoute(area.shape, area.noFlyZones, settings, CameraInfo{});
                    EXPECT_TRUE(route.isInitialized());

                    std::vector<Coordinate> coordinates;
                    auto types = nlohmann::ordered_json::array();
                    for (const auto& waypoint : route.getRoute()) {
                        coordinates.push_back(waypoint.coordinate);
                        types.push_back(waypoint.type);
                    }
                    shapeJson["routes"].push_back({
                        {"algorithm", nameOf(algorithm)},
                        {"laneAlignment", nameOf(alignment)},
                        {"cornerOption", nameOf(corner)},
                        {"path", toJson(coordinates)},
                        {"waypointTypes", types},
                        {"lengthMeters", route.getMetadata().length},
                    });
                }
            }
        }
        output["shapes"].push_back(shapeJson);
    }

    const auto file = outputDirectory() / "route_planner_paths.json";
    std::ofstream os(file);
    ASSERT_TRUE(os.is_open()) << "could not open " << file;
    os << output.dump(2);
    os.close();

    std::cout << "[ RoutePlannerVisualization ] wrote " << file << std::endl;
}
