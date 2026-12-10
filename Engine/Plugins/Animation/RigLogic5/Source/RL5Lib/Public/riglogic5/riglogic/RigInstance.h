// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/Defs.h"
#include "riglogic5/types/AddressSpace.h"
#include "riglogic5/types/Aliases.h"
#include "riglogic5/types/Status.h"

#include <cstdint>
#include <limits>

namespace rl5 {

class RigLogic;
class Binding;

// Per-character state of one rig for N lanes: every address space as one `[slot][lane]` array of values.
// Lives within its rig's lifetime: setters and getters by PersistentId resolve through the rig's
// tables on each call, refusing StaleGeneration (a getter answering its default) once the rig's
// generation has moved past the instance's rebind, and its states are destroyed by the rig's
// modules; RigLogic drives it (`evaluate`, `rebind`, `reconfigure`). The Binding forms resolve nothing per call.
class RL5API_TYPE RigInstance {
private:
    explicit RigInstance(MemoryResource* memRes);

public:
    RL5API_MEMBER ~RigInstance();
    // `numThreads`, 0 taken as 1, is how many callers evaluate the instance at once, and `thread`, what a caller hands
    // `RigLogic::evaluate`, its index among them: RigLogic starts no thread. The instance holds one pool buffer per
    // thread, which every dispatch under that index works in, so a host passes the size of the pool it evaluates
    // with; the count of a LOD's steps (`EvaluationPlan::steps(lod)`) is the most that can ever run at once. Two
    // callers at once under one index write one pool buffer: a caller defect, undefined.
    RL5API_MEMBER static RigInstance* create(const RigLogic& rig,
                                             Lane numLanes = 1u,
                                             std::uint32_t numThreads = 1u,
                                             MemoryResource* memRes = nullptr);
    RL5API_MEMBER static void destroy(const RigInstance* instance);

    // The counts `create` or the last `RigLogic::reconfigure` laid the instance out for.
    RL5API_MEMBER Lane lanes() const;
    RL5API_MEMBER std::uint32_t threads() const;
    // Row length of every whole-space view: `lanes()` rounded up to whole vectors of the rig's lane
    // kernels (one tail vector where the lanes are exactly one) where the instance holds one,
    // `lanes()` itself otherwise. Lanes past `lanes()` are
    // padding: each slot's neutral value, written by no step and read by no host.
    RL5API_MEMBER Lane laneStride() const;
    RL5API_MEMBER Generation generation() const;

    // A LOD change resets the lane's module-owned slots in every scalar space to neutral at once,
    // so a host stages them through `values` after setLOD, not before; raw and GUI controls, driver
    // joints and masks keep their values, the other lanes are untouched and the lane's current LOD
    // changes nothing. `inactive()` is the LOD of a lane no step evaluates: a lane keeps every value
    // it holds on entering it and leaves it by a LOD change like any other. The lane runs the steps
    // read follow every change, so a LOD whose lanes are all inactive dispatches nothing. Lanes
    // start at LOD 0. Refused, with nothing changed: a lane at or past `lanes()` (UnknownLane), then an instance
    // behind its rig's generation (StaleGeneration), then a LOD other than `inactive()` at or past the rig's LOD
    // count (UnknownLOD).
    static constexpr std::uint32_t inactive() {
        return std::numeric_limits<std::uint32_t>::max();
    }
    RL5API_MEMBER Result setLOD(Lane lane, std::uint32_t lod);
    RL5API_MEMBER std::uint32_t lod(Lane lane) const;
    // Lane `destination` takes every value lane `source` holds in every address space, and its LOD, and `source`
    // becomes inactive: a character moved into a lane another left, so that the last lanes can go
    // (`RigLogic::reconfigure`). It allocates nothing and every view of the instance's values stays valid. The
    // same lane for both changes nothing. Refused, with nothing changed: a lane at or past `lanes()`
    // (UnknownLane), then an instance behind its rig's generation (StaleGeneration).
    RL5API_MEMBER Result setLane(Lane destination, Lane source);
    // Advances on every setLOD and setLane that changes a lane's LOD, the only changes to the lanes a step
    // evaluates, and wherever `RigLogic::rebind` or `reconfigure` lays the instance out: what a module keys a lane
    // partition kept across steps on.
    RL5API_MEMBER Generation laneGeneration() const;

    // Raw and GUI controls; a slot some module writes is refused.
    RL5API_MEMBER Result setControl(Lane lane, PersistentId control, float value);
    RL5API_MEMBER float control(Lane lane, PersistentId control) const;
    // Driver joints, as deltas from the joint's neutral: one attribute, or the four rotation
    // attributes of a quaternion-family joint at once; a joint some module writes is refused.
    RL5API_MEMBER Result setTransform(Lane lane, PersistentId joint, JointAttribute attribute, float value);
    RL5API_MEMBER Result setTransform(Lane lane, PersistentId joint, const fquat& rotation);
    RL5API_MEMBER float transform(Lane lane, PersistentId joint, JointAttribute attribute) const;
    // Mesh-region mask weights of the machine-learned modules, the Mask space; 1.0 by default.
    RL5API_MEMBER Result setMask(Lane lane, PersistentId region, float weight);
    RL5API_MEMBER float mask(Lane lane, PersistentId region) const;

    // The same controls, joint inputs and masks as the three setters above, and the outputs,
    // through a Binding: one PID set resolved once by `RigLogic::bind`, N floats per call in the
    // binding's order, no lookup per frame. `setBound` refuses a binding into a space the rig
    // writes; `bound` reads from any space. Per-element access without a call is
    // `values(addressSpace)[address(binding->slots()[i], lane, laneStride())]`.
    RL5API_MEMBER Result setBound(Lane lane, const Binding& binding, ConstArrayView<float> values);
    RL5API_MEMBER Result bound(Lane lane, const Binding& binding, ArrayView<float> values) const;

    // Whole address spaces - the backend contract and what compute modules read and write; a scalar
    // space's element (slot, lane) is at `address(slot, lane, laneStride())`; Transform values are deltas
    // from neutral. The instance holds the scalar spaces alone, Control to Intermediate: any other space
    // gives an empty view.
    RL5API_MEMBER ConstArrayView<float> values(AddressSpace addressSpace) const;
    RL5API_MEMBER ArrayView<float> values(AddressSpace addressSpace);
    // Moves one space between the host view and the device copy of the backend that writes it.
    // Host-side synchronization is explicit and nothing else: `evaluate` moves no space, so the
    // caller pushes after writing inputs (setters, `setBound` or the host view alike) and pulls
    // before reading a device-written space through the host view, and skips either when it binds
    // the device copy itself. A no-op returning Ok on the CPU backend, so callers stay
    // backend-agnostic.
    RL5API_MEMBER Result synchronize(AddressSpace addressSpace, SyncDirection direction);

private:
    friend class RigLogic;
    friend class Differentiator;
    struct Impl;
    ScopedPtr<Impl, PolyAllocatorDestroy<Impl>> pImpl;
};

}  // namespace rl5

namespace pma {

template<>
struct DefaultInstanceCreator<rl5::RigInstance> {
    using type = FactoryCreate<rl5::RigInstance>;
};

template<>
struct DefaultInstanceDestroyer<rl5::RigInstance> {
    using type = FactoryDestroy<rl5::RigInstance>;
};

}  // namespace pma
