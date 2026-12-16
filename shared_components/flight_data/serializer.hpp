#pragma once
#include <iosfwd>

#include "../flight_com/types.hpp"

void simpleSerialize(const std::vector<Coordinate>& route, std::ostream& os);
