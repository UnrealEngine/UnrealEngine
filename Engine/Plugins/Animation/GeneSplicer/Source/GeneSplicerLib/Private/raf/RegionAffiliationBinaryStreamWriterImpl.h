// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "raf/RegionAffiliationBinaryStreamWriter.h"
#include "raf/RegionAffiliationStreamWriterStatus.h"
#include "raf/TypeDefs.h"
#include "raf/WriterImpl.h"

namespace raf {

class RegionAffiliationBinaryStreamWriterImpl : public WriterImpl<RegionAffiliationBinaryStreamWriter>,
                                                private RegionAffiliationStreamWriterStatus {
public:
    RegionAffiliationBinaryStreamWriterImpl(BoundedIOStream* stream_, MemoryResource* memRes_);

    void write() override;

private:
    BoundedIOStream* stream;
};

}  // namespace raf
