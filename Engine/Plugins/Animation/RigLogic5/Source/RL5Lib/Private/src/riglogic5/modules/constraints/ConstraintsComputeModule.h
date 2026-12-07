// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic5/riglogic/Configuration.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/system/simd/Utils.h"
#include "riglogic5/types/Aliases.h"
#include "riglogic5/types/TransformLayout.h"

#include <cstdint>

namespace rl5 {

class ConstraintsComputeUnit;

// Joint constraints, Transform to Transform, over the `transformConstraints` and `directionConstraints` tables of one
// DNA3 unit id: one ComputeUnit per id, compiled as the compilation (fragment, u) from unit u's entries alone and
// serving the LODs 0..u through a Prepare chunk and a chunk per group, each serving them all, the entries active
// there in their groups. An entry writes the attributes it lists of its constrained joint as that joint's local
// transform, replacing the slot's value (`StorePolicy::Overwrite`): DNA3 admits one writer per (joint, attribute)
// across the constraint tables, twist, swing and the ML transform scatters, and no delta block row on a written slot. Every input
// is a Transform slot read in the constrained joint's parent frame through the hierarchy, the path joints' current locals
// composed from the parent down (a driver the integrator feeds, or a joint another writer the plan orders first produces), so no
// world frame exists. Evaluation order within the unit is derived from the data: an entry runs after every entry writing a slot
// its paths read, through a reference or the hierarchy between a target and the parent frame; independent entries of one group
// keep ordinal order (the transform table's entries, then the aim table's); a cycle the entries' reads close, through a reference
// or through the hierarchy, is refused as PortCycle: dna3algo's ConstraintDependencyCycle judges the same relation, and the
// module's refusal is engine self-defence. Refused as well: a joint the rig lacks, a listed scale attribute, an attribute tag
// naming no attribute, and under Euler rotation a descriptor rotation sequence or unit outside the enums.
class ConstraintsComputeModule : public ComputeModule {
public:
    explicit ConstraintsComputeModule(const Configuration& config_);

    ComputeUnit* createUnit(MemoryResource* memRes) const override;
    void destroyUnit(ComputeUnit* unit, MemoryResource* memRes) const override;
    ComputeState* createState(const ComputeUnit* unit,
                              Lane numLanes,
                              std::uint32_t numThreads,
                              MemoryResource* memRes) const override;
    void destroyState(ComputeState* state, MemoryResource* memRes) const override;
    ModuleMetadata metadata() const override;
    Result compile(CompileContext* context, ComputeUnit* unit) const override;
    Result dump(const ComputeUnit* unit, const Ports& ports, Fragment* fragment, n2io::UnitId unitId) const override;
    Result restore(CompileContext* context, ComputeUnit* unit) const override;
    void evaluate(const ComputeUnit* unit, ComputePoolState* pool, ComputeState* state, const Chunk& chunk) const override;
    LocalJacobian* createLocalJacobian(const ComputeUnit* unit, MemoryResource* memRes) const override;
    void destroyLocalJacobian(LocalJacobian* jacobian, MemoryResource* memRes) const override;
    Result differentiate(const RigInstance& instance,
                         const ComputeUnit* unit,
                         const ComputeState* state,
                         std::uint32_t chunk,
                         Lane lane,
                         LocalJacobian* out) const override;

    // Views `unit`'s block and forms over the views what the block does not hold, the unit's kernel table, the two
    // angle scales of its convention and its pool buffer length; compile calls it once the block is laid, and a block moved
    // or copied to `unit` takes it.
    Result makeView(ConstraintsComputeUnit* unit) const;

private:
    Configuration config;
    TransformLayout transformLayout;
    ActiveFeatures features;
};

}  // namespace rl5
