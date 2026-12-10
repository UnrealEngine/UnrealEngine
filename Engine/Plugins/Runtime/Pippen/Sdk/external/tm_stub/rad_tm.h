// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Telemetry stub shim for platforms without a rad_tm library drop (Android).
//
// The pippen sources #include "rad_tm.h" unconditionally. On Windows that
// resolves to the real header in ${TM_INCLUDE_DIR} and links against
// rad_tm_win64.lib. On Android there is no rad_tm library, so CMake places
// THIS directory ahead of ${TM_INCLUDE_DIR} on the include path; this
// forwarding header swaps in rad_tm_stub.h (same include guard, ships next
// to the real header), whose tm* macros expand to nothing -- no telemetry,
// no library dependency, no call-site changes.
//
// If a rad_tm Android drop ever appears, delete this directory from the
// Android include path in CMakeLists.txt and link the library instead.

#include "rad_tm_stub.h"
