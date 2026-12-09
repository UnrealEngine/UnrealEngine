// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdf/version/VersionInfo.h"

#include "rdf/version/Version.h"

#include <cstring>

namespace rdf {

namespace {

constexpr int majorVersion = RDF_MAJOR_VERSION;
constexpr int minorVersion = RDF_MINOR_VERSION;
constexpr int patchVersion = RDF_PATCH_VERSION;
constexpr const char* versionString = RDF_VERSION_STRING;

}  // namespace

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

}  // namespace rdf
