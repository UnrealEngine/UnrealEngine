// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dnacalib/TypeDefs.h"

namespace dnac2 {

struct ExpressionCache {
    struct Phase {
        Vector<float> jointAbsoluteValues;
        Vector<float> jointDeltaValues;

        explicit Phase(MemoryResource* memRes) :
            jointAbsoluteValues{memRes},
            jointDeltaValues{memRes} {
        }
    };

    Vector<Phase> phases;
    Vector<std::uint16_t> dependentExpressions;

    explicit ExpressionCache(MemoryResource* memRes) :
        phases{memRes},
        dependentExpressions{memRes} {
    }
};

struct RigCache {
    Vector<float> neutralJointValues;
    Vector<ExpressionCache> expressions;
    Vector<Matrix<std::uint16_t>> skinWeightJointIndices;
    Vector<Matrix<float>> skinWeightValues;

    explicit RigCache(MemoryResource* memRes) :
        neutralJointValues{memRes},
        expressions{memRes},
        skinWeightJointIndices{memRes},
        skinWeightValues{memRes} {
    }
};

}  // namespace dnac2
