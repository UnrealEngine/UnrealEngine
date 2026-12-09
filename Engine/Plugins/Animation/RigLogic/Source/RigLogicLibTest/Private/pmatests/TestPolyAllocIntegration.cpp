// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pmatests/Defs.h"

#include "pma/TypeDefs.h"

#include <tuple>
#include <utility>

TEST(PolyAllocIntegrationTest, InstantiateTypes) {
    pma::String<char> str;
    pma::Vector<int> vec;
    pma::Matrix<int> mat;
#ifndef PMA_OLD_CLANG_NEW_LIBSTDCPP
    pma::Set<int> set;
    pma::Map<int, int> map;
#endif  // PMA_OLD_CLANG_NEW_LIBSTDCPP
    pma::UnorderedSet<int> uset;
    pma::UnorderedMap<int, int> umap;
    ASSERT_TRUE(true);
}

TEST(PolyAllocIntegrationTest, StringKeysHashInUnorderedContainers) {
    const pma::String<char> key{"key"};
    pma::UnorderedMap<pma::String<char>, int> umap;
    umap[key] = 1;
    ASSERT_EQ(umap.at(key), 1);

    pma::UnorderedSet<pma::String<char>> uset;
    uset.insert(pma::String<char>{"key"});
    ASSERT_EQ(uset.count(pma::String<char>{"key"}), 1ul);

    const std::hash<pma::String<char>> hasher;
    ASSERT_EQ(hasher(pma::String<char>{"abc"}), hasher(pma::String<char>{"abc"}));
    ASSERT_NE(hasher(pma::String<char>{"abc"}), hasher(pma::String<char>{"abd"}));
}

TEST(PolyAllocIntegrationTest, PairsAreConstructedFromLvalues) {
    const int key = 1;
    const int value = 2;

    pma::UnorderedMap<int, int> umap;
    ASSERT_TRUE(umap.emplace(key, value).second);
    umap[key] = 3;
    const std::pair<const int, int> entry{4, 5};
    ASSERT_TRUE(umap.insert(entry).second);
    ASSERT_EQ(umap.at(key), 3);
    ASSERT_EQ(umap.at(4), 5);
}

#ifndef PMA_OLD_CLANG_NEW_LIBSTDCPP
TEST(PolyAllocIntegrationTest, OrderedMapPairsAreConstructedFromLvalues) {
    const int key = 1;
    const int value = 2;
    const std::pair<const int, int> entry{4, 5};
    pma::Map<int, int> map;
    ASSERT_TRUE(map.emplace(key, value).second);
    map[key] = 3;
    ASSERT_TRUE(map.insert(entry).second);
    ASSERT_EQ(map.at(key), 3);
    ASSERT_EQ(map.at(4), 5);
}
#endif  // PMA_OLD_CLANG_NEW_LIBSTDCPP

TEST(PolyAllocIntegrationTest, PairsAreConstructedPiecewiseFromCopyableTuples) {
    const int key = 1;
    const int value = 2;
    pma::UnorderedMap<int, std::pair<int, int>> umap;
    umap.emplace(std::piecewise_construct, std::forward_as_tuple(key), std::forward_as_tuple(value, value));
    umap.emplace(std::piecewise_construct, std::make_tuple(3), std::make_tuple(4, 5));
    ASSERT_EQ(umap.at(key).second, 2);
    ASSERT_EQ(umap.at(3).first, 4);
}

TEST(PolyAllocIntegrationTest, NestedContainerTakesTheMapsMemoryResource) {
    pma::DefaultMemoryResource memRes;
    const int key = 1;
    pma::UnorderedMap<int, pma::Vector<int>> umap(pma::PolyAllocator<std::pair<const int, pma::Vector<int>>>{&memRes});
    umap[key].push_back(2);
    ASSERT_EQ(umap.at(key).get_allocator().getMemoryResource(), &memRes);

    const int emplacedKey = 3;
    const pma::Vector<int> values;
    ASSERT_TRUE(umap.emplace(emplacedKey, values).second);
    ASSERT_EQ(umap.at(emplacedKey).get_allocator().getMemoryResource(), &memRes);
}

TEST(PolyAllocIntegrationTest, NestedElementsTakeTheVectorsMemoryResource) {
    pma::DefaultMemoryResource memRes;
    pma::Matrix<int> matrix(pma::PolyAllocator<pma::Vector<int>>{&memRes});
    matrix.resize(2u);
    matrix.emplace_back();
    ASSERT_EQ(matrix[0].get_allocator().getMemoryResource(), &memRes);
    ASSERT_EQ(matrix[2].get_allocator().getMemoryResource(), &memRes);

    const pma::String<char> text{"text"};
    pma::Vector<pma::String<char>> strings(pma::PolyAllocator<pma::String<char>>{&memRes});
    strings.push_back(text);
    ASSERT_EQ(strings[0].get_allocator().getMemoryResource(), &memRes);
}

TEST(PolyAllocIntegrationTest, AMovedValueIsAssignedThroughSubscript) {
    const int key = 1;
    pma::String<char> value{"value"};
    pma::UnorderedMap<int, pma::String<char>> umap;
    umap[key] = std::move(value);
    ASSERT_EQ(umap.at(key), pma::String<char>{"value"});
}

TEST(PolyAllocIntegrationTest, ANamedPairAndBracesAreInsertedIntoAMap) {
    const std::pair<const int, int> entry{1, 2};
    const int key = 3;
    const int value = 4;
    pma::UnorderedMap<int, int> umap;
    ASSERT_TRUE(umap.insert(entry).second);
    ASSERT_TRUE(umap.insert({key, value}).second);
    ASSERT_EQ(umap.at(1), 2);
    ASSERT_EQ(umap.at(3), 4);
}

// A standard library's own move of a map's element is a construction the
// allocator sees, by the pair or by key and value.
#ifndef PMA_OLD_CLANG_NEW_LIBSTDCPP
TEST(PolyAllocIntegrationTest, OrderedMapIsMovedAcrossMemoryResources) {
    pma::DefaultMemoryResource sourceMemRes;
    pma::DefaultMemoryResource targetMemRes;
    const int key = 1;
    const int value = 2;
    pma::Map<int, int> source(pma::PolyAllocator<std::pair<const int, int>>{&sourceMemRes});
    source.emplace(key, value);
    pma::Map<int, int> target(pma::PolyAllocator<std::pair<const int, int>>{&targetMemRes});
    target = std::move(source);
    ASSERT_EQ(target.at(key), 2);
    ASSERT_EQ(target.get_allocator().getMemoryResource(), &targetMemRes);

    const pma::Map<int, int> constructed(std::move(target), pma::PolyAllocator<std::pair<const int, int>>{&sourceMemRes});
    ASSERT_EQ(constructed.at(key), 2);
    ASSERT_EQ(constructed.get_allocator().getMemoryResource(), &sourceMemRes);
}

TEST(PolyAllocIntegrationTest, NestedContainerTakesAMovedOrderedMapsMemoryResource) {
    pma::DefaultMemoryResource sourceMemRes;
    pma::DefaultMemoryResource targetMemRes;
    const int key = 1;
    pma::Map<int, pma::Vector<int>> source(pma::PolyAllocator<std::pair<const int, pma::Vector<int>>>{&sourceMemRes});
    source[key].push_back(2);
    pma::Map<int, pma::Vector<int>> target(pma::PolyAllocator<std::pair<const int, pma::Vector<int>>>{&targetMemRes});
    target = std::move(source);
    ASSERT_EQ(target.at(key).at(0u), 2);
    ASSERT_EQ(target.at(key).get_allocator().getMemoryResource(), &targetMemRes);
}

TEST(PolyAllocIntegrationTest, VectorOfOrderedMapsGrows) {
    const int key = 1;
    const int value = 2;
    pma::Map<int, int> map;
    map.emplace(key, value);
    pma::Vector<pma::Map<int, int>> maps;
    for (int i = 0; i < 4; ++i) {
        maps.push_back(map);
    }
    ASSERT_EQ(maps.size(), 4ul);
    ASSERT_EQ(maps[0].at(key), 2);
    ASSERT_EQ(maps[3].at(key), 2);
}
#endif  // PMA_OLD_CLANG_NEW_LIBSTDCPP

TEST(PolyAllocIntegrationTest, UnorderedMapIsMovedWithinItsMemoryResource) {
    pma::DefaultMemoryResource memRes;
    const int key = 1;
    const int value = 2;
    pma::UnorderedMap<int, int> source(pma::PolyAllocator<std::pair<const int, int>>{&memRes});
    source.emplace(key, value);
    pma::UnorderedMap<int, int> target(pma::PolyAllocator<std::pair<const int, int>>{&memRes});
    target = std::move(source);
    ASSERT_EQ(target.at(key), 2);

    const pma::UnorderedMap<int, int> constructed(std::move(target), pma::PolyAllocator<std::pair<const int, int>>{&memRes});
    ASSERT_EQ(constructed.at(key), 2);
}

TEST(PolyAllocIntegrationTest, VectorOfUnorderedMapsGrows) {
    const int key = 1;
    const int value = 2;
    pma::UnorderedMap<int, int> umap;
    umap.emplace(key, value);
    pma::Vector<pma::UnorderedMap<int, int>> maps;
    for (int i = 0; i < 4; ++i) {
        maps.push_back(umap);
    }
    ASSERT_EQ(maps.size(), 4ul);
    ASSERT_EQ(maps[0].at(key), 2);
    ASSERT_EQ(maps[3].at(key), 2);
}

TEST(PolyAllocIntegrationTest, UnorderedMapIsMovedAcrossMemoryResources) {
    pma::DefaultMemoryResource sourceMemRes;
    pma::DefaultMemoryResource targetMemRes;
    const int key = 1;
    const int value = 2;
    pma::UnorderedMap<int, int> source(pma::PolyAllocator<std::pair<const int, int>>{&sourceMemRes});
    source.emplace(key, value);
    pma::UnorderedMap<int, int> target(pma::PolyAllocator<std::pair<const int, int>>{&targetMemRes});
    target = std::move(source);
    ASSERT_EQ(target.at(key), 2);
    ASSERT_EQ(target.get_allocator().getMemoryResource(), &targetMemRes);

    const pma::UnorderedMap<int, int> constructed(std::move(target),
                                                  pma::PolyAllocator<std::pair<const int, int>>{&sourceMemRes});
    ASSERT_EQ(constructed.at(key), 2);
    ASSERT_EQ(constructed.get_allocator().getMemoryResource(), &sourceMemRes);
}

TEST(PolyAllocIntegrationTest, NestedContainerTakesAMovedUnorderedMapsMemoryResource) {
    pma::DefaultMemoryResource sourceMemRes;
    pma::DefaultMemoryResource targetMemRes;
    const int key = 1;
    pma::UnorderedMap<int, pma::Vector<int>> source(pma::PolyAllocator<std::pair<const int, pma::Vector<int>>>{&sourceMemRes});
    source[key].push_back(2);
    pma::UnorderedMap<int, pma::Vector<int>> target(pma::PolyAllocator<std::pair<const int, pma::Vector<int>>>{&targetMemRes});
    target = std::move(source);
    ASSERT_EQ(target.at(key).at(0u), 2);
    ASSERT_EQ(target.at(key).get_allocator().getMemoryResource(), &targetMemRes);
}
