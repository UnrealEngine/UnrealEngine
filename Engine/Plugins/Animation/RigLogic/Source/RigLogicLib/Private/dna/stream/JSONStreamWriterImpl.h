// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// *INDENT-OFF*
#ifdef DNA_BUILD_WITH_JSON_SUPPORT

    #include "dna/DNA.h"
    #include "dna/JSONStreamWriter.h"
    #include "dna/WriterImpl.h"
    #include "dna/stream/StreamStatusProvider.h"

    #include <trio/utils/FailurePreservingStreamWrapper.h>

    #include <cstdint>

namespace dna {

class BinaryStreamReader;
class JSONStreamReader;

class JSONStreamWriterImpl : public WriterImpl<JSONStreamWriter>, private StreamStatusProvider {
public:
    JSONStreamWriterImpl(BoundedIOStream* stream_, std::uint32_t indentWidth, MemoryResource* memRes_);

    void write() override;

    using JSONStreamWriter::setFrom;
    void setFrom(const BinaryStreamReader* source, DataLayer layer, UnknownLayerPolicy policy, MemoryResource* memRes_) override;
    void setFrom(const JSONStreamReader* source, DataLayer layer, UnknownLayerPolicy policy, MemoryResource* memRes_) override;

private:
    trio::FailurePreservingStreamWrapper stream;
    std::uint32_t indentWidth;
};

}  // namespace dna

#endif  // DNA_BUILD_WITH_JSON_SUPPORT
// *INDENT-ON*
