// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/Defs.h"
#include "rdf/RigDefinitionWriter.h"
#include "rdf/types/Aliases.h"

namespace rdf {

class RDFAPI_TYPE RigDefinitionStreamWriter : public RigDefinitionWriter {
public:
    RDFAPI_MEMBER static const StatusCode IOError;

public:
    RDFAPI_MEMBER ~RigDefinitionStreamWriter() override;

    virtual void write() = 0;
};

}  // namespace rdf
