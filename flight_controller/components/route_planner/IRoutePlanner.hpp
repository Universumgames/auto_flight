#pragma once
#include <algorithm>
#include <cmath>
#include <iterator>

#include "Packets.hpp"
#include "geometry_helper.hpp"
#include "homog2d.hpp"
#include "types.hpp"
#include "geo_helper.hpp"
#include "glm/geometric.hpp"

using namespace h2d;

class IRoutePlanner {
public:
    virtual ~IRoutePlanner() = default;

    /**
     * Plan a route for the given shape using the specified algorithm.
     * @param shape The shape to cover
     * @param noFlyZones Areas inside the shape the route must not enter (implementations may ignore them)
     * @param settings The route settings to use, including the algorithm and overlap percentage
     * @param cameraInfo The camera information to use
     * @return The planned route
     */
    virtual std::vector<Waypoint> planRoute(const std::vector<Coordinate>& shape,
                                            const std::vector<NoFlyZone>& noFlyZones,
                                            const RouteSettings& settings,
                                            const CameraInfo& cameraInfo) = 0;

    /**
     * Plan a route for the given shape without any no-fly zones.
     * Derived classes need `using IRoutePlanner::planRoute;` to keep this overload visible.
     */
    std::vector<Waypoint> planRoute(const std::vector<Coordinate>& shape, const RouteSettings& settings, const CameraInfo& cameraInfo) {
        return planRoute(shape, {}, settings, cameraInfo);
    }

    [[nodiscard]] virtual RouteAlgorithm getImplementedAlgorithm() const = 0;

    [[nodiscard]] virtual std::vector<RouteAlgorithmFeature> getImplementedFeatures() const = 0;

    [[nodiscard]] virtual bool supportsAlgorithm(RouteAlgorithm algorithm) const {
        return algorithm == getImplementedAlgorithm();
    }

    static std::vector<Coordinate> calculateIntermediatePoints(const std::vector<Coordinate>& rawPath,
                                                               float maxPointDistance);

    static std::vector<Coordinate> calculateQuadraticBezierCurve(const Coordinate& p0, const Coordinate& p1,
                                                                 const Coordinate& p2, int numPoints) {
        std::vector<Coordinate> curvePoints;
        curvePoints.reserve(numPoints);
        for (int i = 0; i <= numPoints; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(numPoints);
            float u = 1.0f - t;
            float x = u * u * p0.longitude + 2 * u * t * p1.longitude + t * t * p2.longitude;
            float y = u * u * p0.latitude + 2 * u * t * p1.latitude + t * t * p2.latitude;
            curvePoints.push_back({x, y});
        }
        return curvePoints;
    }

    static std::vector<Coordinate> calculateCubicBezierCurve(const Coordinate& p0, const Coordinate& p1,
                                                             const Coordinate& p2, const Coordinate& p3,
                                                             int numPoints) {
        std::vector<Coordinate> curvePoints;
        curvePoints.reserve(numPoints);
        for (int i = 0; i <= numPoints; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(numPoints);
            float u = 1.0f - t;
            float x = u * u * u * p0.longitude + 3 * u * u * t * p1.longitude + 3 * u * t * t * p2.longitude + t * t * t
                * p3.longitude;
            float y = u * u * u * p0.latitude + 3 * u * u * t * p1.latitude + 3 * u * t * t * p2.latitude + t * t * t *
                p3.latitude;
            curvePoints.push_back({x, y});
        }
        return curvePoints;
    }

    static void generateFourPointCorner(const std::pair<Coordinate, Coordinate>& lastLine,
                                        const std::pair<Coordinate, Coordinate>& line,
                                        float overshoot,
                                        std::vector<Waypoint>& path, const RouteSettings& settings,
                                        WaypointType cornerWaypointType = WaypointType::TRANSIT,
                                        WaypointType linePointWaypointType = WaypointType::SCAN) {
        auto nextPoint = line.first;
        auto nextNextPoint = line.second;
        auto nextPointV = nextPoint.toVec2();
        auto nextNextPointV = nextNextPoint.toVec2();
        auto lastPointV = lastLine.second.toVec2();
        auto lastLastPointV = lastLine.first.toVec2();
        auto directionComing = glm::normalize(lastPointV - lastLastPointV);
        auto directionGoing = glm::normalize(nextNextPointV - nextPointV);
        auto directionTurn = glm::normalize(nextPointV - lastPointV);

        auto intermediateV = lastPointV + directionComing * 0.2f * overshoot - directionGoing * 0.7f * overshoot +
            directionTurn * 0.4f * overshoot;
        auto intermediate2V = nextPointV + directionComing * 0.8f * overshoot - directionGoing * 0.2f * overshoot -
            directionTurn * 0.1f * overshoot;

        path.push_back({Coordinate::fromVec2(intermediateV), cornerWaypointType});
        path.push_back({Coordinate::fromVec2(intermediate2V), cornerWaypointType});
        path.push_back({nextPoint, linePointWaypointType});
        path.push_back({nextNextPoint, linePointWaypointType});
    }

    /**
     * Generate a cubic bezier turn from the end of one line to the start of the next one.
     * The control points extend each line beyond its end/start along the line's own direction,
     * so the curve leaves the previous line and enters the next line tangentially, independent
     * of the flight direction or line orientation.
     * The start point (end of previous line) is not added, as it is already part of the path.
     * Both points of the next line are added after the curve.
     */
    static void generateBezierCorner(const std::pair<Coordinate, Coordinate>& lastLine,
                                     const std::pair<Coordinate, Coordinate>& line,
                                     float overshoot, int numPoints, std::vector<Waypoint>& path,
                                     const RouteSettings& settings,
                                     WaypointType cornerWaypointType = WaypointType::TRANSIT,
                                     WaypointType linePointWaypointType = WaypointType::SCAN) {
        auto direction = [](const Coordinate& from, const Coordinate& to) -> std::pair<float, float> {
            const float dLon = to.longitude - from.longitude;
            const float dLat = to.latitude - from.latitude;
            const float len = std::sqrt(dLon * dLon + dLat * dLat);
            if (len <= 0.0f) return {0.0f, 0.0f};
            return {dLon / len, dLat / len};
        };

        const auto [lastDirLon, lastDirLat] = direction(lastLine.first, lastLine.second);
        const auto [nextDirLon, nextDirLat] = direction(line.first, line.second);


        const Coordinate& p0 = lastLine.second;
        const Coordinate p1 = {
            .longitude = p0.longitude + lastDirLon * overshoot,
            .latitude = p0.latitude + lastDirLat * overshoot
        };
        const Coordinate& p3 = line.first;
        const Coordinate p2 = {
            .longitude = p3.longitude - nextDirLon * overshoot,
            .latitude = p3.latitude - nextDirLat * overshoot
        };

        auto curve = calculateCubicBezierCurve(p0, p1, p2, p3, numPoints);
        // skip p0, it's already in the path, and p3 == line.first, it's part of the next line
        std::transform(curve.begin() + 1, curve.end() - 1, std::back_inserter(path),
                       [cornerWaypointType](const Coordinate& c) { return Waypoint{c, cornerWaypointType}; });
        path.push_back({line.first, linePointWaypointType});
        path.push_back({line.second, linePointWaypointType});
    }

#define CORNER_CHECK_LINES_NOT_CONNECTED()\
    if (lastLine.second == line.first) {\
    ESP_LOGW("RoutePlanner",\
             "Consecutive lines share a point, skipping corner generation, use other corner option or adjust line generation for algorithm %d",\
             static_cast<int>(settings.routeAlgorithm));\
    mergedPath.push_back({line.first, WaypointType::SCAN});\
    mergedPath.push_back({line.second, WaypointType::SCAN});\
    break;\
}

    static float overshoot(float distance) {
        return std::min(metersToLatitudeDegree(40), std::pow(distance, 1.1f));
    }

    static float inset(float distance) {
        return overshoot(distance) * 1.1f;
    }

    static void addCorner(const std::pair<Coordinate, Coordinate>& lastLine,
                          const std::pair<Coordinate, Coordinate>& line,
                          std::vector<Waypoint>& mergedPath,
                          const RouteSettings& settings) {
        switch (settings.cornerOption) {
        case RouteCornerOption::FOUR_POINT_INTERPOLATION: {
            CORNER_CHECK_LINES_NOT_CONNECTED();
            auto distance = GeometryHelper::distanceBetweenCoordinates(lastLine.second, line.first);
            generateFourPointCorner(lastLine, line, overshoot(distance), mergedPath, settings);
            break;
        }
        case RouteCornerOption::BEZIER_QUADRATIC: {
            CORNER_CHECK_LINES_NOT_CONNECTED();
            auto distance = GeometryHelper::distanceBetweenCoordinates(lastLine.second, line.first);
            generateBezierCorner(lastLine, line, overshoot(distance), 5, mergedPath, settings);
            break;
        }
        case RouteCornerOption::NONE:
        default: {
            mergedPath.push_back({lastLine.second, WaypointType::TRANSIT});
            mergedPath.push_back({line.first, WaypointType::SCAN});
            mergedPath.push_back({line.second, WaypointType::SCAN});
            break;
        }
        }
    }

    /**
     * Shorten every line at both ends to leave room for the corners, if settings.insetRouteForCorners is set,
     * otherwise the lines are returned unchanged. Zero-length lines are dropped when insetting. The line segments
     * are expected to already be ordered and oriented in flight direction (first = entry point, second = exit point).
     */
    static std::vector<std::pair<Coordinate, Coordinate>> insetLineSegments(
        const std::vector<std::pair<Coordinate, Coordinate>>& lineSegments, const RouteSettings& settings) {
        if (!settings.insetRouteForCorners) return lineSegments;

        std::vector<std::pair<Coordinate, Coordinate>> insetLines;
        const size_t count = lineSegments.size();
        for (size_t i = 0; i < count; ++i) {
            const auto& line = lineSegments[i];
            const auto lineVector = line.second - line.first;
            const float length = GeometryHelper::distanceBetweenCoordinates(line.first, line.second);
            if (length <= 0.0f) {
                ESP_LOGW("RoutePlanner", "Line segment has zero length, skipping: (%f, %f) -> (%f, %f)",
                         line.first.longitude, line.first.latitude, line.second.longitude, line.second.latitude);
                continue;
            }

            const float distanceToPrevious = i > 0
                                                 ? GeometryHelper::distanceBetweenCoordinates(
                                                     lineSegments[i - 1].second, line.first)
                                                 : 0.0f;
            const float distanceToNext = i + 1 < count
                                             ? GeometryHelper::distanceBetweenCoordinates(
                                                 line.second, lineSegments[i + 1].first)
                                             : 0.0f;

            // The leg closing the route is much longer than a normal turn and would inset the route's start and
            // end too far, so these two ends use the same inset as the other end of their line.
            float startInset = inset(i > 0 ? distanceToPrevious : distanceToNext);
            float endInset = inset(i + 1 < count ? distanceToNext : distanceToPrevious);

            // keep at least 10% of short lines, otherwise start and end would swap and reverse the line
            const float maxInset = length * 0.9f;
            if (const float totalInset = startInset + endInset; totalInset > maxInset) {
                startInset *= maxInset / totalInset;
                endInset *= maxInset / totalInset;
            }

            const auto alongLine = [&](float distance) {
                return Coordinate{
                    .longitude = lineVector.longitude / length * distance,
                    .latitude = lineVector.latitude / length * distance
                };
            };
            insetLines.emplace_back(line.first + alongLine(startInset), line.second - alongLine(endInset));
        }
        return insetLines;
    }

    /**
     * Connect line segments into a single path with the corner option from the settings, without insetting them.
     * The line segments are expected to already be ordered and oriented in flight direction.
     */
    static std::vector<Waypoint> connectLineSegments(const std::vector<std::pair<Coordinate, Coordinate>>& lineSegments,
                                                     const RouteSettings& settings) {
        std::vector<Waypoint> mergedPath;
        if (lineSegments.empty()) return mergedPath;

        // first line has no preceding corner
        mergedPath.push_back({lineSegments.front().first, WaypointType::SCAN});
        mergedPath.push_back({lineSegments.front().second, WaypointType::SCAN});

        for (size_t i = 1; i < lineSegments.size(); ++i) {
            addCorner(lineSegments[i - 1], lineSegments[i], mergedPath, settings);
        }

        return mergedPath;
    }

    /**
     * Merge line segments into a single path: inset them (see insetLineSegments), then connect them. The line
     * segments are expected to already be ordered and oriented in flight direction (first = entry point,
     * second = exit point).
     */
    static std::vector<Waypoint> mergeLineSegments(const std::vector<std::pair<Coordinate, Coordinate>>& lineSegments,
                                                   const RouteSettings& settings) {
        return connectLineSegments(insetLineSegments(lineSegments, settings), settings);
    }

    static std::vector<Waypoint> generateConnectToStart(const std::vector<NoFlyZone>& noFlyZones,
                                                        const RouteSettings& settings,
                                                        const std::vector<Coordinate>& path, const std::pair<Coordinate, Coordinate>& startLine, const std::pair<Coordinate, Coordinate>& endLine) {
        std::vector<Waypoint> mergedPath;
        switch (settings.returnToStart) {
        case RouteReturnToStart::NONE:
            break;
        case RouteReturnToStart::STRAIGHT:
            addCorner(endLine, startLine, mergedPath, settings);
            break;
        case RouteReturnToStart::NAIVE:
            // TODO: Implement naive return to start
            break;
        default:
            ESP_LOGW("RoutePlanner", "Unknown return to start option: %d", static_cast<int>(settings.returnToStart));
            break;
        }
        return mergedPath;
    }
};
