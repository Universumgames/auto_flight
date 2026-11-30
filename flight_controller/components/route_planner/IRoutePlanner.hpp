#pragma once
#include <cmath>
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
     * @param settings The route settings to use, including the algorithm and overlap percentage
     * @return The planned route
     */
    virtual std::vector<Coordinate> planRoute(const std::vector<Coordinate>& shape, const RouteSettings& settings) = 0;

    [[nodiscard]] virtual RouteAlgorithm getImplementedAlgorithm() const = 0;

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

    static void generateFourPointCorner(const std::pair<Coordinate, Coordinate>& lastLine, const std::pair<Coordinate, Coordinate>& line,
                                        std::vector<Coordinate>& path, const RouteSettings& settings) {
        auto nextPoint = line.first;
        auto nextNextPoint = line.second;
        const auto isHorizontal = settings.laneAlignment == LaneAlignment::HORIZONTAL;
        auto nextPointV = nextPoint.toVec2();
        auto nextNextPointV = nextNextPoint.toVec2();
        auto lastPointV = lastLine.second.toVec2();
        auto lastLastPointV = lastLine.first.toVec2();
        const auto linesDist = glm::distance(lastPointV, nextPointV);
        auto directionComing = glm::normalize(lastPointV - lastLastPointV);
        auto directionGoing = glm::normalize(nextNextPointV - nextPointV);
        auto directionTurn = glm::normalize(nextPointV - lastPointV);

        auto intermediateV = lastPointV + directionComing * 0.2f * linesDist - directionGoing * 0.7f * linesDist + directionTurn * 0.4f * linesDist;
        auto intermediate2V = nextPointV + directionComing * 0.8f * linesDist - directionGoing * 0.2f * linesDist - directionTurn * 0.1f * linesDist;

        path.push_back(Coordinate::fromVec2(intermediateV));
        path.push_back(Coordinate::fromVec2(intermediate2V));
        path.push_back(nextPoint);
        path.push_back(nextNextPoint);
    }

    /**
     * Generate a cubic bezier turn from the end of one line to the start of the next one.
     * The control points extend each line beyond its end/start along the line's own direction,
     * so the curve leaves the previous line and enters the next line tangentially, independent
     * of the flight direction or line orientation.
     * The start point (end of previous line) is not added, as it is already part of the path.
     */
    static void generateBezierCorner(const std::pair<Coordinate, Coordinate>& lastLine,
                                     const std::pair<Coordinate, Coordinate>& line,
                                     float overshoot, int numPoints, std::vector<Coordinate>& path, const RouteSettings& settings) {
        auto direction = [](const Coordinate& from, const Coordinate& to) -> std::pair<float, float> {
            const float dLon = to.longitude - from.longitude;
            const float dLat = to.latitude - from.latitude;
            const float len = std::sqrt(dLon * dLon + dLat * dLat);
            if (len <= 0.0f) return {0.0f, 0.0f};
            return {dLon / len, dLat / len};
        };

        const auto [lastDirLon, lastDirLat] = direction(lastLine.first, lastLine.second);
        const auto [nextDirLon, nextDirLat] = direction(line.first, line.second);

        const auto dist = settings.considerPointDistance ? glm::distance(lastLine.second.toVec2(), line.first.toVec2()) : overshoot;

        const Coordinate& p0 = lastLine.second;
        const Coordinate p1 = {
            .longitude = p0.longitude + lastDirLon * overshoot,
            .latitude = p0.latitude + lastDirLat * overshoot
        };
        const Coordinate& p3 = line.first;
        const Coordinate p2 = {
            .longitude = p3.longitude - nextDirLon * overshoot * (dist / overshoot),
            .latitude = p3.latitude - nextDirLat * overshoot * (dist / overshoot)
        };

        auto curve = calculateCubicBezierCurve(p0, p1, p2, p3, numPoints);
        // skip p0, it's already in the path; curve ends with p3 == line.first
        path.insert(path.end(), curve.begin() + 1, curve.end());
    }

#define CORNER_CHECK_LINES_NOT_CONNECTED()\
    if (lastLine.second == line.first) {\
    ESP_LOGW("RoutePlanner",\
             "Consecutive lines share a point, skipping corner generation, use other corner option or adjust line generation for algorithm %d",\
             static_cast<int>(settings.routeAlgorithm));\
    mergedPath.push_back(line.first);\
    mergedPath.push_back(line.second);\
    break;\
}

    /**
     * Merge line segments into a single path. The line segments are expected to already be
     * ordered and oriented in flight direction (first = entry point, second = exit point).
     */
    static std::vector<Coordinate> mergeLineSegments(const std::vector<std::pair<Coordinate, Coordinate>>& lineSegments,
                                                     const RouteSettings& settings) {
        std::vector<Coordinate> mergedPath;
        if (lineSegments.empty()) return mergedPath;

        // first line has no preceding corner
        mergedPath.push_back(lineSegments.front().first);
        mergedPath.push_back(lineSegments.front().second);

        for (size_t i = 1; i < lineSegments.size(); ++i) {
            const auto& lastLine = lineSegments[i - 1];
            const auto& line = lineSegments[i];
            switch (settings.cornerOption) {
            case RouteCornerOption::FOUR_POINT_INTERPOLATION: {
                CORNER_CHECK_LINES_NOT_CONNECTED();
                generateFourPointCorner(lastLine, line, mergedPath, settings);
                break;
            }
            case RouteCornerOption::BEZIER_QUADRATIC: {
                CORNER_CHECK_LINES_NOT_CONNECTED();
                generateBezierCorner(lastLine, line, metersToLatitudeDegree(40), 5, mergedPath, settings);
                mergedPath.push_back(line.second);
                break;
            }
            case RouteCornerOption::NONE:
            default: {
                mergedPath.push_back(line.first);
                mergedPath.push_back(line.second);
                break;
            }
            }
        }
        return mergedPath;
    }
};
