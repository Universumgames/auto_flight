#pragma once
#include "IRoutePlanner.hpp"

class BoustrophedonRoutePlanner : public IRoutePlanner {
public:
    ~BoustrophedonRoutePlanner() override = default;
    using IRoutePlanner::planRoute;
    /// no-fly zones are ignored by this simple planner
    std::vector<Waypoint> planRoute(const std::vector<Coordinate>& shape, const std::vector<NoFlyZone>& noFlyZones,
                                    const RouteSettings& settings, const CameraInfo& cameraInfo) override;
    [[nodiscard]] RouteAlgorithm getImplementedAlgorithm() const override {
        return RouteAlgorithm::BOUSTROPHEDON;
    }

    [[nodiscard]] bool supportsAlgorithm(RouteAlgorithm algorithm) const override {
        return algorithm == RouteAlgorithm::BOUSTROPHEDON || algorithm == RouteAlgorithm::BASIC;
    }

    [[nodiscard]] std::vector<RouteAlgorithmFeature> getImplementedFeatures() const override {
        return {RouteAlgorithmFeature::CUSTOM_ORIENTATION};
    }

public:
    /**
     * Get lines that cover shape
     * horizontal lines parallel to equator
     * treats shape as rectangle
     * @param shape coordinate array to define closed shape
     * @param settings route settings to use, including overlap percentage
     * @return list of lines that cover the shape, each line is defined by two coordinates (start and end)
     */
    static std::vector<std::pair<Coordinate, Coordinate>> generateSimpleSweepLines(const std::vector<Coordinate>& shape, const RouteSettings& settings);

    /**
     * Get lines that cover shape
     * horizontal lines parallel to equator
     * @param shape coordinate array to define closed shape
     * @param settings route settings to use, including overlap percentage
     * @return list of lines that cover the shape, each line is defined by start and end point
     */
    static std::vector<std::pair<Coordinate, Coordinate>> generateContainedSimpleSweepLines(const std::vector<Coordinate>& shape, const RouteSettings& settings);

    static std::vector<Waypoint> generateSimpleSweepPath(const std::vector<Coordinate>& shape, const RouteSettings& settings);

};