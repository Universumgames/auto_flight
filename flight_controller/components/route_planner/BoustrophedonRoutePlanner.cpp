#include "BoustrophedonRoutePlanner.hpp"
#include <cmath>

#include "esp_log.h"
#include "geometry_helper.hpp"

std::vector<Coordinate> BoustrophedonRoutePlanner::planRoute(const std::vector<Coordinate>& shape,
                                                             const RouteSettings& settings) {
    auto rawPath = generateSimpleSweepPath(
        shape, settings);
    if (rawPath.empty()) {
        std::cerr << "No raw path generated for the given shape, cannot plan route" << std::endl;
        return {};
    }
    ESP_LOGI("RoutePlanner", "Generated raw path with %d points", rawPath.size());
    return rawPath;
}


std::vector<std::pair<Coordinate, Coordinate>> BoustrophedonRoutePlanner::generateSimpleSweepLines(
    const std::vector<Coordinate>& shape, const RouteSettings& settings) {
    if (shape.size() < 3) {
        std::cerr << "Shape must have at least 3 points to generate sweep lines" << std::endl;
        return {};
    }
    Coordinate leftMost{}, rightMost{}, topMost{}, bottomMost{};
    GeometryHelper::getMostOuterPoints(shape, leftMost, rightMost, topMost, bottomMost);
    Coordinate topLeft = {.longitude = leftMost.longitude, .latitude = topMost.latitude};
    Coordinate bottomRight = {.longitude = rightMost.longitude, .latitude = bottomMost.latitude};

    ESP_LOGI("RoutePlanner",
             "Shape bounds: leftMost=(%.6f, %.6f), rightMost=(%.6f, %.6f), topMost=(%.6f, %.6f), bottomMost=(%.6f, %.6f)",
             leftMost.longitude, leftMost.latitude, rightMost.longitude, rightMost.latitude,
             topMost.longitude, topMost.latitude, bottomMost.longitude, bottomMost.latitude);

    const float swathDistance = metersToLatitudeDegree(
        metersToLatitudeDegree(40) * (1.0f - ((float)settings.overlapPercentage / 100.0f))) * (1.0f - ((float)settings.
        overlapPercentage / 100.0f));

    const double latDiff = topMost.latitude - bottomMost.latitude - swathDistance * 0.9f;
    int lineCount = std::ceil(latDiff / swathDistance);
    if (lineCount <= 0) lineCount = 1;
    const double lineDistance = latDiff / (float)lineCount;

    ESP_LOGI("RoutePlanner",
             "Generating %d sweep lines with distance %.6f degrees for shape with lat diff %.6f degrees, with swathDistance %.6f",
             lineCount, lineDistance, latDiff, swathDistance);

    if (std::isnan(lineDistance) || lineDistance <= 0.0) {
        std::cerr << "Calculated line distance is NaN or non-positive, cannot generate sweep lines" << std::endl;
        return {};
    }

    std::vector<std::pair<Coordinate, Coordinate>> lines;
    for (int i = 0; i < lineCount; i++) {
        std::pair<Coordinate, Coordinate> line = {
            {
                .longitude = topLeft.longitude,
                .latitude = topLeft.latitude - (float)(i * lineDistance) - 0.5f * swathDistance
            },
            {
                .longitude = bottomRight.longitude,
                .latitude = topLeft.latitude - (float)(i * lineDistance) - 0.5f * swathDistance
            }
        };
        lines.push_back(line);
    }
    return lines;
}

std::vector<std::pair<Coordinate, Coordinate>> BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(
    const std::vector<Coordinate>& shape, const RouteSettings& settings) {
    auto simpleLines = generateSimpleSweepLines(shape, settings);
    if (simpleLines.empty()) {
        std::cerr << "No simple sweep lines generated for the given shape, cannot generate contained lines" <<
            std::endl;
        return {};
    }
    std::vector<std::pair<Coordinate, Coordinate>> lines;
    for (const auto& line : simpleLines) {
        auto intersections = GeometryHelper::getShapeIntersection(shape, line.first, line.second);
        if (!std::isnan(intersections.first.latitude) && !std::isnan(intersections.first.longitude) &&
            !std::isnan(intersections.second.latitude) && !std::isnan(intersections.second.longitude)) {
            lines.push_back(intersections);
        }
    }
    return lines;
}


std::vector<Coordinate> BoustrophedonRoutePlanner::generateSimpleSweepPath(
    const std::vector<Coordinate>& shape, const RouteSettings& settings) {
    const auto lines = generateContainedSimpleSweepLines(shape, settings);
    if (lines.empty()) {
        std::cerr << "No sweep lines generated for the given shape, cannot generate path" << std::endl;
        return {};
    }
    std::vector<Coordinate> path;
    Coordinate lastPoint = lines[0].first;
    bool startLeft = true;
    for (const auto& line : lines) {
        auto nextPoint = startLeft ? line.first : line.second;
        auto nextNextPoint = startLeft ? line.second : line.first;
        const auto linesDist = lastPoint.latitude - nextPoint.latitude;
        Coordinate intermediate = {
            .longitude = nextPoint.longitude + linesDist * (startLeft ? -1.0f : 1.0f),
            .latitude = nextPoint.latitude + 0.7f * linesDist
        };
        Coordinate intermediate2 = {
            .longitude = nextPoint.longitude + (intermediate.longitude - nextPoint.longitude) * 0.8f,
            .latitude = nextPoint.latitude + 0.1f * linesDist
        };

        path.push_back(intermediate);
        path.push_back(intermediate2);
        path.push_back(nextPoint);
        path.push_back(nextNextPoint);
        startLeft = !startLeft;
        lastPoint = nextNextPoint;
    }
    return path;
}
