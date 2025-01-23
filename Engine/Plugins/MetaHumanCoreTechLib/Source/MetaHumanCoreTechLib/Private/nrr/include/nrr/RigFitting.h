// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <nrr/PatchBlendModel.h>
#include <nls/geometry/Procrustes.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T>
struct NeutralPoseFittingParams
{
    //! @regularization
    T modelRegularization { T(0.1) };

    //! @patch smoothness
    T patchSmoothness { T(0.5) };

    //! @point-to-point weight
    T p2pWeight { T(1) };

    //! @whether to optimize for scale along with mode weights
    bool optimizeScale { false };

    //! @whether to optimize global rigid transform
    bool optimizeRigid { true };

    //! @number of iterations
    int numIterations { 5 };

    //! @fixed region
    int fixedRegion { -1 };

    void SetFromConfiguration(const Configuration& config);

    Configuration ToConfiguration() const;
};

template <class T>
class NeutralPoseFittingOptimization
{
public:
    //! @solve to target vertices
    static Affine<T, 3, 3> RegisterPose(const Eigen::Matrix<T, 3, -1>& targetData,
                                                   const Eigen::VectorXi& targetToModelDataMapping,
                                                   const Affine<T, 3, 3> toTargetTransform,
                                                   const std::shared_ptr<PatchBlendModel<T>>& model,
                                                   PatchBlendModel<T>::OptimizationState& modelState,
                                                   const NeutralPoseFittingParams<T>& params,
                                                   const Eigen::VectorX<T>& mask);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
