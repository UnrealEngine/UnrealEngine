// Copyright Epic Games, Inc. All Rights Reserved.

#include "dna3/version/VersionInfo.h"

#include "dna3/version/Version.h"

#include <cstring>

namespace dna3 {

StringView versionString() {
    return {DNA3_VERSION_STRING, std::strlen(DNA3_VERSION_STRING)};
}

}  // namespace dna3
