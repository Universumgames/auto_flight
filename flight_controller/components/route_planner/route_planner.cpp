#include "route_planner.hpp"

#include "BoustrophedonRoutePlanner.hpp"
#include "esp_log.h"
#include "geo_helper.hpp"
#include "types.hpp"

namespace {
    /// Identifies a route (settings + coordinates), echoed back by the base station to confirm it
    size_t calculateHash(const std::vector<Waypoint>& route, const RouteSettings& settings) {
        size_t hash = settings.hash();
        for (const auto& point : route) {
            hash ^= std::hash<double>()(point.coordinate.latitude) ^ std::hash<double>()(point.coordinate.longitude);
        }
        return hash;
    }

    /// Length of the route in meters
    float calculateLength(const std::vector<Waypoint>& route) {
        float length = 0;
        for (size_t i = 1; i < route.size(); ++i) {
            length += distanceInMeters(route[i - 1].coordinate, route[i].coordinate);
        }
        return length;
    }
}

static RoutePlannerClass* route_planner;

RoutePlannerClass& RoutePlanner = RoutePlannerClass::getInstance();

RoutePlannerClass* RoutePlannerClass::getInstancePtr() {
    if (!route_planner) {
        route_planner = new RoutePlannerClass();
    }
    return route_planner;
}

RoutePlannerClass& RoutePlannerClass::getInstance() {
    return *getInstancePtr();
}

RoutePlannerClass::RoutePlannerClass() {
    implementations = {
        new BoustrophedonRoutePlanner()
    };
}

PlannedRoutePacket RoutePlannerClass::planRoute(const std::vector<Coordinate>& shape, const RouteSettings& settings) const {
    for (auto& impl : implementations) {
        if (impl->supportsAlgorithm(settings.routeAlgorithm)) {
            auto rawPath = impl->planRoute(shape, settings);
            if (rawPath.empty()) {
                ESP_LOGW("RoutePlanner", "No raw path generated for the given shape, cannot plan route");
                return {};
            }
            std::vector<Waypoint> route;
            route.reserve(rawPath.size());
            for (const auto& coordinate : rawPath) {
                route.push_back({.coordinate = coordinate, .type = WaypointType::SCAN});
            }
            const RouteMetaData metadata = {
                .settings = settings,
                .hash = calculateHash(route, settings),
                .routeType = RouteType::ENTIRE,
                .entireSize = route.size(),
                .length = calculateLength(route),
                .estimatedTime = 0 // TODO: calculate estimated time to complete route
            };
            return {0, std::move(route), settings, metadata}; // timestamp is set when sending
        }
    }
    return {};
}
