// Generates sweep paths for several shapes with every lane alignment (horizontal / vertical)
// and every corner option and writes them to
// route_planner_paths.json, so they can be checked visually with plot_route_paths.py:
//
//   ./build_native/flight_controller_test --gtest_filter='RoutePlannerVisualization*'
//   python3 test/route_planner/plot_route_paths.py route_planner_paths.json
//
// The output directory can be changed with the ROUTE_PLANNER_OUTPUT_DIR environment variable
// (defaults to the current working directory).

#include "BoustrophedonRoutePlanner.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "route_planner_test_helpers.hpp"

using namespace route_planner_test;

namespace {

struct NamedShape {
    std::string name;
    std::vector<Coordinate> points;
};

std::vector<NamedShape> visualizationShapes() {
    return {
        {"rectangle 200x200 m", rectangle(200, 200)},
        {"wide rectangle 400x120 m", rectangle(400, 120)},
        {"triangle 300x250 m", triangle(300, 250)},
        {"pentagon", {
            offsetMeters(40, 0), offsetMeters(260, 30), offsetMeters(300, 180),
            offsetMeters(150, 280), offsetMeters(0, 160)
        }},
        {"concave U", {
            offsetMeters(0, 0), offsetMeters(300, 0), offsetMeters(300, 250), offsetMeters(200, 250),
            offsetMeters(200, 90), offsetMeters(100, 90), offsetMeters(100, 250), offsetMeters(0, 250)
        }},
    };
}

const std::vector<std::pair<std::string, RouteCornerOption>> kVisualizedCornerOptions = {
    {"none", RouteCornerOption::NONE},
    {"four_point_interpolation", RouteCornerOption::FOUR_POINT_INTERPOLATION},
    {"bezier_quadratic", RouteCornerOption::BEZIER_QUADRATIC},
};

const std::vector<std::pair<std::string, LaneAlignment>> kVisualizedLaneAlignments = {
    {"horizontal", LaneAlignment::HORIZONTAL},
    {"vertical", LaneAlignment::VERTICAL},
};

RouteSettings settingsFor(RouteCornerOption corner, LaneAlignment alignment, int overlap) {
    auto settings = settingsWith(corner, overlap);
    settings.laneAlignment = alignment;
    return settings;
}

nlohmann::ordered_json toJson(const std::vector<Coordinate>& points) {
    auto array = nlohmann::ordered_json::array();
    for (const auto& p : points) {
        array.push_back({p.longitude, p.latitude});
    }
    return array;
}

std::vector<Coordinate> coordinatesOf(const std::vector<Waypoint>& path) {
    std::vector<Coordinate> coordinates;
    coordinates.reserve(path.size());
    for (const auto& waypoint : path) {
        coordinates.push_back(waypoint.coordinate);
    }
    return coordinates;
}

/** Waypoint types by their wire names ("scan", "transit", ...), parallel to the path's points. */
nlohmann::ordered_json typesToJson(const std::vector<Waypoint>& path) {
    auto array = nlohmann::ordered_json::array();
    for (const auto& waypoint : path) {
        array.push_back(waypoint.type);
    }
    return array;
}

float pathLengthMeters(const std::vector<Waypoint>& path) {
    float length = 0.0f;
    for (size_t i = 1; i < path.size(); ++i) {
        length += distanceInMeters(path[i - 1].coordinate, path[i].coordinate);
    }
    return length;
}

std::filesystem::path outputDirectory() {
    if (const char* dir = std::getenv("ROUTE_PLANNER_OUTPUT_DIR"); dir && *dir) {
        return dir;
    }
    return std::filesystem::current_path();
}

} // namespace

TEST(RoutePlannerVisualization, writePathsForAllCornerOptions) {
    constexpr int overlap = 10;

    nlohmann::ordered_json output;
    output["overlapPercentage"] = overlap;
    output["footprintMeters"] = kFootprintMeters;
    output["shapes"] = nlohmann::ordered_json::array();

    for (const auto& [name, shape] : visualizationShapes()) {
        for (const auto& [alignmentName, alignment] : kVisualizedLaneAlignments) {
            SCOPED_TRACE(name + " / " + alignmentName);
            nlohmann::ordered_json shapeJson;
            shapeJson["name"] = name;
            shapeJson["alignment"] = alignmentName;
            shapeJson["shape"] = toJson(shape);

            const auto lines = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(
                shape, settingsFor(RouteCornerOption::NONE, alignment, overlap));
            auto linesJson = nlohmann::ordered_json::array();
            for (const auto& [first, second] : lines) {
                linesJson.push_back(toJson({first, second}));
            }
            shapeJson["sweepLines"] = linesJson;

            shapeJson["paths"] = nlohmann::ordered_json::object();
            shapeJson["waypointTypes"] = nlohmann::ordered_json::object();
            shapeJson["pathLengthsMeters"] = nlohmann::ordered_json::object();
            for (const auto& [cornerName, corner] : kVisualizedCornerOptions) {
                const auto path = BoustrophedonRoutePlanner::generateSimpleSweepPath(
                    shape, settingsFor(corner, alignment, overlap));
                EXPECT_FALSE(path.empty()) << "corner option " << cornerName << ", alignment " << alignmentName;
                shapeJson["paths"][cornerName] = toJson(coordinatesOf(path));
                shapeJson["waypointTypes"][cornerName] = typesToJson(path);
                shapeJson["pathLengthsMeters"][cornerName] = pathLengthMeters(path);
            }

            output["shapes"].push_back(shapeJson);
        }
    }

    const auto file = outputDirectory() / "route_planner_paths.json";
    std::ofstream os(file);
    ASSERT_TRUE(os.is_open()) << "could not open " << file;
    os << output.dump(2);
    os.close();

    std::cout << "[ RoutePlannerVisualization ] wrote " << file << std::endl;
}
