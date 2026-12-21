#pragma once
#include "homog2d.hpp"
#include "types.hpp"

using namespace h2d;

namespace GeometryHelper{
    /**
     * Get the intersection points of the shape with the line defined by p1 and p2. If there are multiple intersections, the most outer points are returned.
     * @param shape The shape to check for intersection, defined as a list of coordinates (longitude, latitude) that form a closed polygon
     * @param p1 The first point of the line
     * @param p2 The second point of the line
     * @return A pair of coordinates representing the intersection points. If there are no intersections, both coordinates will be (NAN, NAN)
     */
    std::optional<std::pair<Coordinate, Coordinate>> getShapeIntersection(const std::vector<Coordinate>& shape, const Coordinate& p1, const Coordinate& p2);

    std::vector<Coordinate> getShapeIntersections(const std::vector<Coordinate>& shape, const Coordinate& p1, const Coordinate& p2);

    /**
     * Get the point of intersection between the lines ab and cd
     * @param a point a
     * @param b point b
     * @param c point c
     * @param d point d
     * @return intersection point or (NAN, NAN) if lines are parallel or do not intersect within the line segments
     */
    Point2d intersection(const Point2d& a, const Point2d& b, const Point2d& c, const Point2d& d);

    void getMostOuterPoints(const std::vector<Coordinate>& shape, Coordinate& leftMost, Coordinate& rightMost, Coordinate& topMost, Coordinate& bottomMost);

    /**
     * Check if the shape is crossing the anti meridian line (180th meridian)
     * @param shape the shape to check
     * @return true if the shape is crossing the anti meridian line, false otherwise
     */
    bool isCrossingAntiMeridian(const std::vector<Coordinate>& shape);

    float distanceBetweenCoordinates(const Coordinate& a, const Coordinate& b);
}
