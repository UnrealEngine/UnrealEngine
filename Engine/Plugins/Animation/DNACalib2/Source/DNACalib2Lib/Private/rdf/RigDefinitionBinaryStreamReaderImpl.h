// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/ReaderImpl.h"
#include "rdf/RigDefinitionBinaryStreamReader.h"
#include "rdf/RigDefinitionStreamReaderStatus.h"
#include "rdf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace rdf {

class RigDefinitionBinaryStreamReaderImpl : public ReaderImpl<RigDefinitionBinaryStreamReader>,
                                            private RigDefinitionStreamReaderStatus {
public:
    RigDefinitionBinaryStreamReaderImpl(BoundedIOStream* stream_, const Configuration& config_, MemoryResource* memRes_);

    void read() override;
    void validate() const override;

private:
    void readOpenStream();

private:
    trio::FailurePreservingStreamWrapper stream;
    Configuration config;
};

}  // namespace rdf
