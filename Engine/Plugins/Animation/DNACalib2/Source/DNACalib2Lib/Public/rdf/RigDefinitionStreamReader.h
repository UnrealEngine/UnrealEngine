// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/Defs.h"
#include "rdf/RigDefinitionReader.h"
#include "rdf/types/Aliases.h"

namespace rdf {

class RDFAPI_TYPE RigDefinitionStreamReader : public RigDefinitionReader {
public:
    RDFAPI_MEMBER static const StatusCode IOError;
    RDFAPI_MEMBER static const StatusCode SignatureMismatchError;
    RDFAPI_MEMBER static const StatusCode VersionMismatchError;
    RDFAPI_MEMBER static const StatusCode InvalidDataError;

public:
    RDFAPI_MEMBER ~RigDefinitionStreamReader() override;

    virtual void read() = 0;
};

}  // namespace rdf
