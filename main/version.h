#ifndef ESP32_VERSION_H
#define ESP32_VERSION_H

#include "upstream_version.h"

/* BMD_ESP32_GIT_VERSION is set by CMakeLists.txt from `git describe` of this repository */
#ifndef BMD_ESP32_GIT_VERSION
#define BMD_ESP32_GIT_VERSION "unknown"
#endif

#define FIRMWARE_VERSION BMD_UPSTREAM_VERSION " (esp32 " BMD_ESP32_GIT_VERSION ")"

#endif /* ESP32_VERSION_H */
