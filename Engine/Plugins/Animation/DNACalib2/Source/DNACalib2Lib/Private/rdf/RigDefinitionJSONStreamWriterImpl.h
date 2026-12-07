// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/RigDefinitionJSONStreamWriter.h"
#include "rdf/RigDefinitionStreamWriterStatus.h"
#include "rdf/WriterImpl.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace rdf {

class RigDefinitionJSONStreamWriterImpl : public WriterImpl<RigDefinitionJSONStreamWriter>, RigDefinitionStreamWriterStatus {
public:
    RigDefinitionJSONStreamWriterImpl(BoundedIOStream* stream_, std::uint32_t indentWidth_, MemoryResource* memRes_);

    void write() override;

private:
    trio::FailurePreservingStreamWrapper stream;
    std::uint32_t indentWidth;
};

}  // namespace rdf
