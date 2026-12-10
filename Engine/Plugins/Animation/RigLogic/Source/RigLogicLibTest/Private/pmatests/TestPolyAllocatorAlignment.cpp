// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pmatests/Defs.h"

#include "pma/MemoryResource.h"
#include "pma/PolyAllocator.h"
#include "pma/ScopedPtr.h"
#include "pma/TypeDefs.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace {

struct Wide {
    std::uint64_t value;
};

struct alignas(32) Over {
    char bytes[32];
};

// Hands out the least aligned address that satisfies the alignment asked, alignment modulo twice the alignment, so a
// block asked below its element's alignment is misaligned for it.
class ExactAlignmentMemoryResource : public pma::MemoryResource {
public:
    struct Block {
        void* ptr;
        void* raw;
        std::size_t size;
        std::size_t alignment;
    };

    ~ExactAlignmentMemoryResource() override {
        for (const Block& block : live) {
            std::free(block.raw);
        }
    }

    void* allocate(std::size_t size, std::size_t alignment) override {
        void* raw = std::malloc(size + 3u * alignment);
        const std::uintptr_t twice = 2u * alignment;
        const std::uintptr_t base = ((reinterpret_cast<std::uintptr_t>(raw) + twice - 1u) / twice) * twice;
        void* ptr = reinterpret_cast<void*>(base + alignment);
        live.push_back(Block{ptr, raw, size, alignment});
        asked.push_back(alignment);
        return ptr;
    }

    void deallocate(void* ptr, std::size_t size, std::size_t alignment) override {
        released.push_back(Block{ptr, nullptr, size, alignment});
        for (auto it = live.begin(); it != live.end(); ++it) {
            if (it->ptr == ptr) {
                if ((it->size != size) || (it->alignment != alignment)) {
                    ++mismatchedDeallocations;
                }
                std::free(it->raw);
                live.erase(it);
                return;
            }
        }
        ++unknownDeallocations;
    }

    std::vector<Block> live;
    std::vector<std::size_t> asked;
    std::vector<Block> released;
    std::size_t mismatchedDeallocations = 0u;
    std::size_t unknownDeallocations = 0u;
};

bool isAlignedFor(const void* ptr, std::size_t alignment) {
    return (reinterpret_cast<std::uintptr_t>(ptr) % alignment) == 0u;
}

template<class TAllocator>
void expectAllocatesAlignedFor(TAllocator alloc, const ExactAlignmentMemoryResource& memRes, std::size_t expected) {
    using Traits = std::allocator_traits<TAllocator>;
    auto ptr = Traits::allocate(alloc, 3u);
    ASSERT_EQ(memRes.asked.size(), 1u);
    EXPECT_EQ(memRes.asked[0], expected);
    EXPECT_TRUE(isAlignedFor(ptr, alignof(typename Traits::value_type)));
    Traits::deallocate(alloc, ptr, 3u);
}

void expectBalanced(const ExactAlignmentMemoryResource& memRes) {
    EXPECT_TRUE(memRes.live.empty());
    EXPECT_EQ(memRes.mismatchedDeallocations, 0u);
    EXPECT_EQ(memRes.unknownDeallocations, 0u);
}

using Narrow = pma::PolyAllocator<char>;

struct Abstract {
    virtual ~Abstract() = default;
    virtual std::size_t value() const = 0;
};

struct Concrete : Abstract {
    explicit Concrete(std::size_t value_) :
        payload{value_, value_} {
    }

    std::size_t value() const override {
        return payload[0];
    }

    std::size_t payload[2];
};

}  // namespace

TEST(PolyAllocatorAlignmentTest, ARebindAsksTheAlignmentOfAWideElement) {
    ExactAlignmentMemoryResource memRes;
    expectAllocatesAlignedFor(Narrow::rebind<Wide>::other{Narrow{&memRes}}, memRes, alignof(Wide));
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, ARebindAsksTheAlignmentOfAnOveralignedElement) {
    ExactAlignmentMemoryResource memRes;
    expectAllocatesAlignedFor(Narrow::rebind<Over>::other{Narrow{&memRes}}, memRes, alignof(Over));
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, ARebindAndItsConversionBackCompareEqualAndFreeAtTheAlignmentAllocateAsked) {
    static_assert(std::is_same<Narrow::rebind<Over>::other::rebind<char>::other, Narrow>::value,
                  "a rebind and its rebind back are the allocator itself");
    ExactAlignmentMemoryResource memRes;
    const Narrow narrow{&memRes};
    Narrow::rebind<Over>::other rebound{narrow};
    Narrow::rebind<Over>::other reboundAgain{Narrow{rebound}};
    EXPECT_TRUE(narrow == rebound);
    EXPECT_TRUE(rebound == reboundAgain);
    Over* ptr = rebound.allocate(2u);
    ASSERT_EQ(memRes.asked.size(), 1u);
    EXPECT_EQ(memRes.asked[0], alignof(Over));
    reboundAgain.deallocate(ptr, 2u);
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, AllocateObjectOfAWiderElementAsksItsAlignment) {
    ExactAlignmentMemoryResource memRes;
    Narrow alloc{&memRes};
    Over* ptr = alloc.allocateObject<Over>(2u);
    ASSERT_EQ(memRes.asked.size(), 1u);
    EXPECT_EQ(memRes.asked[0], alignof(Over));
    EXPECT_TRUE(isAlignedFor(ptr, alignof(Over)));
    alloc.deallocateObject(ptr, 2u);
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, AnExplicitAlignmentIsAskedAsGiven) {
    ExactAlignmentMemoryResource memRes;
    Narrow alloc{&memRes};
    Over* ptr = alloc.allocateObject<Over>(1u, alignof(void*));
    ASSERT_EQ(memRes.asked.size(), 1u);
    EXPECT_EQ(memRes.asked[0], alignof(void*));
    alloc.deallocateObject(ptr, 1u, alignof(void*));
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, ARebindToANarrowerElementKeepsTheAllocatorsAlignment) {
    ExactAlignmentMemoryResource memRes;
    expectAllocatesAlignedFor(pma::PolyAllocator<Over>::rebind<char>::other{pma::PolyAllocator<Over>{&memRes}},
                              memRes,
                              alignof(Over));
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, AnAllocatorAlignedBelowItsElementAsksTheElementsAlignment) {
    ExactAlignmentMemoryResource memRes;
    expectAllocatesAlignedFor(pma::PolyAllocator<Over, alignof(void*)>{&memRes}, memRes, alignof(Over));
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, NewObjectAndDeleteObjectAskTheElementsAlignment) {
    ExactAlignmentMemoryResource memRes;
    pma::PolyAllocator<Over, alignof(void*)> alloc{&memRes};
    Over* object = alloc.newObject();
    ASSERT_EQ(memRes.asked.size(), 1u);
    EXPECT_EQ(memRes.asked[0], alignof(Over));
    EXPECT_TRUE(isAlignedFor(object, alignof(Over)));
    alloc.deleteObject(object);
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, ContainersAndScopedPointersPlaceTheirElementsAligned) {
    ExactAlignmentMemoryResource memRes;
    {
        const int key = 1;
        const Over value{};
        pma::Vector<Over, pma::PolyAllocator<Over, alignof(void*)>> vector{pma::PolyAllocator<Over, alignof(void*)>{&memRes}};
        vector.push_back(value);
        vector.push_back(value);
        vector.push_back(value);
        pma::List<Over, pma::PolyAllocator<Over, alignof(void*)>> list{pma::PolyAllocator<Over, alignof(void*)>{&memRes}};
        list.push_back(value);
        using MapAllocator = pma::PolyAllocator<std::pair<const int, Over>, alignof(void*)>;
        pma::UnorderedMap<int, Over, MapAllocator> map{MapAllocator{&memRes}};
        map.emplace(key, value);
        for (const Over& element : vector) {
            EXPECT_TRUE(isAlignedFor(&element, alignof(Over)));
        }
        EXPECT_TRUE(isAlignedFor(&list.front(), alignof(Over)));
        EXPECT_TRUE(isAlignedFor(&map.at(key), alignof(Over)));
        auto scoped = pma::makeScoped(pma::PolyAllocatorCreate<Over>{&memRes}, pma::PolyAllocatorDestroy<Over>{&memRes});
        EXPECT_TRUE(isAlignedFor(scoped.get(), alignof(Over)));
    }
    expectBalanced(memRes);
}

TEST(PolyAllocatorAlignmentTest, DeletingADerivedObjectThroughAnAbstractBaseAsksTheBasesSizeAndTheAllocatorsAlignment) {
    ExactAlignmentMemoryResource memRes;
    pma::PolyAllocator<Concrete> concrete{&memRes};
    Abstract* object = concrete.newObject(std::size_t{7u});
    ASSERT_EQ(memRes.asked.size(), 1u);
    EXPECT_EQ(memRes.asked[0], pma::PolyAllocator<Concrete>::getAlignment());
    EXPECT_EQ(object->value(), 7u);
    pma::PolyAllocator<Abstract> abstract{&memRes};
    abstract.deleteObject(object);
    ASSERT_EQ(memRes.released.size(), 1u);
    EXPECT_EQ(memRes.released[0].size, sizeof(Abstract));
    EXPECT_EQ(memRes.released[0].alignment, pma::PolyAllocator<Abstract>::getAlignment());
    EXPECT_EQ(memRes.mismatchedDeallocations, 1u);
    EXPECT_TRUE(memRes.live.empty());
    EXPECT_EQ(memRes.unknownDeallocations, 0u);
}
