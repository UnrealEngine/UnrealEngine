// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef TRIO_WINDOWS_FILE_MAPPING_AVAILABLE

    #include "trio/streams/MemoryMappedFileStream.h"
    #include "trio/types/Aliases.h"
    #include "trio/utils/NativeString.h"
    #include "trio/utils/PlatformWindows.h"

    #include <pma/TypeDefs.h>

    #include <cstddef>
    #include <cstdint>

namespace trio {

class MemoryMappedFileStreamWindows : public MemoryMappedFileStream {
public:
    MemoryMappedFileStreamWindows(const char* path_, AccessMode accessMode_, MemoryResource* memRes_);
    ~MemoryMappedFileStreamWindows();

    MemoryMappedFileStreamWindows(const MemoryMappedFileStreamWindows&) = delete;
    MemoryMappedFileStreamWindows& operator=(const MemoryMappedFileStreamWindows&) = delete;

    MemoryMappedFileStreamWindows(MemoryMappedFileStreamWindows&&) = delete;
    MemoryMappedFileStreamWindows& operator=(MemoryMappedFileStreamWindows&&) = delete;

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
    void openFile();
    void closeFile();
    void mapFile(std::uint64_t offset, std::uint64_t size);
    void unmapFile();
    Result resizeFile(std::uint64_t size);

private:
    NativeString filePath;
    AccessMode fileAccessMode;
    MemoryResource* memRes;
    HANDLE file;
    HANDLE mapping;
    LPVOID mapped;
    std::uint64_t position;
    std::uint64_t fileSize;
    std::uint64_t viewOffset;
    std::size_t viewSize;
    bool dirty;
};

}  // namespace trio

#endif  // TRIO_WINDOWS_FILE_MAPPING_AVAILABLE
