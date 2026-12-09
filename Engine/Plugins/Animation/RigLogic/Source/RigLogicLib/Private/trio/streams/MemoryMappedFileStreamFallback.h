// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if !defined(TRIO_WINDOWS_FILE_MAPPING_AVAILABLE) && !defined(TRIO_MMAP_AVAILABLE)

    #include "trio/streams/FileStream.h"
    #include "trio/streams/MemoryMappedFileStream.h"
    #include "trio/types/Aliases.h"

    #include <pma/ScopedPtr.h>
    #include <pma/TypeDefs.h>

    #include <cstddef>
    #include <cstdint>

namespace trio {

class MemoryMappedFileStreamFallback : public MemoryMappedFileStream {
public:
    MemoryMappedFileStreamFallback(const char* path_, AccessMode accessMode_, MemoryResource* memRes_);
    ~MemoryMappedFileStreamFallback();

    MemoryMappedFileStreamFallback(const MemoryMappedFileStreamFallback&) = delete;
    MemoryMappedFileStreamFallback& operator=(const MemoryMappedFileStreamFallback&) = delete;

    MemoryMappedFileStreamFallback(MemoryMappedFileStreamFallback&&) = delete;
    MemoryMappedFileStreamFallback& operator=(MemoryMappedFileStreamFallback&&) = delete;

    Result open() override;
    Result close() override;
    std::uint64_t tell() override;
    Result seek(std::uint64_t position) override;
    std::uint64_t size() override;
    Result read(char* destination, std::size_t size) override;
    Result read(Writable* destination, std::size_t size) override;
    Result write(const char* source, std::size_t size) override;
    Result write(Readable* source, std::size_t size) override;
    Result flush() override;
    Result resize(std::uint64_t size) override;
    const char* mappedData() override;
    std::uint64_t mappedOffset() override;
    std::size_t mappedSize() override;

    MemoryResource* getMemoryResource();

private:
    pma::ScopedPtr<FileStream> stream;
    MemoryResource* memRes;
};

}  // namespace trio

#endif
