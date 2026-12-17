// Force-included into our own code by own_code_warnings.cmake.
// ESP-IDF's stdio.h wrapper (esp_libc) triggers our strict warnings but cannot be included as a
// system header, see AF_KEEP_PLAIN_INCLUDE_REGEX. Include it once here with those warnings muted.
#pragma once

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wredundant-decls"
#include <stdio.h>
#pragma GCC diagnostic pop
