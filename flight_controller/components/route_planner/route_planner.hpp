#pragma once
#include "homog2d.hpp"
#include "IRoutePlanner.hpp"
#include "Packets.hpp"
#include "types.hpp"

using namespace h2d;

class RoutePlannerClass {
private:
    RoutePlannerClass();
public:
    ~RoutePlannerClass() = delete;
public:
    static RoutePlannerClass *getInstancePtr();
    static RoutePlannerClass& getInstance();

public:
    /**
     * Plan a waypoint mission to cover the given shape. The shape is defined as a list of coordinates (longitude, latitude) that form a closed polygon. The returned route is a list of waypoints that the drone should follow to cover the area defined by the shape.
     * @param shape coordinate array defining shape to cover
     * @param settings the route settings to use
     * @return route of waypoints covering the given shape, including its metadata (hash, length, ...); not initialized if none could be planned
     */
    [[nodiscard]] PlannedRoutePacket planRoute(const std::vector<Coordinate>& shape, const RouteSettings& settings, const CameraInfo& cameraInfo) const {
        return planRoute(shape, {}, settings, cameraInfo);
    }

    /**
     * Same as planRoute(shape, settings), but the route avoids the given no-fly zones
     * (if the selected algorithm supports them).
     */
    [[nodiscard]] PlannedRoutePacket planRoute(const std::vector<Coordinate>& shape,
                                               const std::vector<NoFlyZone>& noFlyZones,
                                               const RouteSettings& settings,
                                               const CameraInfo& cameraInfo) const;

    /// whether an implementation for the given algorithm is registered
    [[nodiscard]] bool supportsAlgorithm(RouteAlgorithm algorithm) const;

    /**
     * Get the list of available route algorithms.
     * @return the list of available route algorithms
     */
    [[nodiscard]] AvailableRouteAlgorithmsPacket getSupportedAlgorithms() const;

private:
    std::vector<IRoutePlanner*> implementations;

};

extern RoutePlannerClass& RoutePlanner;