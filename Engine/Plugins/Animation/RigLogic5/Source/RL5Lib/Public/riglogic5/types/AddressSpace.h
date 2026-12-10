// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <iterator>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rl5 {

// A typed, addressed float array with its own dense index space; the set is closed: an extension's
// own outputs are extension controls in Control, and a new typed output is a space added here
// deliberately, never a registration. Scalar spaces hold one slot per object (per (joint,
// attribute) for Transform, per mesh region for Mask; an Intermediate object spans its width) and
// are slot-major, the layout a batched kernel streams across lanes. Block spaces hold one
// contiguous block per object and lane - a 3x4 matrix per joint for WorldTransform, the mesh's
// float3s for RestGeometry (bind-space deltas from neutral) and SkinnedGeometry - and are
// lane-major, the layout a renderer uploads per character. A layout is a property of the space kind.
// Intermediate holds what a module writes within a frame for other units and modules to read: an
// object spans its width in consecutive slots, the values its writer produces per lane (an ML
// operation its outputs), so a port, a Binding or a Stats count on it is in slots, and an object of
// width zero holds none. One chunk writes an object, storing every slot of it at every lane the chunk
// evaluates on every evaluate, and any chunk reads it through its ports after that writer: no step resets
// the slots before the writer (a lane's are zeroed when its LOD changes, like every module-written scalar
// slot), and they hold nothing a reader may use where the writer did not run.
enum class AddressSpace : std::uint8_t {
    Control,
    Transform,
    BlendShapeWeight,
    AnimatedMap,
    Mask,
    Intermediate,
    WorldTransform,
    RestGeometry,
    SkinnedGeometry
};

// The control type is the PersistentId's object kind. Raw and GUI controls are set from
// outside; the others are written by compute modules.
enum class ControlType : std::uint8_t {
    Raw,
    GUI,
    PSD,
    ML,
    RBF,
    Extension
};

// Dense position within an address space. Public only through the evaluation plan, a Binding's slots and the
// unit layouts, the backend contract; the core API addresses objects by PersistentId.
using Slot = std::uint16_t;
static constexpr Slot kInvalidSlot = static_cast<Slot>(~Slot{0});

// A view of one declared list's slots, in list order: `length()` of them, read off `table()` where the list has one, else
// the span [first, first + length()) of consecutive slots a list of them is kept as, with no table. It stands as long as
// what it is formed from; an index at or past `length()` is a defect, asserted.
class SlotList {
public:
    class Iterator {
    public:
        using iterator_category = std::random_access_iterator_tag;
        using value_type = Slot;
        using difference_type = std::ptrdiff_t;
        using pointer = const Slot*;
        using reference = Slot;

        Iterator() :
            table{nullptr},
            first{},
            index{} {
        }

        Iterator(const Slot* table_, Slot first_, std::size_t index_) :
            table{table_},
            first{first_},
            index{index_} {
        }

        Slot operator*() const {
            return (table != nullptr) ? table[index] : static_cast<Slot>(first + index);
        }

        Slot operator[](difference_type offset) const {
            return *(*this + offset);
        }

        Iterator& operator++() {
            ++index;
            return *this;
        }

        Iterator operator++(int) {
            Iterator before = *this;
            ++index;
            return before;
        }

        Iterator& operator--() {
            --index;
            return *this;
        }

        Iterator operator--(int) {
            Iterator before = *this;
            --index;
            return before;
        }

        Iterator& operator+=(difference_type offset) {
            index = static_cast<std::size_t>(static_cast<difference_type>(index) + offset);
            return *this;
        }

        Iterator& operator-=(difference_type offset) {
            index = static_cast<std::size_t>(static_cast<difference_type>(index) - offset);
            return *this;
        }

        Iterator operator+(difference_type offset) const {
            return Iterator{table, first, static_cast<std::size_t>(static_cast<difference_type>(index) + offset)};
        }

        Iterator operator-(difference_type offset) const {
            return Iterator{table, first, static_cast<std::size_t>(static_cast<difference_type>(index) - offset)};
        }

        friend Iterator operator+(difference_type offset, const Iterator& it) {
            return it + offset;
        }

        difference_type operator-(const Iterator& other) const {
            return static_cast<difference_type>(index) - static_cast<difference_type>(other.index);
        }

        // By index alone: iterators of two lists are not comparable.
        bool operator==(const Iterator& other) const {
            return index == other.index;
        }

        bool operator!=(const Iterator& other) const {
            return index != other.index;
        }

        bool operator<(const Iterator& other) const {
            return index < other.index;
        }

        bool operator>(const Iterator& other) const {
            return index > other.index;
        }

        bool operator<=(const Iterator& other) const {
            return index <= other.index;
        }

        bool operator>=(const Iterator& other) const {
            return index >= other.index;
        }

    private:
        const Slot* table;
        Slot first;
        std::size_t index;
    };

    SlotList() :
        listed{nullptr},
        first{},
        numSlots{} {
    }

    SlotList(const Slot* listed_, std::size_t numSlots_) :
        listed{listed_},
        first{},
        numSlots{numSlots_} {
    }

    // The span of `numSlots_` consecutive slots from `first_`, which ends at or below kInvalidSlot: past it a slot wraps.
    static SlotList spanOf(Slot first_, std::size_t numSlots_) {
        assert(std::size_t{first_} + numSlots_ <= std::size_t{kInvalidSlot});
        SlotList list;
        list.first = first_;
        list.numSlots = numSlots_;
        return list;
    }

    std::size_t length() const {
        return numSlots;
    }

    // The list's slots one by one, null for a span.
    const Slot* table() const {
        return listed;
    }

    Slot operator[](std::size_t index) const {
        assert(index < numSlots);
        return (listed != nullptr) ? listed[index] : static_cast<Slot>(first + index);
    }

    Iterator begin() const {
        return Iterator{listed, first, 0ul};
    }

    Iterator end() const {
        return Iterator{listed, first, numSlots};
    }

private:
    const Slot* listed;
    Slot first;
    std::size_t numSlots;
};

// One character within a RigInstance; the N characters share one slot-major array of values per space.
using Lane = std::uint32_t;

// Position of (slot, lane) in a scalar space's view: slot-major, rows of `laneStride` lanes.
constexpr std::size_t address(Slot slot, Lane lane, Lane laneStride) {
    return static_cast<std::size_t>(slot) * laneStride + lane;
}

// Advances where the rig's plans are scheduled again, whether or not slot capacity changed - a replaced
// unit invalidates the states made for it even when its slots stay - and where a slot is assigned.
// Instances, bindings and
// differentiation instances compare it to detect staleness. A same-thread detector, not a
// synchronization primitive.
using Generation = std::uint64_t;

// Where a compute module runs and where the values it writes live: an opaque id the integrator
// assigns when registering an extension backend. The library owns the CPU only.
using Backend = std::uint8_t;
static constexpr Backend kCPUBackend = 0u;

// Direction of a space's transfer between the host view and a device backend's copy of it.
enum class SyncDirection : std::uint8_t {
    HostToDevice,
    DeviceToHost
};

}  // namespace rl5
