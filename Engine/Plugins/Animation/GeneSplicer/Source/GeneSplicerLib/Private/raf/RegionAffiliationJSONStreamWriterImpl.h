// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "raf/RegionAffiliationJSONStreamWriter.h"
#include "raf/RegionAffiliationStreamWriterStatus.h"
#include "raf/TypeDefs.h"
#include "raf/WriterImpl.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace raf {

class RegionAffiliationJSONStreamWriterImpl : public WriterImpl<RegionAffiliationJSONStreamWriter>,
                                              private RegionAffiliationStreamWriterStatus {
public:
    RegionAffiliationJSONStreamWriterImpl(BoundedIOStream* stream_, std::uint32_t indentWidth_, MemoryResource* memRes_);

    void write() override;

private:
    trio::FailurePreservingStreamWrapper stream;
    std::uint32_t indentWidth;
};

}  // namespace raf
