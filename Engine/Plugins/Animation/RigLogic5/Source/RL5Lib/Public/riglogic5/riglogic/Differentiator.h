// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/Defs.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/types/AddressSpace.h"
#include "riglogic5/types/Aliases.h"
#include "riglogic5/types/Status.h"

#include <cstdint>

namespace rl5 {

class RigLogic;
class RigInstance;
class DifferentiationInstance;

// Compressed-column sparse Jacobian: one column per variable in the order requested, the entries of
// column c at `columnOffsets[c] .. columnOffsets[c + 1]` of `rowIndices` and `values`, a row index the
// slot of the output space (what a Binding into it resolves), ascending within a column. A slot has an entry
// under every variable it follows by the entries the steps add, a zero where the lane's values give none, so
// `columnOffsets` and `rowIndices` are those of the rig, the lane's LOD, the space and the variables, the same at
// any values. Storage belongs to the DifferentiationInstance that produced it.
struct SparseJacobian {
    std::uint32_t numRows;
    std::uint32_t numColumns;
    ConstArrayView<std::uint32_t> columnOffsets;
    ConstArrayView<std::uint32_t> rowIndices;
    ConstArrayView<float> values;
};

// The inverse is driven from outside: set controls, evaluate, read Jacobians, repeat. An addon
// over a rig, within whose lifetime it lives, that composes the modules' local Jacobians
// (`ComputeModule::differentiate`) along the plan; it creates nothing until the first request and the
// forward path is unaffected by its existence. A step whose module does not differentiate, between the
// variables and the requested outputs by the ports the steps declare and so at any values, refuses the
// request with NotDifferentiable naming the unit type, as does one beside that way: a writer of a quaternion
// slot some step on it multiplies into, no step after the writer storing the slot outright
// (`LocalJacobian::overwrites`), whose rotation the slot's product then needs whatever the writer reads.
// Variables a later step writes start the path past it.
// A step reading a block space is on the path whether or not a variable reaches it: nothing here follows a
// variable through a block.
class RL5API_TYPE Differentiator {
private:
    Differentiator(const DerivativeOptions& options, MemoryResource* memRes);

public:
    RL5API_MEMBER ~Differentiator();
    RL5API_MEMBER static Differentiator* create(const RigLogic& rig,
                                                const DerivativeOptions* options = nullptr,
                                                MemoryResource* memRes = nullptr);
    RL5API_MEMBER static void destroy(const Differentiator* instance);

    // d(slots of the space)/d(variables) for one lane at the values it holds, over the steps of the lane's
    // LOD, into `out`, which keeps it as `jacobian(lane)` until the lane's next answered request; a refusal
    // leaves every lane's `jacobian` as it was. The instance has been evaluated since its inputs were set, which nothing here
    // checks. `variables` are controls, a column each, and joints, a column per slot of the joint's Transform
    // span in the span's order (its translation, rotation and scale as the space holds them, nine slots under
    // Euler rotation and ten under quaternions), in the order given (one named twice has its columns twice),
    // each held as an independent input whatever step writes it; an id of neither is UnknownObject. A step
    // on the path that reads a variable it also writes may have read it as written, not as held, and
    // refuses with NotDifferentiable and its unit type; so does one reading a slot, other than a variable, that
    // a later step writes (a read stating `after`), whose value as read the instance no longer holds, and
    // one whose entries read a quaternion that holds rows of the request and that a step not asked multiplied
    // into, as a writer ahead of the step storing the quad is not: the rows found lack that rotation.
    // `addressSpace` is a scalar space, a row per slot in the unit of its values (Transform: the attribute's
    // delta from neutral, a rotation's angles in the rig's angle unit under Euler rotation and under quaternions
    // its four components as the evaluation writes them, each a row of its own as a joint variable's is a column
    // of its own: partial derivatives of the stored numbers, on the unit sphere or off it, no tangent of it taken
    // and no length held); a block space is NotImplemented, requested or a port of a step on the path, whose
    // unit type it then names. Where the evaluation is not smooth, the derivative at the zero of a network's
    // activation or of a mask weight, at the sign of a twist angle and at the end of an arm of a rotation's
    // conversion is that of the branch it took (a network's branch is the one a rerun of the lane takes: the
    // evaluation's, but for a value within rounding of the branch; a twist angle's and a conversion's is the one
    // TDM's forms take over one lane in float, which next to the point, by what the kernels' own forms differ, may
    // not be the one the lane's kernel took, and the rotation a step multiplies into a quaternion slot is followed
    // as the one of that branch), on the end of a conditional table's band the Differentiator's `BandEnd` decides
    // it, and at a clamp, a cap or a cut its `ClampSlope`. A joint a Quaternion group blends follows its blends'
    // exact normalization, which a vector instruction set's reciprocal root approximates within 1.5 / 4096 a blend
    // at most. A constraint follows the arm its solve takes over one lane in float: the neutral it holds at a weight
    // sum of zero or a goal on the joint, the half turn of an aim at its antipode, the swing alone under an up
    // vector along the aim, the arc of a walked blend, which skips a target of zero weight. A rotation or a stored
    // value a module normalizes or divides by a squared length that is no normal number - under the least normal
    // float, zero included, past the largest, or no number: a Quaternion group's blend, an ML quaternion record, under
    // quaternions a Twist's or a Swing's driver in its twist component and scalar part and a counter-rotated Swing's
    // swing, a constraint's quaternion, aim or up vector - has zero rows. So has one, over the inputs concerned, a
    // slope of which a rotation's normalization or conversion or a constraint's solve leaves not finite at finite
    // values: a blend over its control, what a constraint stores over the input that slope is over; a
    // rotation's components lose them together, never one alone. The evaluation is untouched, and the rotation such a
    // step states is the evaluated one, zero where that is no number, as a blend of no length is on an instruction set
    // whose reciprocal root reads it as zero. A number an RBF solver adds that is no finite float is zero as well, each
    // number a pose adds to a pose control over one input judged alone, under either `ClampSlope`: the slope a Cubic
    // or a Quintic kernel keeps past its radius grows with the distance beside a weight of zero, a control that scales
    // a pose scales what the pose adds over every other input, and a pose scaled by a pose control an earlier solver
    // of its chunk wrote adds zero over an input where that solver's numbers, summed in the order they were added,
    // are no finite float. What else passes the largest float - a product of stored numbers in any other module,
    // the sum of what a slot's writers add over one input, that pose control's own row among them, a product the
    // composition takes, as over a pose control another unit wrote - is the arithmetic's: an infinity, and no number
    // where two of opposite sign meet in one sum. StaleGeneration when `instance` or `out` lags the rig or is another
    // rig's, or `out` was bound under another policy:
    // `RigLogic::rebind` and `rebind` bring them forward. UnknownLane for a lane `instance` or `out` lacks: `out`
    // holds the lanes `instance` had at its create, whatever `RigLogic::reconfigure` made of them since, so the
    // lanes added take a DifferentiationInstance created behind it. `out` keeps the composition of its last request's LOD,
    // space and variables: a request of the same, of any lane and at any values, allocates nothing, and one of
    // another composes its own, allocating only what `out` has to grow by; that may move the storage of any
    // lane's Jacobian, whose `jacobian` is then read again. NotResident for a lane, not inactive, at a LOD that has
    // no plan (`RigLogic::resident`), one at or past the rig's `lods()` included; an inactive lane is answered Ok
    // over no step.
    RL5API_MEMBER Result differentiate(const RigInstance& instance,
                                       Lane lane,
                                       AddressSpace addressSpace,
                                       ConstArrayView<PersistentId> variables,
                                       DifferentiationInstance* out) const;
    // Brings a stale instance to the current rig generation and this Differentiator's policy: every unit's
    // LocalJacobian is remade by its module, every lane's Jacobian emptied and the composition dropped. The mirror of
    // `RigLogic::rebind`.
    RL5API_MEMBER Result rebind(DifferentiationInstance* instance) const;

private:
    struct Impl;
    ScopedPtr<Impl, PolyAllocatorDestroy<Impl>> pImpl;
};

// The derivative path's instance: per-lane stage Jacobian storage for the lanes of one RigInstance,
// and one LocalJacobian per unit, made by the unit's module at create and destroyed with the
// instance, within the rig's lifetime. One `differentiate` at a time per instance; its lanes are
// written into one object. `jacobian` of a lane no request has answered since the last rebind, or of
// no lane, is empty.
class RL5API_TYPE DifferentiationInstance {
private:
    DifferentiationInstance(Lane numLanes, Generation generation, MemoryResource* memRes);

public:
    RL5API_MEMBER ~DifferentiationInstance();
    // An integrator's `memRes` must honour the alignment it is asked for (the modules' derivative scratch is
    // cache-line aligned); null means the library's own aligned resource.
    RL5API_MEMBER static DifferentiationInstance* create(const Differentiator& differentiator,
                                                         const RigInstance& instance,
                                                         MemoryResource* memRes = nullptr);
    RL5API_MEMBER static void destroy(const DifferentiationInstance* instance);

    RL5API_MEMBER Lane lanes() const;
    RL5API_MEMBER Generation generation() const;
    RL5API_MEMBER const SparseJacobian& jacobian(Lane lane) const;

private:
    friend class Differentiator;
    struct Impl;
    ScopedPtr<Impl, PolyAllocatorDestroy<Impl>> pImpl;
};

}  // namespace rl5

namespace pma {

template<>
struct DefaultInstanceCreator<rl5::Differentiator> {
    using type = FactoryCreate<rl5::Differentiator>;
};

template<>
struct DefaultInstanceDestroyer<rl5::Differentiator> {
    using type = FactoryDestroy<rl5::Differentiator>;
};

template<>
struct DefaultInstanceCreator<rl5::DifferentiationInstance> {
    using type = FactoryCreate<rl5::DifferentiationInstance>;
};

template<>
struct DefaultInstanceDestroyer<rl5::DifferentiationInstance> {
    using type = FactoryDestroy<rl5::DifferentiationInstance>;
};

}  // namespace pma
