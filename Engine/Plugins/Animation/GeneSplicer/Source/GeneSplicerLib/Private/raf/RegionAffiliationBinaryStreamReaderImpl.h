// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "raf/ReaderImpl.h"
#include "raf/RegionAffiliationBinaryStreamReader.h"
#include "raf/RegionAffiliationStreamReaderStatus.h"
#include "raf/TypeDefs.h"

namespace raf {

class RegionAffiliationBinaryStreamReaderImpl : public ReaderImpl<RegionAffiliationBinaryStreamReader>,
                                                private RegionAffiliationStreamReaderStatus {
public:
    RegionAffiliationBinaryStreamReaderImpl(BoundedIOStream* stream_, MemoryResource* memRes_);

    void read() override;

private:
    BoundedIOStream* stream;
};

}  // namespace raf
