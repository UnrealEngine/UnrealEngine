// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trio/streams/MemoryStream.h"
#include "trio/types/Aliases.h"

#include <pma/TypeDefs.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace trio {

class MemoryStreamImpl : public MemoryStream {
public:
    MemoryStreamImpl(std::size_t initialSize, MemoryResource* memRes_);

    Result open() override;
    Result close() override;
    std::uint64_t tell() override;
    Result seek(std::uint64_t position_) override;
    std::uint64_t size() override;
    Result read(char* destination, std::size_t size) override;
    Result read(Writable* destination, std::size_t size) override;
    Result write(const char* source, std::size_t size) override;
    Result write(Readable* source, std::size_t size) override;
    const char* mappedData() override;
    std::uint64_t mappedOffset() override;
    std::size_t mappedSize() override;

    MemoryResource* getMemoryResource();

private:
    pma::Vector<char> buffer;
    std::size_t position;
    MemoryResource* memRes;
};

}  // namespace trio
