// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "triotests/Defs.h"

#include "trio/streams/FileStream.h"
#include "trio/streams/MemoryMappedFileStream.h"
#include "trio/streams/MemoryStream.h"
#include "trio/types/Status.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <ostream>
#include <type_traits>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace trio {

// Without these gtest prints a verdict as its underlying integer, and a Result not at all
inline void PrintTo(Status status, std::ostream* os) {
    *os << statusName(status);
}

inline bool operator==(const Result& lhs, const Result& rhs) {
    return (lhs.status == rhs.status) && (lhs.bytes == rhs.bytes);
}

inline void PrintTo(const Result& result, std::ostream* os) {
    *os << "{" << statusName(result.status) << ", " << result.bytes << "}";
}

}  // namespace trio

using trio::Result;
using trio::Status;

// A missing file must not read as an empty one, so it reports the largest size instead
inline std::size_t FileLength(const char* path) {
    std::ifstream file{path, std::ios_base::binary | std::ios_base::ate};
    return file.is_open() ? static_cast<std::size_t>(file.tellg()) : static_cast<std::size_t>(-1);
}

// The whole file as bytes and whether it was there at all: the byte-identity oracle for refusals that must leave the file
// as it was, where a file that went missing must not pass as an empty one
struct FileImage {
    bool present;
    std::vector<char> bytes;
};

inline bool operator==(const FileImage& lhs, const FileImage& rhs) {
    return (lhs.present == rhs.present) && (lhs.bytes == rhs.bytes);
}

inline void PrintTo(const FileImage& image, std::ostream* os) {
    *os << (image.present ? "present " : "absent ") << ::testing::PrintToString(image.bytes);
}

inline FileImage FileBytes(const char* path) {
    std::ifstream file{path, std::ios_base::binary | std::ios_base::ate};
    if (!file.is_open()) {
        return FileImage{false, {}};
    }
    FileImage image{true, std::vector<char>(static_cast<std::size_t>(file.tellg()))};
    file.seekg(0);
    file.read(image.bytes.data(), static_cast<std::streamsize>(image.bytes.size()));
    return image;
}

template<typename T>
struct StreamFactory;

template<>
struct StreamFactory<trio::FileStream> {
    using PointerType = pma::ScopedPtr<trio::FileStream, pma::FactoryDestroy<trio::FileStream>>;

    static PointerType create(const char* path, trio::AccessMode accessMode) {
        return pma::makeScoped<trio::FileStream>(path, accessMode, trio::OpenMode::Binary);
    }
};

template<>
struct StreamFactory<trio::MemoryMappedFileStream> {
    using PointerType = pma::ScopedPtr<trio::MemoryMappedFileStream, pma::FactoryDestroy<trio::MemoryMappedFileStream>>;

    static PointerType create(const char* path, trio::AccessMode accessMode) {
        return pma::makeScoped<trio::MemoryMappedFileStream>(path, accessMode);
    }
};

template<typename T>
class StreamTest : public ::testing::Test {
protected:
    using TStream = T;

protected:
    static const char* GetTestFileName() {
        return "TRiO_Test_FileName.3l";
    }

    static void CreateTestFile(const char* data = nullptr, std::streamsize size = 0u) {
        std::ofstream file{GetTestFileName()};
        if ((data != nullptr) && (size > 0u)) {
            file.write(data, size);
        }
    }

    static void CompareTestFile(const char* expected, std::streamsize size) {
        std::ifstream file{GetTestFileName()};
        std::vector<char> buffer(static_cast<std::size_t>(size));
        file.read(buffer.data(), size);
        ASSERT_EQ(file.gcount(), size);
        ASSERT_ELEMENTS_EQ(buffer, expected, static_cast<std::size_t>(size));
    }

    void SetUp() override {
        // Make sure file does not exist
        std::remove(GetTestFileName());
    }

    void TearDown() override {
        // Cleanup
        std::remove(GetTestFileName());
    }
};

using StreamTypes = ::testing::Types<trio::FileStream, trio::MemoryMappedFileStream>;
TYPED_TEST_SUITE(StreamTest, StreamTypes, );
