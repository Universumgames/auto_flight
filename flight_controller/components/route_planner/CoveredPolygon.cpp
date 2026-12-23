//
// Created by Tom Arlt on 23.12.26.
//

#include "CoveredPolygon.hpp"

#include "geo_helper.hpp"
#include "clipper2/clipper.h"

float CoveredPolygon::addCoveredQuad(const CoveredQuadrilateral& quad) {
    auto quadPath = convertToClipperPaths(quad.areaPoints);
    for (auto& p : quadPath)                       // same winding for all inputs
        if (!IsPositive(p)) std::ranges::reverse(p);
    //auto quadArea = Clipper2Lib::Area(quadPath);
    const auto polygonAreaBefore = area();
    const auto rawNew = Clipper2Lib::Union(polygon, quadPath, Clipper2Lib::FillRule::NonZero, 6);
    polygon = Clipper2Lib::SimplifyPaths(rawNew, metersToLatitudeDegree(0.5)); // remove small artifacts
    const auto polygonAreaAfter = area();
    return polygonAreaAfter - polygonAreaBefore;
}

float CoveredPolygon::area() const {
    return Clipper2Lib::Area(polygon);
}

std::vector<Coordinate> CoveredPolygon::getOuterShape() const {
    // Clipper2 boolean ops return outer contours with positive orientation and holes with negative orientation.
    // If the covered area is split into disjoint pieces, return the largest outer contour.
    const Clipper2Lib::PathD* largestOuter = nullptr;
    double largestArea = 0.0;
    for (const auto& path : polygon) {
        const double pathArea = Clipper2Lib::Area(path);
        if (pathArea > largestArea) {
            largestArea = pathArea;
            largestOuter = &path;
        }
    }
    if (largestOuter == nullptr) {
        return {};
    }
    return convertFromClipperPath(*largestOuter);
}

std::vector<std::vector<Coordinate>> CoveredPolygon::getHoles() const {
    std::vector<std::vector<Coordinate>> holes;
    for (const auto& path : polygon) {
        if (!Clipper2Lib::IsPositive(path)) {
            holes.push_back(convertFromClipperPath(path));
        }
    }
    return holes;
}

float CoveredPolygon::getHolesArea() const {
    float totalArea = 0.0f;
    for (const auto& path : polygon) {
        if (!Clipper2Lib::IsPositive(path)) {
            // holes have negative orientation, so their signed area is negative
            totalArea += static_cast<float>(-Clipper2Lib::Area(path));
        }
    }
    return totalArea;
}


Clipper2Lib::PathsD CoveredPolygon::convertToClipperPaths(const std::vector<Coordinate>& shape) {
    Clipper2Lib::PathD path;
    for (const auto& [longitude, latitude] : shape) {
        path.emplace_back(longitude, latitude);
    }
    return {path};
}

std::vector<Coordinate> CoveredPolygon::convertFromClipperPath(const Clipper2Lib::PathD& path) {
    std::vector<Coordinate> shape;
    for (const auto& point : path) {
        shape.push_back({.longitude = static_cast<float>(point.x), .latitude = static_cast<float>(point.y)});
    }
    return shape;
}
