// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
