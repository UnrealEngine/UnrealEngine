// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna/BinaryStreamReader.h"
#include "dna/LODConstraint.h"
#include "dna/ReaderImpl.h"
#include "dna/TypeDefs.h"
#include "dna/stream/StreamStatusProvider.h"

#include <status/Provider.h>
#include <trio/utils/FailurePreservingStreamWrapper.h>

namespace dna {

class BinaryStreamReaderImpl : public ReaderImpl<BinaryStreamReader>, private StreamStatusProvider {
public:
    BinaryStreamReaderImpl(BoundedIOStream* stream_, const Configuration& config_, MemoryResource* memRes_);

    void unload(DataLayer layer) override;
    void read() override;
    bool isLODConstrained() const;

private:
    void readOpenStream();

private:
    trio::FailurePreservingStreamWrapper stream;
    Configuration config;
    // Owns the LOD selection: config.lods is a view into the caller's memory, alive at creation only
    LODConstraint lodConstraint;
    bool lodConstrained;
};

}  // namespace dna
