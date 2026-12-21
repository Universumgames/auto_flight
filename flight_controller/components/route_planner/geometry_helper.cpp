#include "geometry_helper.hpp"

std::optional<std::pair<Coordinate, Coordinate>> GeometryHelper::getShapeIntersection(
    const std::vector<Coordinate>& shape, const Coordinate& p1, const Coordinate& p2) {
    auto intersections = getShapeIntersections(shape, p1, p2);
    if (intersections.empty()) {
        return std::nullopt;
    }
    return std::make_optional(std::pair{intersections.front(), intersections.back()});
}

Point2d GeometryHelper::intersection(const Point2d& a, const Point2d& b, const Point2d& c, const Point2d& d) {
    auto intersect = Line2d(a, b).intersects(Line2d(c, d));
    if (intersect()) {
        return intersect.get();
    }
    return {NAN, NAN};
}

void GeometryHelper::getMostOuterPoints(const std::vector<Coordinate>& shape, Coordinate& leftMost,
                                           Coordinate& rightMost, Coordinate& topMost, Coordinate& bottomMost) {
    if (shape.empty()) {
        leftMost = rightMost = topMost = bottomMost = {NAN, NAN};
        return;
    }

    leftMost = rightMost = topMost = bottomMost = shape[0];

    for (const auto& point : shape) {
        if (point.longitude < leftMost.longitude) {
            leftMost = point;
        }
        if (point.longitude > rightMost.longitude) {
            rightMost = point;
        }
        if (point.latitude > topMost.latitude) {
            topMost = point;
        }
        if (point.latitude < bottomMost.latitude) {
            bottomMost = point;
        }
    }
}

bool GeometryHelper::isCrossingAntiMeridian(const std::vector<Coordinate>& shape) {
    Coordinate lastPoint = shape.back(); // first check is comparing last point of polygon with first point
    // check all points with the next one if they step over the antimeridian (aka from 179deg to -179 deg and vise versa)
    for (const auto& point : shape) {
        if (std::signbit(lastPoint.longitude) != std::signbit(point.longitude) && std::abs(lastPoint.longitude) > 100) {
            return true;
        }
        lastPoint = point;
    }
    return false;
}

std::vector<Coordinate> GeometryHelper::getShapeIntersections(
    const std::vector<Coordinate>& shape, const Coordinate& p1, const Coordinate& p2) {
    // direction of the line, canonicalized so the result order does not depend on the order of p1/p2
    // (left -> right for horizontal lines, bottom -> top for vertical lines)
    double dx = p2.longitude - p1.longitude;
    double dy = p2.latitude - p1.latitude;
    if (dx < 0 || (dx == 0 && dy < 0)) {
        dx = -dx;
        dy = -dy;
    }
    if (dx == 0 && dy == 0) {
        // p1 == p2 does not define a line
        return {};
    }

    std::vector<Point2d> shapePoints;
    bool wrapsOverAntiMeridian = isCrossingAntiMeridian(shape);
    std::ranges::transform(shape, std::back_inserter(shapePoints),
                           [wrapsOverAntiMeridian](const Coordinate& coord) {
                               if (wrapsOverAntiMeridian) {
                                   return Point2d(coord.longitude < 0 ? coord.longitude + 360 : coord.longitude,
                                                  coord.latitude);
                               }
                               return Point2d(coord.longitude, coord.latitude);
                           });
    CPolyline shapeLine(shapePoints);
    auto intersects = shapeLine.intersects(Line2d(Point2d{p1.longitude, p1.latitude}, Point2d{p2.longitude, p2.latitude}));

    if (intersects()) {
        auto intersections = intersects.get();
        if (intersections.empty()) {
            return {};
        }
        // get the outermost intersections along the line direction to work for concave shapes
        std::vector<Coordinate> result;
        std::ranges::transform(intersections, std::back_inserter(result),
                                      [](const Point2d& point) {
                                          return
                                              Coordinate{(float)point.getX(), (float)point.getY()};
                                      });
        std::ranges::sort(result, [dx, dy, p1](const Coordinate& a, const Coordinate& b) {
            double da = (a.longitude - p1.longitude) * dx + (a.latitude - p1.latitude) * dy;
            double db = (b.longitude - p1.longitude) * dx + (b.latitude - p1.latitude) * dy;
            return da < db;
        });
        return result;
    }
    return {};

}

float GeometryHelper::distanceBetweenCoordinates(const Coordinate& a, const Coordinate& b) {
    const auto dLon = b.longitude - a.longitude;
    const auto dLat = b.latitude - a.latitude;
    return std::sqrt(dLon * dLon + dLat * dLat);
}