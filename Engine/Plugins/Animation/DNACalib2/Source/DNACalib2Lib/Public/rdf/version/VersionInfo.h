// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

namespace rdf {

struct RDFAPI_TYPE VersionInfo {
    RDFAPI_MEMBER static int getMajorVersion();
    RDFAPI_MEMBER static int getMinorVersion();
    RDFAPI_MEMBER static int getPatchVersion();
    RDFAPI_MEMBER static StringView getVersionString();
};

}  // namespace rdf
