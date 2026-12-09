// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "raf/ReaderImpl.h"
#include "raf/RegionAffiliationBinaryStreamReader.h"
#include "raf/RegionAffiliationStreamReaderStatus.h"
#include "raf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace raf {

class RegionAffiliationBinaryStreamReaderImpl : public ReaderImpl<RegionAffiliationBinaryStreamReader>,
                                                private RegionAffiliationStreamReaderStatus {
public:
    RegionAffiliationBinaryStreamReaderImpl(BoundedIOStream* stream_, MemoryResource* memRes_);

    void read() override;

private:
    void readOpenStream();

private:
    trio::FailurePreservingStreamWrapper stream;
};

}  // namespace raf
