#include "route_planner.hpp"

#include "BoustrophedonRoutePlanner.hpp"
#include "esp_log.h"
#include "types.hpp"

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

RouteData RoutePlannerClass::planRoute(const std::vector<Coordinate>& shape, const RouteSettings& settings) const {
    for (auto& impl : implementations) {
        if (impl->supportsAlgorithm(settings.routeAlgorithm)) {
            auto rawPath = impl->planRoute(shape, settings);
            if (rawPath.empty()) {
                ESP_LOGW("RoutePlanner", "No raw path generated for the given shape, cannot plan route");
                return {};
            }
            return {
                rawPath,
                {},
                settings
            };
        }
    }
    return {};
}
