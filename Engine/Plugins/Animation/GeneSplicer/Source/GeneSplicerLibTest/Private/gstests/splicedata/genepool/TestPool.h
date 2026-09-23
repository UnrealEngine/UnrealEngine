// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "gstests/FixtureReader.h"
#include "gstests/Fixtures.h"
#include "gstests/splicedata/MockedArchetypeReader.h"
#include "gstests/splicedata/MockedRegionAffiliationReader.h"

#include "genesplicer/splicedata/genepool/SkinWeightPool.h"
#include "genesplicer/types/Matrix.h"
#include "genesplicer/types/VariableWidthMatrix.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

class TestPool : public ::testing::Test {
protected:
    using ReaderVector = Vector<const dna::Reader*>;

protected:
    void SetUp() override {

        arch = pma::makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
        expectedReader = pma::makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::expected));
        dna0 = pma::makeScoped<FixtureReader>(static_cast<std::uint16_t>(0u));
        dna1 = pma::makeScoped<FixtureReader>(static_cast<std::uint16_t>(1u));
        readers = ReaderVector{&memRes};
        readers.push_back(dna0.get());
        readers.push_back(dna1.get());
    }

protected:
    pma::AlignedMemoryResource memRes;
    pma::ScopedPtr<FixtureReader> arch;
    pma::ScopedPtr<FixtureReader> dna0;
    pma::ScopedPtr<FixtureReader> dna1;
    pma::ScopedPtr<FixtureReader> expectedReader;

    ReaderVector readers;
    ReaderVector readerOthers;
};

// Visits every field GenePoolImpl::save hands out and replaces one of mesh 0's skin weight blocks with one that declares
// `columns` joints. rows and the stored element count stay consistent with the new width, so only the joint bound can
// tell the block apart from a real one.
struct WidenSkinBlock {
    std::uint16_t columns;
    MemoryResource* memRes;
    std::size_t blockIndex;

    template<typename... Args>
    void operator()(Args&&... args) {
        visitAll(args...);
    }

    void visitAll() {
    }

    template<typename First, typename... Rest>
    void visitAll(First&& first, Rest&&... rest) {
        visit(first);
        visitAll(rest...);
    }

    template<typename T>
    void visit(T& /*unused*/) {
    }

    void visit(SkinWeightPool& pool) {
        pool.serialize(*this);
    }

    void visit(VariableWidthMatrix<TiledMatrix2D<16u>>& weights) {
        weights[0u][blockIndex] = TiledMatrix2D<16u>{weights[0u][blockIndex].rowCount(), columns, memRes};
    }
};

// Everything written to the stream so far. Tests that tamper with a dumped pool search this for the bytes to rewrite,
// then seek the same stream to the offset they found.
inline std::vector<char> streamContents(MemoryStream* stream) {
#if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    std::vector<char> bytes(static_cast<std::size_t>(stream->size()));
#if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC diagnostic pop
#endif
    stream->seek(0u);
    if (!bytes.empty()) {
        stream->read(bytes.data(), bytes.size());
    }
    return bytes;
}

}  // namespace gs4
