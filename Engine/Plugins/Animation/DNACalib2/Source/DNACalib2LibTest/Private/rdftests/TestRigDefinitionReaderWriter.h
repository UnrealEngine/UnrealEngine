// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdftests/Defs.h"

#include "rdf/RigDefinitionBinaryStreamReaderImpl.h"
#include "rdf/RigDefinitionBinaryStreamWriterImpl.h"
#include "rdf/RigDefinitionJSONStreamReaderImpl.h"
#include "rdf/RigDefinitionJSONStreamWriterImpl.h"

#include <pma/ScopedPtr.h>
#include <trio/streams/MemoryStream.h>

#include <tuple>
#include <type_traits>

template<typename TReaderWriterPair>
class RigDefinitionReaderWriterTest : public ::testing::Test {
protected:
    using TStreamReaderImpl = typename std::tuple_element<0, TReaderWriterPair>::type;
    using TStreamWriterImpl = typename std::tuple_element<1, TReaderWriterPair>::type;
    using TStreamReader = typename TStreamReaderImpl::ReaderInterface;
    using TStreamWriter = typename TStreamWriterImpl::WriterInterface;

protected:
    void SetUp() override {
        stream = pma::makeScoped<trio::MemoryStream>();
        reader = pma::makeScoped<TStreamReader>(stream.get());
        writer = pma::makeScoped<TStreamWriter>(stream.get());
    }

protected:
    pma::ScopedPtr<trio::MemoryStream> stream;
    pma::ScopedPtr<TStreamReader> reader;
    pma::ScopedPtr<TStreamWriter> writer;
};
