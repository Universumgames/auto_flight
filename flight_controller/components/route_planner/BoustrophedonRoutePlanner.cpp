#include "BoustrophedonRoutePlanner.hpp"
#include <cmath>

#include "esp_log.h"
#include "geometry_helper.hpp"

std::vector<Waypoint> BoustrophedonRoutePlanner::planRoute(const std::vector<Coordinate>& shape,
                                                             const std::vector<NoFlyZone>& /*noFlyZones*/,
                                                             const RouteSettings& settings,
                                                             const CameraInfo& /*cameraInfo*/) {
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

    const auto swathDistance =
        metersToLatitudeDegree(40) * (1.0f - ((float)settings.overlapPercentage / 100.0f));

    const auto rawWidth = settings.laneAlignment == LaneAlignment::HORIZONTAL
                                 ? (topMost.latitude - bottomMost.latitude)
                                 : (rightMost.longitude - leftMost.longitude);
    const auto width = rawWidth - swathDistance * 0.9f;
    auto lineCount = std::ceil(width / swathDistance);
    // offset of the first line from the top/left edge of the shape
    float firstLineOffset = 0.5f * swathDistance;
    float lineDistance;
    if (lineCount <= 1) {
        // shape fits within (roughly) one swath: a single line through the middle of the shape covers it
        lineCount = 1;
        lineDistance = 0.0;
        firstLineOffset = std::min(firstLineOffset, rawWidth / 2.0f);
    }
    else {
        lineDistance = width / lineCount;
    }

    if (lineCount * lineDistance < rawWidth) {
        // rounding error: the last line would be outside the shape, so we need one more line
        lineCount++;
    }

    ESP_LOGI("RoutePlanner",
             "Generating %d sweep lines with distance %.6f degrees for shape with diff %.6f degrees, with swathDistance %.6f",
             lineCount, lineDistance, width, swathDistance);

    if (std::isnan(lineDistance) || std::isnan(firstLineOffset) || lineDistance < 0.0 || rawWidth <= 0.0) {
        std::cerr << "Calculated line distance is NaN or shape has no extent, cannot generate sweep lines" << std::endl;
        return {};
    }

    std::vector<std::pair<Coordinate, Coordinate>> lines;
    for (int i = 0; i < lineCount; i++) {
        switch (settings.laneAlignment) {
        case LaneAlignment::HORIZONTAL: {
            std::pair<Coordinate, Coordinate> line = {
                {
                    .longitude = topLeft.longitude,
                    .latitude = topLeft.latitude - (float)(i * lineDistance) - firstLineOffset
                },
                {
                    .longitude = bottomRight.longitude,
                    .latitude = topLeft.latitude - (float)(i * lineDistance) - firstLineOffset
                }
            };
            lines.push_back(line);
            break;
        }
        case LaneAlignment::VERTICAL:{
            std::pair<Coordinate, Coordinate> line = {
                {
                    .longitude = topLeft.longitude + (float)(i * lineDistance) + firstLineOffset,
                    .latitude = topLeft.latitude
                },
                {
                    .longitude = topLeft.longitude + (float)(i * lineDistance) + firstLineOffset,
                    .latitude = bottomRight.latitude
                }
            };
            lines.push_back(line);
            break;
        }
        }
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

        if (intersections && !std::isnan(intersections->first.latitude) && !std::isnan(intersections->first.longitude) &&
            !std::isnan(intersections->second.latitude) && !std::isnan(intersections->second.longitude)) {
            lines.push_back(*intersections);
        }else {
            lines.push_back(line);
        }
    }
    return lines;
}


std::vector<Waypoint> BoustrophedonRoutePlanner::generateSimpleSweepPath(
    const std::vector<Coordinate>& shape, const RouteSettings& settings) {
    const auto lines = generateContainedSimpleSweepLines(shape, settings);
    if (lines.empty()) {
        std::cerr << "No sweep lines generated for the given shape, cannot generate path" << std::endl;
        return {};
    }
    std::vector<std::pair<Coordinate, Coordinate>> orientedLines;
    auto startLeft = true;
    for (const auto& line : lines) {
        if (startLeft) {
            orientedLines.push_back(line);
        }
        else {
            orientedLines.emplace_back(line.second, line.first);
        }
        startLeft = !startLeft;
    }
    return mergeLineSegments(orientedLines, settings);
}
