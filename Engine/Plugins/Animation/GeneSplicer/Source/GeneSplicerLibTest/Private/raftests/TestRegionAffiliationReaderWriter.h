// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "raftests/Defs.h"

#include "raf/RegionAffiliationBinaryStreamReaderImpl.h"
#include "raf/RegionAffiliationBinaryStreamWriterImpl.h"
#include "raf/RegionAffiliationJSONStreamReaderImpl.h"
#include "raf/RegionAffiliationJSONStreamWriterImpl.h"

#include <pma/ScopedPtr.h>
#include <trio/streams/FileStream.h>
#include <trio/streams/MemoryStream.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstdio>
#include <fstream>
#include <tuple>
#include <type_traits>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

inline const char* TestFileName() {
    return "RAF_Test_FileName.raf";
}

inline std::vector<char> FileBytes(const char* path) {
    std::ifstream file{path, std::ios_base::binary | std::ios_base::ate};
    std::vector<char> bytes(file.is_open() ? static_cast<std::size_t>(file.tellg()) : 0ul);
    file.seekg(0);
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return bytes;
}

inline std::vector<char> StreamBytes(trio::BoundedIOStream* source) {
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    std::vector<char> bytes(static_cast<std::size_t>(source->size()));
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    source->seek(0ul);
    source->read(bytes.data(), bytes.size());
    return bytes;
}

template<typename TReaderWriterPair>
class RegionAffiliationReaderWriterTest : public ::testing::Test {
protected:
    using TStreamReaderImpl = typename std::tuple_element<0, TReaderWriterPair>::type;
    using TStreamWriterImpl = typename std::tuple_element<1, TReaderWriterPair>::type;
    using TStreamReader = typename TStreamReaderImpl::ReaderInterface;
    using TStreamWriter = typename TStreamWriterImpl::WriterInterface;

protected:
    void SetUp() override {
        std::remove(TestFileName());
        stream = pma::makeScoped<trio::MemoryStream>();
        reader = pma::makeScoped<TStreamReader>(stream.get());
        writer = pma::makeScoped<TStreamWriter>(stream.get());
    }

    void TearDown() override {
        std::remove(TestFileName());
    }

protected:
    pma::ScopedPtr<trio::MemoryStream> stream;
    pma::ScopedPtr<TStreamReader> reader;
    pma::ScopedPtr<TStreamWriter> writer;
};
