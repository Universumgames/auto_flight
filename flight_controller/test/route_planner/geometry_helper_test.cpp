#include "geometry_helper.hpp"

#include <gtest/gtest.h>

#include "route_planner_test_helpers.hpp"

using namespace route_planner_test;

// ---------------------------------------------------------
// getMostOuterPoints
// ---------------------------------------------------------

TEST(GeometryHelperMostOuterPoints, findsExtremaInEveryDirection) {
    const std::vector<Coordinate> shape = {
        {.longitude = 0, .latitude = 50},
        {.longitude = -10, .latitude = 3},
        {.longitude = 20, .latitude = -50},
        {.longitude = 50, .latitude = 10},
        {.longitude = 20, .latitude = 20},
    };
    Coordinate leftMost{}, rightMost{}, topMost{}, bottomMost{};
    GeometryHelper::getMostOuterPoints(shape, leftMost, rightMost, topMost, bottomMost);

    EXPECT_COORD_EQ((Coordinate{.longitude = 0, .latitude = 50}), topMost);
    EXPECT_COORD_EQ((Coordinate{.longitude = 20, .latitude = -50}), bottomMost);
    EXPECT_COORD_EQ((Coordinate{.longitude = -10, .latitude = 3}), leftMost);
    EXPECT_COORD_EQ((Coordinate{.longitude = 50, .latitude = 10}), rightMost);
}

TEST(GeometryHelperMostOuterPoints, singlePointIsEveryExtremum) {
    const Coordinate point{.longitude = 8, .latitude = 50};
    Coordinate leftMost{}, rightMost{}, topMost{}, bottomMost{};
    GeometryHelper::getMostOuterPoints({point}, leftMost, rightMost, topMost, bottomMost);

    EXPECT_COORD_EQ(point, leftMost);
    EXPECT_COORD_EQ(point, rightMost);
    EXPECT_COORD_EQ(point, topMost);
    EXPECT_COORD_EQ(point, bottomMost);
}

TEST(GeometryHelperMostOuterPoints, emptyShapeYieldsNan) {
    Coordinate leftMost{}, rightMost{}, topMost{}, bottomMost{};
    GeometryHelper::getMostOuterPoints({}, leftMost, rightMost, topMost, bottomMost);

    EXPECT_TRUE(isNan(leftMost));
    EXPECT_TRUE(isNan(rightMost));
    EXPECT_TRUE(isNan(topMost));
    EXPECT_TRUE(isNan(bottomMost));
}

// ---------------------------------------------------------
// getShapeIntersection
// ---------------------------------------------------------

TEST(GeometryHelperShapeIntersection, verticalSegmentCrossedByHorizontalLine) {
    const std::vector<Coordinate> shape = {
        {.longitude = 0, .latitude = 5},
        {.longitude = 0, .latitude = -5},
    };

    const auto intersections = GeometryHelper::getShapeIntersection(
        shape, {.longitude = -1, .latitude = 0}, {.longitude = 1, .latitude = 0});

    EXPECT_COORD_EQ((Coordinate{.longitude = 0, .latitude = 0}), intersections->first);
}

TEST(GeometryHelperShapeIntersection, squareReturnsLeftThenRightEdge) {
    const std::vector<Coordinate> square = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 0, .latitude = 10},
        {.longitude = 10, .latitude = 10},
        {.longitude = 10, .latitude = 0},
    };

    // the line is passed right-to-left, the result must still be ordered left-to-right
    const auto [left, right] = GeometryHelper::getShapeIntersection(
        square, {.longitude = 20, .latitude = 4}, {.longitude = -20, .latitude = 4}).value();

    EXPECT_COORD_NEAR((Coordinate{.longitude = 0, .latitude = 4}), left, 1e-5);
    EXPECT_COORD_NEAR((Coordinate{.longitude = 10, .latitude = 4}), right, 1e-5);
}

TEST(GeometryHelperShapeIntersection, lineIsTreatedAsInfiniteNotAsSegment) {
    const std::vector<Coordinate> square = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 0, .latitude = 10},
        {.longitude = 10, .latitude = 10},
        {.longitude = 10, .latitude = 0},
    };

    // both line points lie inside the square, the intersections are still found on the edges
    const auto [left, right] = GeometryHelper::getShapeIntersection(
        square, {.longitude = 4, .latitude = 5}, {.longitude = 6, .latitude = 5}).value();

    EXPECT_COORD_NEAR((Coordinate{.longitude = 0, .latitude = 5}), left, 1e-5);
    EXPECT_COORD_NEAR((Coordinate{.longitude = 10, .latitude = 5}), right, 1e-5);
}

TEST(GeometryHelperShapeIntersection, triangleIntersectionNarrowsTowardsTip) {
    const std::vector<Coordinate> shape = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 10, .latitude = 0},
        {.longitude = 5, .latitude = 10},
    };

    const auto [left, right] = GeometryHelper::getShapeIntersection(
        shape, {.longitude = 0, .latitude = 5}, {.longitude = 1, .latitude = 5}).value();

    EXPECT_COORD_NEAR((Coordinate{.longitude = 2.5f, .latitude = 5}), left, 1e-5);
    EXPECT_COORD_NEAR((Coordinate{.longitude = 7.5f, .latitude = 5}), right, 1e-5);
}

TEST(GeometryHelperShapeIntersection, concaveShapeReturnsOuterMostIntersections) {
    // U shape, open towards the top: a line through both arms hits the boundary 4 times
    const std::vector<Coordinate> shape = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 10, .latitude = 0},
        {.longitude = 10, .latitude = 10},
        {.longitude = 7, .latitude = 10},
        {.longitude = 7, .latitude = 3},
        {.longitude = 3, .latitude = 3},
        {.longitude = 3, .latitude = 10},
        {.longitude = 0, .latitude = 10},
    };

    const auto [left, right] = GeometryHelper::getShapeIntersection(
        shape, {.longitude = 0, .latitude = 6}, {.longitude = 1, .latitude = 6}).value();

    EXPECT_COORD_NEAR((Coordinate{.longitude = 0, .latitude = 6}), left, 1e-5);
    EXPECT_COORD_NEAR((Coordinate{.longitude = 10, .latitude = 6}), right, 1e-5);
}

TEST(GeometryHelperShapeIntersection, squareVerticalLineReturnsBottomThenTop) {
    const std::vector<Coordinate> square = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 0, .latitude = 10},
        {.longitude = 10, .latitude = 10},
        {.longitude = 10, .latitude = 0},
    };

    // the line is passed top-to-bottom, the result must still be ordered bottom-to-top
    const auto [first, second] = GeometryHelper::getShapeIntersection(
        square, {.longitude = 4, .latitude = 20}, {.longitude = 4, .latitude = -20}).value();

    EXPECT_COORD_NEAR((Coordinate{.longitude = 4, .latitude = 0}), first, 1e-5);
    EXPECT_COORD_NEAR((Coordinate{.longitude = 4, .latitude = 10}), second, 1e-5);
}

TEST(GeometryHelperShapeIntersection, concaveShapeVerticalLineReturnsOuterMostIntersections) {
    // C shape, open towards the right: a vertical line through both arms hits the boundary 4 times
    const std::vector<Coordinate> shape = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 10, .latitude = 0},
        {.longitude = 10, .latitude = 3},
        {.longitude = 3, .latitude = 3},
        {.longitude = 3, .latitude = 7},
        {.longitude = 10, .latitude = 7},
        {.longitude = 10, .latitude = 10},
        {.longitude = 0, .latitude = 10},
    };

    const auto [first, second] = GeometryHelper::getShapeIntersection(
        shape, {.longitude = 6, .latitude = 0}, {.longitude = 6, .latitude = 1}).value();

    EXPECT_COORD_NEAR((Coordinate{.longitude = 6, .latitude = 0}), first, 1e-5);
    EXPECT_COORD_NEAR((Coordinate{.longitude = 6, .latitude = 10}), second, 1e-5);
}

TEST(GeometryHelperShapeIntersection, degenerateLineYieldsNan) {
    const std::vector<Coordinate> square = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 0, .latitude = 10},
        {.longitude = 10, .latitude = 10},
        {.longitude = 10, .latitude = 0},
    };

    const auto intersections = GeometryHelper::getShapeIntersection(
        square, {.longitude = 5, .latitude = 5}, {.longitude = 5, .latitude = 5});

    EXPECT_FALSE(intersections.has_value());
}

TEST(GeometryHelperShapeIntersection, lineMissingShapeYieldsNan) {
    const std::vector<Coordinate> square = {
        {.longitude = 0, .latitude = 0},
        {.longitude = 0, .latitude = 10},
        {.longitude = 10, .latitude = 10},
        {.longitude = 10, .latitude = 0},
    };

    const auto intersections = GeometryHelper::getShapeIntersection(
        square, {.longitude = 0, .latitude = 20}, {.longitude = 10, .latitude = 20});

    EXPECT_FALSE(intersections.has_value());
}

TEST(GeometryHelperShapeIntersection, antiMeridianShapeIsUnwrapped) {
    // 20 degree wide square centered on the 180th meridian
    const std::vector<Coordinate> shape = {
        {.longitude = 170, .latitude = -10},
        {.longitude = -170, .latitude = -10},
        {.longitude = -170, .latitude = 10},
        {.longitude = 170, .latitude = 10},
    };

    const auto [left, right] = GeometryHelper::getShapeIntersection(
        shape, {.longitude = 170, .latitude = 0}, {.longitude = 190, .latitude = 0}).value();

    // longitudes west of the anti meridian are shifted by +360 so the shape stays contiguous
    EXPECT_NEAR(170.0f, left.longitude, 1e-4);
    EXPECT_NEAR(190.0f, right.longitude, 1e-4);
    EXPECT_NEAR(0.0f, left.latitude, 1e-4);
    EXPECT_NEAR(0.0f, right.latitude, 1e-4);
}

// ---------------------------------------------------------
// intersection
// ---------------------------------------------------------

TEST(GeometryHelperIntersection, crossingLines) {
    const auto point = GeometryHelper::intersection(
        Point2d(0, 0), Point2d(10, 10),
        Point2d(0, 10), Point2d(10, 0));

    EXPECT_NEAR(5.0, point.getX(), 1e-9);
    EXPECT_NEAR(5.0, point.getY(), 1e-9);
}

TEST(GeometryHelperIntersection, perpendicularAxisLines) {
    const auto point = GeometryHelper::intersection(
        Point2d(-3, 2), Point2d(3, 2),
        Point2d(1, -5), Point2d(1, 5));

    EXPECT_NEAR(1.0, point.getX(), 1e-9);
    EXPECT_NEAR(2.0, point.getY(), 1e-9);
}

TEST(GeometryHelperIntersection, parallelLinesYieldNan) {
    const auto point = GeometryHelper::intersection(
        Point2d(0, 0), Point2d(10, 0),
        Point2d(0, 1), Point2d(10, 1));

    EXPECT_TRUE(std::isnan(point.getX()));
    EXPECT_TRUE(std::isnan(point.getY()));
}

// ---------------------------------------------------------
// isCrossingAntiMeridian
// ---------------------------------------------------------

TEST(GeometryHelperAntiMeridian, regularShapeDoesNotCross) {
    EXPECT_FALSE(GeometryHelper::isCrossingAntiMeridian(rectangle(200, 200)));
}

TEST(GeometryHelperAntiMeridian, shapeAroundPrimeMeridianDoesNotCross) {
    const std::vector<Coordinate> shape = {
        {.longitude = -1, .latitude = 51},
        {.longitude = 1, .latitude = 51},
        {.longitude = 1, .latitude = 52},
        {.longitude = -1, .latitude = 52},
    };
    EXPECT_FALSE(GeometryHelper::isCrossingAntiMeridian(shape));
}

TEST(GeometryHelperAntiMeridian, shapeAroundAntiMeridianCrosses) {
    const std::vector<Coordinate> shape = {
        {.longitude = 179, .latitude = -1},
        {.longitude = -179, .latitude = -1},
        {.longitude = -179, .latitude = 1},
        {.longitude = 179, .latitude = 1},
    };
    EXPECT_TRUE(GeometryHelper::isCrossingAntiMeridian(shape));
}

TEST(GeometryHelperAntiMeridian, shapeCloseToAntiMeridianOnOneSideDoesNotCross) {
    const std::vector<Coordinate> shape = {
        {.longitude = 175, .latitude = -1},
        {.longitude = 179.9f, .latitude = -1},
        {.longitude = 179.9f, .latitude = 1},
        {.longitude = 175, .latitude = 1},
    };
    EXPECT_FALSE(GeometryHelper::isCrossingAntiMeridian(shape));
}
