// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "raf/ReaderImpl.h"
#include "raf/RegionAffiliationJSONStreamReader.h"
#include "raf/RegionAffiliationStreamReaderStatus.h"
#include "raf/TypeDefs.h"

namespace raf {

class RegionAffiliationJSONStreamReaderImpl : public ReaderImpl<RegionAffiliationJSONStreamReader>,
                                              private RegionAffiliationStreamReaderStatus {
public:
    RegionAffiliationJSONStreamReaderImpl(BoundedIOStream* stream_, MemoryResource* memRes_);

    void read() override;

private:
    BoundedIOStream* stream;
};

}  // namespace raf
