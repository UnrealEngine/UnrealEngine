// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/ReaderImpl.h"
#include "rdf/RigDefinitionJSONStreamReader.h"
#include "rdf/RigDefinitionStreamReaderStatus.h"
#include "rdf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace rdf {

class RigDefinitionJSONStreamReaderImpl : public ReaderImpl<RigDefinitionJSONStreamReader>, RigDefinitionStreamReaderStatus {
public:
    RigDefinitionJSONStreamReaderImpl(BoundedIOStream* stream_, const Configuration& config_, MemoryResource* memRes_);

    void read() override;
    void validate() const override;

private:
    void readOpenStream();

private:
    trio::FailurePreservingStreamWrapper stream;
    Configuration config;
};

}  // namespace rdf
