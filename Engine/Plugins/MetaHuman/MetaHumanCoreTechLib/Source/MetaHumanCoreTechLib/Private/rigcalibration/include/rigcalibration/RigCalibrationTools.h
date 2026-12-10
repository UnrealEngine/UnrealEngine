// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <rigcalibration/ModelData.h>
#include <nrr/PatchBlendModel.h>
#include <nrr/RigFitting.h>
#include <rig/RigLogic.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

#ifdef _MSC_VER
// disabling warning about padded structure
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct NeutralData
{
    std::map<std::string, Eigen::Matrix3Xf> perAssetVertices;
    //! residual deltas between fitted model and target
    std::map<std::string, Eigen::Matrix3Xf> perAssetDeltas;
    Eigen::Matrix3Xf jointPositions;
    PatchBlendModel<float>::State patchBlendModelState;

    Affine<float, 3, 3> transformToTarget;
    float scaleToTarget;
};

/**
 * @brief Returns the indices of meshes in @p reader that have at least one corrective
 *        blendshape target stored (i.e. @c getBlendShapeTargetCount() > 0).
 *
 * The order follows the natural mesh index order in the DNA and matches the layout that
 * IdentityBlendModel construction uses for per-mesh blendshape contributions.
 *
 * Used by:
 *   - RigCalibrationTools::DecodeExpressionData (per-mesh BS scatter during model evaluation).
 *   - RigCalibration::IngestExpressionStatesFromDna (per-mesh BS gather when fitting params).
 *
 * @param reader  DNA reader; not null.
 * @return Sorted ascending list of mesh indices that carry blendshape deltas.
 */
std::vector<int> GetMeshWithBlendshapeIndices(dna::Reader* reader);
#ifdef _MSC_VER
#pragma warning(pop)
#endif

struct ExpressionData
{
    Eigen::VectorXf jointDeltas;
    std::map<std::string, Eigen::Matrix3Xf> blendshapeDeltas;
};

struct SkinningData
{
    std::map<std::string, Eigen::MatrixXf> skinningWeights;
};

class RigCalibrationTools
{
public:
    static Eigen::VectorXf GetBlendshapesFromGeneCode(const Eigen::VectorXf &jointsParams,
                                                      const std::shared_ptr<IdentityBlendModel<float, -1>> model,
                                                      const std::string expressionName,
                                                      const std::shared_ptr<ModelData> &data,
                                                      float lambda);

    static NeutralData FitNeutralToTargetData(const std::shared_ptr<ModelData> &data,
                                              const std::map<std::string, Mesh<float>> &targetMeshes,
                                              const std::map<std::string, Eigen::VectorXf> &targetMasks,
                                              dna::Reader *dnaTemplateReader,
                                              NeutralPoseFittingParams<float> params,
                                              const std::vector<int>& meshIds);

    static SkinningData DecodeSkinningData(const std::map<std::string, SkinningRegionData>& model,
                                           const std::map<std::string, Eigen::VectorXf>& currentParams,
                                           dna::Reader* dnaReader,
                                           const std::vector<int>& meshIds);

    static ExpressionData DecodeExpressionData(const std::shared_ptr<IdentityBlendModel<float, -1>>& model,
                                               const Eigen::VectorXf& currentParams,
                                               dna::Reader* dnaReader);

    static ExpressionData DecodeExpressionData(const std::shared_ptr<RigLogic<float>> rigLogic,
                                               const SparseMatrix<float>& currJointMatrix,
                                               const std::map<std::string, float>& controls);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
