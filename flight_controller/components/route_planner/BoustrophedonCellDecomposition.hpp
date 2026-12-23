#pragma once
#include "IRoutePlanner.hpp"


class BoustrophedonCellDecomposition : public IRoutePlanner {
public:
    std::vector<Waypoint> planRoute(const std::vector<Coordinate>& shape, const std::vector<NoFlyZone>& noFlyZones,
                                    const RouteSettings& settings, const CameraInfo& cameraInfo) override;

    [[nodiscard]] RouteAlgorithm getImplementedAlgorithm() const override {
        return RouteAlgorithm::BOUSTROPHEDON_CELL_DECOMPOSITION;
    }

    [[nodiscard]] std::vector<RouteAlgorithmFeature> getImplementedFeatures() const override {
        return {RouteAlgorithmFeature::HANDLES_NO_FLY_ZONES};
    }

    [[nodiscard]] bool supportsAlgorithm(RouteAlgorithm algorithm) const override {
        return algorithm == RouteAlgorithm::BOUSTROPHEDON_CELL_DECOMPOSITION;
    }

    /// area between a floor and a ceiling polyline, both running west -> east
    struct Cell {
        std::vector<Coordinate> ceilingEdges;
        std::vector<Coordinate> floorEdges;

        /// closed polygon: floor left -> right, then ceiling right -> left
        [[nodiscard]] std::vector<Coordinate> toShape() const {
            std::vector<Coordinate> shape;
            auto add = [&shape](const Coordinate& point) {
                // where floor and ceiling meet at a tip both contain the point, consecutive duplicates break the polygon
                if (!shape.empty() && shape.back().longitude == point.longitude &&
                    shape.back().latitude == point.latitude) {
                    return;
                }
                shape.push_back(point);
            };
            for (const auto& point : floorEdges) add(point);
            for (auto it = ceilingEdges.rbegin(); it != ceilingEdges.rend(); ++it) add(*it);
            // the polygon closes itself, a last point equal to the first would be a duplicate as well
            if (shape.size() > 1 && shape.back().longitude == shape.front().longitude &&
                shape.back().latitude == shape.front().latitude) {
                shape.pop_back();
            }
            return shape;
        }

        /// westernmost longitude of the cell, where it starts
        [[nodiscard]] float startLongitude() const { return floorEdges.front().longitude; }

        /// easternmost longitude of the cell, where it ends
        [[nodiscard]] float endLongitude() const { return floorEdges.back().longitude; }
    };

    /**
     * Decompose the area minus the no-fly zones into cells, sweeping west -> east (cells suit north-south lanes).
     * Public for tests and the visualization.
     */
    std::vector<Cell> decompose(const std::vector<Coordinate>& shape, const std::vector<NoFlyZone>& noFlyZones,
                                const RouteSettings& settings);

private:
    static constexpr double kEps = 1e-9; // degrees, far below the float resolution of Coordinate

    struct Edge {
        Coordinate a, b;

        [[nodiscard]] double latitudeAt(double longitude) const {
            const double t = (longitude - a.longitude) / (double(b.longitude) - a.longitude);
            return a.latitude + t * (double(b.latitude) - a.latitude);
        }
    };

    struct Crossing {
        double latitude;
        size_t polygon;
        Edge edge;
    };

    struct FreeInterval {
        Crossing floor, ceiling;
    };

    struct ActiveCell {
        Cell cell;
        FreeInterval interval; // floor and ceiling from the previous slice
    };

    void addCrossings(const std::vector<Coordinate>& points, size_t polygon,
                  double longitude, std::vector<Crossing>& crossings) {
        for (size_t i = 0; i < points.size(); ++i) {
            const Edge edge{points[i], points[(i + 1) % points.size()]};
            if ((edge.a.longitude < longitude) == (edge.b.longitude < longitude)) continue;
            crossings.push_back({edge.latitudeAt(longitude), polygon, edge});
        }
    }

    bool connected(const FreeInterval& a, const FreeInterval& b, double event) {
        const double low  = std::max(a.floor.edge.latitudeAt(event),   b.floor.edge.latitudeAt(event));
        const double high = std::min(a.ceiling.edge.latitudeAt(event), b.ceiling.edge.latitudeAt(event));
        return high - low > kEps;
    }

    /// append the floor and ceiling position of the cell at the given longitude
    static void addBounds(ActiveCell& active, double longitude);

    /// longitudes of all vertices of the shape and the zones, unsorted and possibly with duplicates
    std::vector<double> vertexLongitudes(const std::vector<Coordinate>& shape, const std::vector<NoFlyZone>& noFlyZones);

    /// sorted, distinct longitudes at which cells can change: all vertices and all crossings of two edges
    std::vector<double> eventLongitudes(const std::vector<Coordinate>& shape, const std::vector<NoFlyZone>& noFlyZones);
};
