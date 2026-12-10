// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pmatests/Defs.h"

#include <pma/MemoryResource.h>
#include <pma/PolyAllocator.h>
#include <pma/TypeDefs.h>
#include <pma/resources/DefaultMemoryResource.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstddef>
#include <functional>
#include <list>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
    // 4503: Visual Studio 2015 truncates the decorated names of the typed suite's list of container types
    #pragma warning(disable : 4068 4503)
#endif

namespace pmatests {

namespace {

// Counts the blocks it handed out and still owns, and the blocks returned to it that it never handed out.
class CountingMemoryResource : public pma::MemoryResource {
public:
    void* allocate(std::size_t size, std::size_t alignment) override {
        void* ptr = fallback.allocate(size, alignment);
        owned.insert(ptr);
        ++allocations;
        return ptr;
    }

    void deallocate(void* ptr, std::size_t size, std::size_t alignment) override {
        if (owned.erase(ptr) == 0ul) {
            ++foreign;
        }
        fallback.deallocate(ptr, size, alignment);
    }

    std::set<void*> owned;
    std::size_t allocations{};
    std::size_t foreign{};

private:
    pma::DefaultMemoryResource fallback;
};

using Text = pma::String<char>;

// Longer than any small-string buffer, so every element owns memory of its own.
std::string textAt(int index) {
    return "element " + std::to_string(index) + " of a container on a memory resource";
}

bool servedBy(const Text& text, const pma::MemoryResource* memRes) {
    return text.get_allocator().getMemoryResource() == memRes;
}

struct TextElements {
    static std::string textOf(const Text& element) {
        return element.c_str();
    }

    static bool servedBy(const Text& element, const pma::MemoryResource* memRes) {
        return pmatests::servedBy(element, memRes);
    }

    static const void* identityOf(const Text& element) {
        return &element;
    }
};

template<class TContainer>
struct TextSequence : TextElements {
    using Container = TContainer;

    static void add(Container& container, int index) {
        container.emplace_back(textAt(index).c_str());
    }
};

template<class TContainer>
struct TextSet : TextElements {
    using Container = TContainer;

    static void add(Container& container, int index) {
        container.emplace(textAt(index).c_str());
    }
};

template<class TContainer>
struct TextMap {
    using Container = TContainer;

    static void add(Container& container, int index) {
        const Text key{("key of " + textAt(index)).c_str()};
        container[key] = textAt(index).c_str();
    }

    static std::string textOf(const typename Container::value_type& element) {
        return std::string(element.first.c_str()) + " -> " + element.second.c_str();
    }

    static bool servedBy(const typename Container::value_type& element, const pma::MemoryResource* memRes) {
        return pmatests::servedBy(element.first, memRes) && pmatests::servedBy(element.second, memRes);
    }

    static const void* identityOf(const typename Container::value_type& element) {
        return &element;
    }
};

struct Characters {
    using Container = Text;

    static void add(Container& container, int index) {
        container.append(textAt(index).c_str());
    }

    static std::string textOf(char element) {
        return std::string(1ul, element);
    }

    static bool servedBy(char /*unused*/, const pma::MemoryResource* /*unused*/) {
        return true;
    }

    // A string is free to copy its characters where a container hands its elements over
    static const void* identityOf(char /*unused*/) {
        return nullptr;
    }
};

struct Rows {
    using Container = pma::Matrix<int>;

    static void add(Container& container, int index) {
        container.emplace_back();
        container.back().assign(64ul, index);
    }

    static std::string textOf(const pma::Vector<int>& element) {
        std::string text;
        for (const int value : element) {
            text += std::to_string(value) + " ";
        }
        return text;
    }

    static bool servedBy(const pma::Vector<int>& element, const pma::MemoryResource* memRes) {
        return element.get_allocator().getMemoryResource() == memRes;
    }

    static const void* identityOf(const pma::Vector<int>& element) {
        return &element;
    }
};

using WrappedList = pma::impl::ElementWiseMove<std::list<Text, pma::PolyAllocator<Text>>>;
using WrappedUnorderedSet =
    pma::impl::ElementWiseMove<std::unordered_set<Text, std::hash<Text>, std::equal_to<Text>, pma::PolyAllocator<Text>>>;
using WrappedUnorderedMap = pma::impl::ElementWiseMove<
    std::unordered_map<Text, Text, std::hash<Text>, std::equal_to<Text>, pma::PolyAllocator<std::pair<const Text, Text>>>>;

template<class TAdapter>
class ContainerMoveTest : public ::testing::Test {
protected:
    using Container = typename TAdapter::Container;
    using Allocator = typename Container::allocator_type;

    static Container filled(CountingMemoryResource* memRes, int first, int count) {
        const Allocator alloc{memRes};
        Container container(alloc);
        for (int index = first; index < (first + count); ++index) {
            TAdapter::add(container, index);
        }
        return container;
    }

    // In the container's own order; an unordered container, which promises none, in sorted order.
    static std::vector<std::string> textsOf(const Container& container) {
        std::vector<std::string> texts;
        for (const auto& element : container) {
            texts.push_back(TAdapter::textOf(element));
        }
        sortUnordered<Container>(&texts, nullptr);
        return texts;
    }

    static std::vector<const void*> identitiesOf(const Container& container) {
        std::vector<const void*> identities;
        for (const auto& element : container) {
            identities.push_back(TAdapter::identityOf(element));
        }
        std::sort(identities.begin(), identities.end(), std::less<const void*>{});
        return identities;
    }

    // The container and every element holding memory allocate from `memRes`.
    static bool servedBy(const Container& container, const pma::MemoryResource* memRes) {
        bool served = (container.get_allocator().getMemoryResource() == memRes);
        for (const auto& element : container) {
            served = served && TAdapter::servedBy(element, memRes);
        }
        return served;
    }

    // Every block went back to the resource that handed it out.
    static void assertSettled(const CountingMemoryResource& memRes) {
        ASSERT_EQ(memRes.foreign, 0ul);
        ASSERT_TRUE(memRes.owned.empty());
    }

private:
    template<class UContainer>
    static void sortUnordered(std::vector<std::string>* texts, typename UContainer::hasher* /*unused*/) {
        std::sort(texts->begin(), texts->end());
    }

    template<class UContainer>
    static void sortUnordered(std::vector<std::string>* /*unused*/, ...) {
    }
};

using ContainerAdapters = ::testing::Types<Characters,
                                           Rows,
                                           TextSequence<pma::Vector<Text>>,
                                           TextSequence<pma::List<Text>>,
                                           TextSequence<WrappedList>,
#ifndef PMA_OLD_CLANG_NEW_LIBSTDCPP
                                           TextSet<pma::Set<Text>>,
                                           TextMap<pma::Map<Text, Text>>,
#endif  // PMA_OLD_CLANG_NEW_LIBSTDCPP
                                           TextSet<pma::UnorderedSet<Text>>,
                                           TextSet<WrappedUnorderedSet>,
                                           TextMap<pma::UnorderedMap<Text, Text>>,
                                           TextMap<WrappedUnorderedMap>>;
TYPED_TEST_SUITE(ContainerMoveTest, ContainerAdapters, );

TYPED_TEST(ContainerMoveTest, MoveAssignmentAcrossResourcesMovesEachElement) {
    CountingMemoryResource sourceMemRes;
    CountingMemoryResource targetMemRes;
    {
        auto source = TestFixture::filled(&sourceMemRes, 0, 50);
        auto target = TestFixture::filled(&targetMemRes, 100, 7);
        const auto expected = TestFixture::textsOf(source);

        target = std::move(source);
        ASSERT_EQ(TestFixture::textsOf(target), expected);
        ASSERT_TRUE(TestFixture::servedBy(target, &targetMemRes));

        // Either side stays a container of its own resource
        source = TestFixture::filled(&sourceMemRes, 200, 5);
        ASSERT_EQ(TestFixture::textsOf(source), TestFixture::textsOf(TestFixture::filled(&targetMemRes, 200, 5)));
        ASSERT_TRUE(TestFixture::servedBy(source, &sourceMemRes));
        TypeParam::add(target, 300);
        ASSERT_TRUE(TestFixture::servedBy(target, &targetMemRes));
    }
    TestFixture::assertSettled(sourceMemRes);
    TestFixture::assertSettled(targetMemRes);
}

TYPED_TEST(ContainerMoveTest, MoveConstructionWithAllocatorAcrossResourcesMovesEachElement) {
    CountingMemoryResource sourceMemRes;
    CountingMemoryResource targetMemRes;
    {
        auto source = TestFixture::filled(&sourceMemRes, 0, 50);
        const auto expected = TestFixture::textsOf(source);

        const typename TestFixture::Allocator alloc{&targetMemRes};
        typename TestFixture::Container target(std::move(source), alloc);
        ASSERT_EQ(TestFixture::textsOf(target), expected);
        ASSERT_TRUE(TestFixture::servedBy(target, &targetMemRes));

        source = TestFixture::filled(&sourceMemRes, 200, 5);
        ASSERT_EQ(TestFixture::textsOf(source), TestFixture::textsOf(TestFixture::filled(&targetMemRes, 200, 5)));
        ASSERT_TRUE(TestFixture::servedBy(source, &sourceMemRes));
        TypeParam::add(target, 300);
        ASSERT_TRUE(TestFixture::servedBy(target, &targetMemRes));
    }
    TestFixture::assertSettled(sourceMemRes);
    TestFixture::assertSettled(targetMemRes);
}

// The scoped allocator hands a vector's element the vector's resource: a container moved in is constructed with it.
TYPED_TEST(ContainerMoveTest, MoveIntoAVectorOnAnotherResourceMovesEachElement) {
    CountingMemoryResource sourceMemRes;
    CountingMemoryResource targetMemRes;
    {
        auto source = TestFixture::filled(&sourceMemRes, 0, 50);
        const auto expected = TestFixture::textsOf(source);

        const pma::PolyAllocator<typename TestFixture::Container> alloc{&targetMemRes};
        pma::Vector<typename TestFixture::Container> target(alloc);
        target.push_back(std::move(source));
        ASSERT_EQ(TestFixture::textsOf(target.back()), expected);
        ASSERT_TRUE(TestFixture::servedBy(target.back(), &targetMemRes));

        source = TestFixture::filled(&sourceMemRes, 200, 5);
        ASSERT_TRUE(TestFixture::servedBy(source, &sourceMemRes));
        TypeParam::add(target.back(), 300);
        ASSERT_TRUE(TestFixture::servedBy(target.back(), &targetMemRes));
    }
    TestFixture::assertSettled(sourceMemRes);
    TestFixture::assertSettled(targetMemRes);
}

TYPED_TEST(ContainerMoveTest, MoveAssignmentOnOneResourceTakesOverTheElements) {
    CountingMemoryResource memRes;
    {
        auto source = TestFixture::filled(&memRes, 0, 50);
        auto target = TestFixture::filled(&memRes, 100, 7);
        const auto expected = TestFixture::textsOf(source);
        const auto identities = TestFixture::identitiesOf(source);

        target = std::move(source);
        ASSERT_EQ(TestFixture::textsOf(target), expected);
        ASSERT_EQ(TestFixture::identitiesOf(target), identities);
        ASSERT_TRUE(TestFixture::servedBy(target, &memRes));
    }
    TestFixture::assertSettled(memRes);
}

TYPED_TEST(ContainerMoveTest, MoveConstructionWithAllocatorOnOneResourceTakesOverTheElements) {
    CountingMemoryResource memRes;
    {
        auto source = TestFixture::filled(&memRes, 0, 50);
        const auto expected = TestFixture::textsOf(source);
        const auto identities = TestFixture::identitiesOf(source);

        const typename TestFixture::Allocator alloc{&memRes};
        typename TestFixture::Container target(std::move(source), alloc);
        ASSERT_EQ(TestFixture::textsOf(target), expected);
        ASSERT_EQ(TestFixture::identitiesOf(target), identities);
        ASSERT_TRUE(TestFixture::servedBy(target, &memRes));
    }
    TestFixture::assertSettled(memRes);
}

TYPED_TEST(ContainerMoveTest, SwapOnOneResourceExchangesTheElements) {
    CountingMemoryResource memRes;
    {
        auto lhs = TestFixture::filled(&memRes, 0, 50);
        auto rhs = TestFixture::filled(&memRes, 100, 7);
        const auto lhsExpected = TestFixture::textsOf(rhs);
        const auto rhsExpected = TestFixture::textsOf(lhs);
        const auto lhsIdentities = TestFixture::identitiesOf(rhs);
        const auto rhsIdentities = TestFixture::identitiesOf(lhs);
        const auto allocations = memRes.allocations;

        using std::swap;
        swap(lhs, rhs);
        ASSERT_EQ(memRes.allocations, allocations);
        ASSERT_EQ(TestFixture::textsOf(lhs), lhsExpected);
        ASSERT_EQ(TestFixture::textsOf(rhs), rhsExpected);
        ASSERT_EQ(TestFixture::identitiesOf(lhs), lhsIdentities);
        ASSERT_EQ(TestFixture::identitiesOf(rhs), rhsIdentities);
        ASSERT_TRUE(TestFixture::servedBy(lhs, &memRes));
        ASSERT_TRUE(TestFixture::servedBy(rhs, &memRes));
    }
    TestFixture::assertSettled(memRes);
}

template<typename T>
std::size_t lengthOf(const pma::List<T>& container) {
    return container.size();
}

template<typename T>
std::size_t lengthOf(const pma::UnorderedSet<T>& container) {
    return container.size();
}

template<typename K, typename V>
std::size_t lengthOf(const pma::UnorderedMap<K, V>& container) {
    return container.size();
}

TEST(ElementWiseMoveTest, AliasesDeduceTheirArguments) {
    const pma::List<int> list{1, 2, 3};
    const pma::UnorderedSet<int> set{1, 2};
    const pma::UnorderedMap<int, int> map{{1, 2}};
    ASSERT_EQ(lengthOf(list), 3ul);
    ASSERT_EQ(lengthOf(set), 2ul);
    ASSERT_EQ(lengthOf(map), 1ul);
}

struct SeededHash {
    explicit SeededHash(std::size_t seed_ = 0ul) :
        seed{seed_} {
    }

    std::size_t operator()(int value) const {
        return static_cast<std::size_t>(value) + seed;
    }

    std::size_t seed;
};

struct SeededEqual {
    explicit SeededEqual(std::size_t seed_ = 0ul) :
        seed{seed_} {
    }

    bool operator()(int lhs, int rhs) const {
        return lhs == rhs;
    }

    std::size_t seed;
};

TEST(ElementWiseMoveTest, MoveAcrossResourcesKeepsTheHasherTheEqualityAndTheLoadFactor) {
    using Seeded = pma::impl::ElementWiseMove<std::unordered_set<int, SeededHash, SeededEqual, pma::PolyAllocator<int>>>;
    CountingMemoryResource sourceMemRes;
    CountingMemoryResource targetMemRes;
    {
        const pma::PolyAllocator<int> sourceAlloc{&sourceMemRes};
        Seeded source(8ul, SeededHash{3ul}, SeededEqual{5ul}, sourceAlloc);
        source.max_load_factor(0.25f);
        for (int value = 0; value < 50; ++value) {
            source.insert(value);
        }

        const pma::PolyAllocator<int> targetAlloc{&targetMemRes};
        Seeded target(8ul, SeededHash{0ul}, SeededEqual{0ul}, targetAlloc);
        target = std::move(source);
        ASSERT_EQ(target.size(), 50ul);
        ASSERT_EQ(target.count(49), 1ul);
        ASSERT_EQ(target.hash_function().seed, 3ul);
        ASSERT_EQ(target.key_eq().seed, 5ul);
        ASSERT_EQ(target.max_load_factor(), 0.25f);
        ASSERT_EQ(target.get_allocator().getMemoryResource(), &targetMemRes);

        // The source was emptied and stays a container of its own resource
        ASSERT_TRUE(source.empty());
        source.insert(1);
        ASSERT_EQ(source.count(1), 1ul);
        ASSERT_EQ(source.get_allocator().getMemoryResource(), &sourceMemRes);
    }
    ASSERT_EQ(sourceMemRes.foreign, 0ul);
    ASSERT_TRUE(sourceMemRes.owned.empty());
    ASSERT_EQ(targetMemRes.foreign, 0ul);
    ASSERT_TRUE(targetMemRes.owned.empty());
}

TEST(ElementWiseMoveTest, MoveAcrossResourcesSizesTheBucketsForTheElements) {
    using Wrapped =
        pma::impl::ElementWiseMove<std::unordered_set<int, std::hash<int>, std::equal_to<int>, pma::PolyAllocator<int>>>;
    CountingMemoryResource sourceMemRes;
    CountingMemoryResource targetMemRes;
    {
        const pma::PolyAllocator<int> sourceAlloc{&sourceMemRes};
        Wrapped source(sourceAlloc);
        source.reserve(4096ul);
        for (int value = 0; value < 3; ++value) {
            source.insert(value);
        }
        ASSERT_GE(source.bucket_count(), 4096ul);

        const pma::PolyAllocator<int> targetAlloc{&targetMemRes};
        Wrapped target(targetAlloc);
        target = std::move(source);
        ASSERT_EQ(target.size(), 3ul);
        ASSERT_LT(target.bucket_count(), 4096ul);
    }
    ASSERT_EQ(sourceMemRes.foreign, 0ul);
    ASSERT_TRUE(sourceMemRes.owned.empty());
    ASSERT_EQ(targetMemRes.foreign, 0ul);
    ASSERT_TRUE(targetMemRes.owned.empty());
}

TEST(ElementWiseMoveTest, MoveAcrossResourcesMovesValuesThatCannotBeCopied) {
    using Value = std::unique_ptr<int>;
    using Listed = pma::impl::ElementWiseMove<std::list<Value, pma::PolyAllocator<Value>>>;
    using Mapped = pma::impl::ElementWiseMove<
        std::unordered_map<int, Value, std::hash<int>, std::equal_to<int>, pma::PolyAllocator<std::pair<const int, Value>>>>;
    CountingMemoryResource sourceMemRes;
    CountingMemoryResource targetMemRes;
    {
        const pma::PolyAllocator<Value> sourceAlloc{&sourceMemRes};
        const pma::PolyAllocator<Value> targetAlloc{&targetMemRes};

        Listed listedSource(sourceAlloc);
        listedSource.emplace_back(new int{1});
        const int* listedValue = listedSource.front().get();
        Listed listedTarget(targetAlloc);
        listedTarget = std::move(listedSource);
        ASSERT_TRUE(listedSource.empty());
        ASSERT_EQ(listedTarget.size(), 1ul);
        ASSERT_EQ(listedTarget.front().get(), listedValue);

        const int key = 1;
        Mapped mappedSource(sourceAlloc);
        mappedSource[key].reset(new int{2});
        const int* mappedValue = mappedSource.at(key).get();
        Mapped mappedTarget(targetAlloc);
        mappedTarget = std::move(mappedSource);
        ASSERT_TRUE(mappedSource.empty());
        ASSERT_EQ(mappedTarget.size(), 1ul);
        ASSERT_EQ(mappedTarget.at(key).get(), mappedValue);
    }
    ASSERT_EQ(sourceMemRes.foreign, 0ul);
    ASSERT_TRUE(sourceMemRes.owned.empty());
    ASSERT_EQ(targetMemRes.foreign, 0ul);
    ASSERT_TRUE(targetMemRes.owned.empty());
}

// The container wrapped is taken by the same constructor, never by its own of that signature.
TEST(ElementWiseMoveTest, MoveConstructionFromTheContainerWrappedMovesEachElement) {
    using Plain = std::list<Text, pma::PolyAllocator<Text>>;
    CountingMemoryResource sourceMemRes;
    CountingMemoryResource targetMemRes;
    {
        const pma::PolyAllocator<Text> sourceAlloc{&sourceMemRes};
        Plain source(sourceAlloc);
        source.emplace_back(textAt(0).c_str());
        source.emplace_back(textAt(1).c_str());

        const pma::PolyAllocator<Text> targetAlloc{&targetMemRes};
        const WrappedList target(std::move(source), targetAlloc);
        ASSERT_EQ(target.size(), 2ul);
        ASSERT_EQ(std::string(target.front().c_str()), textAt(0));
        ASSERT_EQ(std::string(target.back().c_str()), textAt(1));
        ASSERT_EQ(target.get_allocator().getMemoryResource(), &targetMemRes);
        ASSERT_TRUE(servedBy(target.front(), &targetMemRes));
        ASSERT_TRUE(servedBy(target.back(), &targetMemRes));
    }
    ASSERT_EQ(sourceMemRes.foreign, 0ul);
    ASSERT_TRUE(sourceMemRes.owned.empty());
    ASSERT_EQ(targetMemRes.foreign, 0ul);
    ASSERT_TRUE(targetMemRes.owned.empty());
}

TEST(ElementWiseMoveTest, KeepsTheInterfaceOfTheContainer) {
    CountingMemoryResource memRes;
    {
        const pma::PolyAllocator<int> alloc{&memRes};
        using Wrapped = pma::impl::ElementWiseMove<std::list<int, pma::PolyAllocator<int>>>;
        const Wrapped listed({1, 2, 3}, alloc);
        const std::vector<int> values{1, 2, 3};
        const Wrapped ranged(values.begin(), values.end(), alloc);
        ASSERT_EQ(listed, ranged);

        Wrapped copied(listed);
        ASSERT_EQ(copied, listed);
        copied = {4, 5};
        ASSERT_EQ(copied.size(), 2ul);
        copied = ranged;
        ASSERT_EQ(copied, listed);

        Wrapped moved(std::move(copied));
        ASSERT_EQ(moved, listed);
        ASSERT_EQ(moved.get_allocator().getMemoryResource(), &memRes);
    }
    ASSERT_EQ(memRes.foreign, 0ul);
    ASSERT_TRUE(memRes.owned.empty());
}

}  // namespace

}  // namespace pmatests
