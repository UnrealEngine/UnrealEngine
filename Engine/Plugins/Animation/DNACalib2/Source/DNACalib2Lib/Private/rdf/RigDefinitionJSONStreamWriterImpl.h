// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
