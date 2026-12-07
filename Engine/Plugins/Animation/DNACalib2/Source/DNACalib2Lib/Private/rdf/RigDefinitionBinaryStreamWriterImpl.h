// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/RigDefinitionBinaryStreamWriter.h"
#include "rdf/RigDefinitionStreamWriterStatus.h"
#include "rdf/WriterImpl.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace rdf {

class RigDefinitionBinaryStreamWriterImpl : public WriterImpl<RigDefinitionBinaryStreamWriter>,
                                            private RigDefinitionStreamWriterStatus {
public:
    RigDefinitionBinaryStreamWriterImpl(BoundedIOStream* stream_, MemoryResource* memRes_);

    void write() override;

private:
    trio::FailurePreservingStreamWrapper stream;
};

}  // namespace rdf
