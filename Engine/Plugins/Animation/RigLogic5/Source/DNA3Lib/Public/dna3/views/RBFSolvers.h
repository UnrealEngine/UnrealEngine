// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"
#include "dna3/types/Objects.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Per-unit-id identity table of RBF solvers with per-solver hyperparameters,
// driver inputs/values and the poses they blend.
template<class TAccess>
class RBFSolvers {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    RBFSolvers(const RBFSolvers<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::RBFSolver;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<RBFSolverType, TAccess>> solverTypes() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<RBFDistanceMethod, TAccess>> distanceMethods() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<RBFFunctionType, TAccess>> functionTypes() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<RBFNormalizeMethod, TAccess>> normalizeMethods() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<AutomaticRadiusMode, TAccess>> automaticRadiusModes() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<TwistAxis, TAccess>> axes() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> radii() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> weightThresholds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> jointIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<JointAttribute, TAccess>>> attributes() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> rbfPoseIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<float, TAccess>>> deltas() const;

private:
    template<class>
    friend class RBFSolvers;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER RBFSolvers(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL RBFSolvers<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL RBFSolvers<ReadOnly>;

}  // namespace dna3
