// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/version/VersionInfo.h"

#include "dnacalib/version/Version.h"

#include <cstdint>
#include <cstring>

namespace dnac2 {

namespace {

constexpr int majorVersion = DNAC2_MAJOR_VERSION;
constexpr int minorVersion = DNAC2_MINOR_VERSION;
constexpr int patchVersion = DNAC2_PATCH_VERSION;
constexpr const char* versionString = DNAC2_VERSION_STRING;

#ifdef DNAC2_ENABLE_FINGERPRINT
    #define DNAC2_VERBOSE_VERSION_STRING "DNACalib2 v" DNAC2_VERSION_STRING " for " DNAC2_FINGERPRINT_SIGNATURE

constexpr std::uint32_t fnv1a32(const char* const s) {
    return static_cast<std::uint32_t>(((*s ? fnv1a32(s + 1) : 2166136261u) ^ static_cast<std::uint32_t>(*s)) * 16777619ull);
}

#else
    #define DNAC2_VERBOSE_VERSION_STRING "DNACalib2 v" DNAC2_VERSION_STRING
#endif  // DNAC2_ENABLE_FINGERPRINT

constexpr const char* verboseVersionString = DNAC2_VERBOSE_VERSION_STRING;

}  // namespace

#ifdef DNAC2_ENABLE_FINGERPRINT
    #define FORCE_CONSTEXPR_EVAL(expr) (std::integral_constant<decltype(expr), expr>::value)
    #define FORCE_LINKER_KEEP(var) (static_cast<const void*>(&var))

const std::uint32_t hashprefix = 0x6A00C390;
const std::uint32_t hashvalue = FORCE_CONSTEXPR_EVAL(fnv1a32(DNAC2_VERBOSE_VERSION_STRING));
#endif  // DNAC2_ENABLE_FINGERPRINT

int VersionInfo::getMajorVersion() {
    return majorVersion;
}

int VersionInfo::getMinorVersion() {
    return minorVersion;
}

int VersionInfo::getPatchVersion() {
    return patchVersion;
}

StringView VersionInfo::getVersionString() {
    return {versionString, std::strlen(versionString)};
}

StringView VersionInfo::getVerboseVersionString() {
#ifdef DNAC2_ENABLE_FINGERPRINT
    FORCE_LINKER_KEEP(hashprefix);
    FORCE_LINKER_KEEP(hashvalue);
#endif  // DNAC2_ENABLE_FINGERPRINT
    return {verboseVersionString, std::strlen(verboseVersionString)};
}

}  // namespace dnac2
