// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "riglogic5/modules/joints/twistswing/TwistSwingLocalJacobian.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingComputeModule.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingComputeUnit.h"
#include "riglogic5/riglogic/Configuration.h"
#include "riglogic5/riglogic/RigInstance.h"
#include "riglogic5/types/AddressSpace.h"

#include <cstdint>

namespace rl5 {

TwistSwingLocalJacobian::TwistSwingLocalJacobian(const twistswing::JacobianKernels& kernels_, MemoryResource* memRes) :
    LocalJacobian{memRes},
    kernels(kernels_) {
}

TwistSwingLocalJacobian::~TwistSwingLocalJacobian() = default;

namespace {

// Whether two of the chunk's entries write one output, DNA3's TwistSwingOutputDuplicate: its place among the step's
// writes is then not every entry's own.
template<class TUnit>
bool writesAnOutputTwice(const TUnit& unit, const TwistSwingChunk& chunk, const LocalJacobian& out) {
    const TwistSwingEntry* entries = unit.entries.data() + chunk.entriesFirst;
    std::uint32_t place = 0u;
    for (std::uint32_t e = 0u; e < chunk.numEntries; ++e) {
        const TwistSwingEntry& entry = entries[e];
        for (std::uint32_t i = 0u; i < entry.numOutputs; ++i) {
            if (out.row(AddressSpace::Transform, unit.slots[entry.outputSlots + i * unit.rotationSpan]) != place) {
                return true;
            }
            place += unit.rotationSpan;
        }
    }
    return false;
}

// Whether an entry of the chunk reads a driver the chunk writes: another entry's output, DNA3's
// TwistSwingDependencyChain, or its own.
template<class TUnit>
bool readsADriverItWrites(const TUnit& unit, const TwistSwingChunk& chunk, const LocalJacobian& out) {
    const TwistSwingEntry* entries = unit.entries.data() + chunk.entriesFirst;
    for (std::uint32_t e = 0u; e < chunk.numEntries; ++e) {
        if (out.row(AddressSpace::Transform, unit.slots[entries[e].driverSlots]) != ~std::uint32_t{0u}) {
            return true;
        }
    }
    return false;
}

Result differentiateChunk(const twistswing::JacobianKernels& kernels,
                          const TwistComputeUnit& unit,
                          const TwistSwingChunk& chunk,
                          const float* transforms,
                          Lane stride,
                          Lane lane,
                          LocalJacobian* out) {
    return kernels.twist(unit, chunk, transforms, stride, lane, out);
}

Result differentiateChunk(const twistswing::JacobianKernels& kernels,
                          const SwingComputeUnit& unit,
                          const TwistSwingChunk& chunk,
                          const float* transforms,
                          Lane stride,
                          Lane lane,
                          LocalJacobian* out) {
    return kernels.swing(unit, chunk, transforms, stride, lane, out);
}

// The driver is read as the lane holds it: the plan runs the chunk after every other step writing it.
template<class TUnit>
Result
differentiateUnit(const RigInstance& instance, const ComputeUnit* unit, std::uint32_t chunk, Lane lane, LocalJacobian* out) {
    const auto& compiled = *static_cast<const TUnit*>(unit);
    // A Prepare chunk writes no slot.
    if ((chunk == 0u) || (chunk >= compiled.numChunks())) {
        return Status::Ok;
    }
    const TwistSwingChunk entries = compiled.entriesOf(chunk, chunk + 1u);
    // An entry reading a driver the chunk writes took it ahead of that write, a value the lane no longer holds, or
    // after it, where the rows the chunk found on the driver hold nothing of the write: refused under either output.
    if (readsADriverItWrites(compiled, entries, *out)) {
        return Status::NotDifferentiable;
    }
    // A quad two entries write holds the product of their rotations, which the rows of neither are and the chunk does
    // not compose: the request is refused, where an Euler rig's angles add.
    if ((compiled.rotationType != RotationType::EulerAngles) && writesAnOutputTwice(compiled, entries, *out)) {
        return Status::NotDifferentiable;
    }
    return differentiateChunk(static_cast<const TwistSwingLocalJacobian*>(out)->kernels,
                              compiled,
                              entries,
                              instance.values(AddressSpace::Transform).data(),
                              instance.laneStride(),
                              lane,
                              out);
}

}  // namespace

template<>
Result TwistSwingComputeModule<TwistComputeUnit>::differentiate(const RigInstance& instance,
                                                                const ComputeUnit* unit,
                                                                const ComputeState* /*unused*/,
                                                                std::uint32_t chunk,
                                                                Lane lane,
                                                                LocalJacobian* out) const {
    return differentiateUnit<TwistComputeUnit>(instance, unit, chunk, lane, out);
}

template<>
Result TwistSwingComputeModule<SwingComputeUnit>::differentiate(const RigInstance& instance,
                                                                const ComputeUnit* unit,
                                                                const ComputeState* /*unused*/,
                                                                std::uint32_t chunk,
                                                                Lane lane,
                                                                LocalJacobian* out) const {
    return differentiateUnit<SwingComputeUnit>(instance, unit, chunk, lane, out);
}

}  // namespace rl5
