#include "BoustrophedonCellDecomposition.hpp"

#include "BoustrophedonRoutePlanner.hpp"
#include "geometry_helper.hpp"
#include "route_planner.hpp"
#include <algorithm>
#include <limits>

std::vector<Waypoint> BoustrophedonCellDecomposition::planRoute(const std::vector<Coordinate>& shape,
                                                                const std::vector<NoFlyZone>& noFlyZones,
                                                                const RouteSettings& settings,
                                                                const CameraInfo& /*cameraInfo*/) {
    if (shape.size() < 3) return {};

    // the cells are only guaranteed to be simple along north-south lines: a horizontal lane could cross a
    // cell boundary twice and run through a no-fly zone
    auto laneSettings = settings;
    laneSettings.laneAlignment = LaneAlignment::VERTICAL;

    auto cells = decompose(shape, noFlyZones, laneSettings);
    if (cells.empty()) return {};

    std::vector<std::pair<Coordinate, Coordinate>> sweepLines;
    for (const auto& cell : cells) {
        const auto cellShape = cell.toShape();
        const auto lines = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(cellShape, laneSettings);
        sweepLines.insert(sweepLines.end(), lines.begin(), lines.end());
    }

    if (sweepLines.empty()) return {};

    /// connect sweep line cells in a greedy way, always going to the nearest endpoint of the next line
    auto sortedSweepLines = std::vector{sweepLines.front()};
    Coordinate lastEnd = sortedSweepLines.back().second;
    sweepLines.erase(sweepLines.begin());
    while (!sweepLines.empty()) {
        // find the remaining line whose nearest endpoint is closest to the current position
        size_t closestIndex = 0;
        double closestDistance = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < sweepLines.size(); ++i) {
            const auto distance = std::min(GeometryHelper::distanceBetweenCoordinates(lastEnd, sweepLines[i].first),
                                             GeometryHelper::distanceBetweenCoordinates(lastEnd, sweepLines[i].second));
            if (distance < closestDistance) {
                closestDistance = distance;
                closestIndex = i;
            }
        }

        const auto closestLine = sweepLines[closestIndex];
        if (GeometryHelper::distanceBetweenCoordinates(lastEnd, closestLine.first) <= GeometryHelper::distanceBetweenCoordinates(lastEnd, closestLine.second)) {
            lastEnd = closestLine.second;
            sortedSweepLines.emplace_back(closestLine.first, closestLine.second);
        } else {
            lastEnd = closestLine.first;
            sortedSweepLines.emplace_back(closestLine.second, closestLine.first);
        }
        sweepLines.erase(sweepLines.begin() + static_cast<std::ptrdiff_t>(closestIndex));
    }

    // inset once, so the corner returning to the start connects the same line ends the path ends and starts at
    const auto insetLines = insetLineSegments(sortedSweepLines, laneSettings);
    if (insetLines.empty()) return {};

    auto path = connectLineSegments(insetLines, laneSettings);

    auto returnPath = generateConnectToStart(noFlyZones, laneSettings, {}, insetLines.front(), insetLines.back());
    path.insert(path.end(), returnPath.begin(), returnPath.end());

    return path;
}


std::vector<double> BoustrophedonCellDecomposition::vertexLongitudes(const std::vector<Coordinate>& shape,
                                                                     const std::vector<NoFlyZone>& noFlyZones) {
    std::vector<double> longitudes;
    for (const auto& point : shape) longitudes.push_back(point.longitude);
    for (const auto& zone : noFlyZones) {
        for (const auto& point : zone.shape) longitudes.push_back(point.longitude);
    }
    return longitudes;
}


std::vector<BoustrophedonCellDecomposition::Cell> BoustrophedonCellDecomposition::decompose(
    const std::vector<Coordinate>& shape, const std::vector<NoFlyZone>& noFlyZones, const RouteSettings& settings) {
    const auto events = eventLongitudes(shape, noFlyZones);
    if (events.size() < 2) return {};
    std::vector<Cell> finishedCells;
    std::vector<ActiveCell> currentCells;

    for (size_t i = 0; i + 1 < events.size(); ++i) {
        const double event = events[i];
        // slice between two events, as a slice through a vertex is ambiguous
        const double middle = (event + events[i + 1]) / 2.0;

        std::vector<Crossing> crossings;
        addCrossings(shape, 0, middle, crossings);
        for (size_t z = 0; z < noFlyZones.size(); ++z) {
            addCrossings(noFlyZones[z].shape, z + 1, middle, crossings);
        }
        std::ranges::sort(crossings, {}, &Crossing::latitude);

        std::vector<FreeInterval> intervals;
        std::vector<bool> inside(noFlyZones.size() + 1, false);
        bool wasFree = false;
        Crossing floor{};

        for (const auto& crossing : crossings) {
            inside[crossing.polygon] = !inside[crossing.polygon];

            const bool inAnyZone = std::find(inside.begin() + 1, inside.end(), true) != inside.end();
            const bool isFree = inside[0] && !inAnyZone;

            if (isFree && !wasFree) floor = crossing;                        // interval starts
            if (!isFree && wasFree && crossing.latitude - floor.latitude > kEps) {
                intervals.push_back({.floor = floor, .ceiling = crossing});                      // interval ends
            }
            wasFree = isFree;
        }

        // connect the cells left of the event with the free intervals right of it
        std::vector<std::vector<size_t>> cellsOf(intervals.size());
        std::vector<size_t> intervalCount(currentCells.size(), 0);
        for (size_t n = 0; n < intervals.size(); ++n) {
            for (size_t c = 0; c < currentCells.size(); ++c) {
                if (connected(currentCells[c].interval, intervals[n], event)) {
                    cellsOf[n].push_back(c);
                    ++intervalCount[c];
                }
            }
        }

        // all cells reach up to the event, whether they end there or not
        for (auto& active : currentCells) addBounds(active, event);

        std::vector<ActiveCell> nextCells;
        std::vector<bool> continued(currentCells.size(), false);
        for (size_t n = 0; n < intervals.size(); ++n) {
            if (cellsOf[n].size() == 1 && intervalCount[cellsOf[n].front()] == 1) {
                // MIDDLE: the cell continues, only its floor/ceiling edges may change
                const size_t c = cellsOf[n].front();
                continued[c] = true;
                nextCells.push_back({std::move(currentCells[c].cell), intervals[n]});
            } else {
                // start of the area, IN (a cell was split) or the cell following an OUT (cells were merged)
                nextCells.push_back({.cell = Cell{}, .interval = intervals[n]});
            }
            addBounds(nextCells.back(), event);
        }

        // cells that were split, merged or have nothing free behind them end here
        for (size_t c = 0; c < currentCells.size(); ++c) {
            if (!continued[c]) finishedCells.push_back(std::move(currentCells[c].cell));
        }
        currentCells = std::move(nextCells);
    }

    // nothing is left behind the last event, so all remaining cells end there
    for (auto& active : currentCells) {
        addBounds(active, events.back());
        finishedCells.push_back(std::move(active.cell));
    }
    return finishedCells;
}


std::vector<double> BoustrophedonCellDecomposition::eventLongitudes(const std::vector<Coordinate>& shape,
                                                                    const std::vector<NoFlyZone>& noFlyZones) {
    auto events = vertexLongitudes(shape, noFlyZones);

    // where slanted edges cross (zones overlapping each other or the shape) the floor/ceiling edge changes as well
    std::vector<Edge> edges;
    auto addEdges = [&edges](const std::vector<Coordinate>& points) {
        for (size_t i = 0; i < points.size(); ++i) {
            const Edge edge{points[i], points[(i + 1)
                % points.size()]};
            if (edge.a.longitude != edge.b.longitude) edges.push_back(edge);
        }
    };
    addEdges(shape);
    for (const auto& zone : noFlyZones) addEdges(zone.shape);

    for (size_t i = 0; i < edges.size(); ++i) {
        for (size_t j = i + 1; j < edges.size(); ++j) {
            const auto [aMin, aMax] = std::minmax({edges[i].a.longitude, edges[i].b.longitude});
            const auto [bMin, bMax] = std::minmax({edges[j].a.longitude, edges[j].b.longitude});
            const auto from = std::max(aMin, bMin);
            const auto to = std::min(aMax, bMax);
            if (from >= to) continue;
            // the edges cross if their order differs between both ends of the shared range
            const auto diffFrom = edges[i].latitudeAt(from) - edges[j].latitudeAt(from);
            const auto diffTo = edges[i].latitudeAt(to) - edges[j].latitudeAt(to);
            if (diffFrom * diffTo < 0) events.push_back(from + (to - from) * diffFrom / (diffFrom - diffTo));
        }
    }

    std::ranges::sort(events);
    const auto duplicates = std::ranges::unique(events, [](double a, double b) { return b - a <= kEps; });
    events.erase(duplicates.begin(), duplicates.end());
    return events;
}


void BoustrophedonCellDecomposition::addBounds(ActiveCell& active, double longitude) {
    auto add = [longitude](std::vector<Coordinate>& points, const Edge& edge) {
        const Coordinate point{static_cast<float>(longitude), static_cast<float>(edge.latitudeAt(longitude))};
        if (!points.empty() && points.back().longitude == point.longitude && points.back().latitude == point.latitude) {
            return;
        }
        points.push_back(point);
    };
    add(active.cell.floorEdges, active.interval.floor.edge);
    add(active.cell.ceilingEdges, active.interval.ceiling.edge);
}
