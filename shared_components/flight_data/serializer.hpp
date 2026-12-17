#pragma once
#include <iosfwd>

#include "types.hpp"

void simpleSerialize(const std::vector<Coordinate>& route, std::ostream& os);
