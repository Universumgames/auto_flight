#pragma once

#include "types.hpp"
#include "clipper2/clipper.core.h"

class CoveredPolygon {
    Clipper2Lib::PathsD polygon;

public:

    /**
     * Adds a quadrilateral to the covered polygon. The quadrilateral is defined by its four corner points.
     * @param quad The quadrilateral to add to the covered polygon.
     * @return The area added to the covered polygon by the quadrilateral.
     */
    float addCoveredQuad(const CoveredQuadrilateral& quad);

    [[nodiscard]] float area() const;

    [[nodiscard]] std::vector<Coordinate> getOuterShape() const;

    [[nodiscard]] std::vector<std::vector<Coordinate>> getHoles() const;

    [[nodiscard]] float getHolesArea() const;

#ifdef DEBUG
    [[nodiscard]] const Clipper2Lib::PathsD& getClipperPolygon() const {
        return polygon;
    }
#endif

private:
    static Clipper2Lib::PathsD convertToClipperPaths(const std::vector<Coordinate>& shape);

    static std::vector<Coordinate> convertFromClipperPath(const Clipper2Lib::PathD& path);

};
