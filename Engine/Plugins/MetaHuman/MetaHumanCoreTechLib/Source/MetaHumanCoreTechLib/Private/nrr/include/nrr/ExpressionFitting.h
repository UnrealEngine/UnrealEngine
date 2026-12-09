// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <nrr/IdentityBlendModel.h>
#include <nls/geometry/Procrustes.h>
#include <rig/RigGeometry.h>
#include <carbon/common/Defs.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T>
struct SculptFittingParams
{
    //! @regularization
    T modelRegularization { T(0.2) };

    //! @point-to-point weight
    T p2pWeight { T(1) };

    //! @whether to optimize global rigid transform
    bool fitRigid = false;

    //! @whether to use blendshapes in the optimization
    bool fitBlendshapes = true;

    //! @number of iterations
    int numIterations { 3 };
};

template <class T>
struct SculptFittingState
{
    Affine<T, 3, 3> toTargetTransform;
    Eigen::VectorX<T> pcaParameters;
};


// =========================================================================================
// Types for the corrective (parameterized) per-region fit engine — see
// SculptFittingOptimization<T>::RegisterMultiplePosesPerRegionProjectToLinearCorrective.
// =========================================================================================

/**
 * @brief Per-addend payload supplied to the corrective fit engine. One entry per addend
 *        name; addends shared across multiple targets are deduplicated by key in the
 *        caller-side map.
 *
 * @tparam T  numeric type (float in production).
 */
template <class T>
struct CorrectiveFitAddendData
{
    //! Population / Main-expression PCA model M_J that maps PCA params -> (joints, BS) deltas.
    std::shared_ptr<IdentityBlendModel<T>> model;

    //! Per-region gene-code matrix A_J. modes = A_J * b + mean_J for region r.
    //! Size: numRegions; per region (numAddendParamsForRegion x numSharedMixingDimsForRegion).
    std::vector<Eigen::Matrix<T, -1, -1>> geneCodeMatrices;

    //! Per-region gene-code mean mean_J. Size: numRegions; per region: numAddendParamsForRegion.
    std::vector<Eigen::Vector<T, -1>> geneCodeMeans;

    //! When set, the addend is held frozen at this PCA-param vector — its contribution
    //! @c M_J->Evaluate(freezeValue) * multiplier is precomputed once outside the GN loop and
    //! treated as a constant. When unset, the addend's params are derived from the shared
    //! per-region mixing coefficients @c b at every GN iteration and are co-optimized.
    std::optional<Eigen::Vector<T, -1>> freezeValue;
};

/**
 * @brief One (addend_name, multiplier) pair from a target's PSD definition. The
 *        @c addendName field is the lookup key into the @c addends map passed to the engine.
 */
template <class T>
struct CorrectiveFitAddendSpec
{
    std::string addendName;
    T multiplier;
};

/**
 * @brief Per-target output of the corrective fit engine.
 */
template <class T>
struct CorrectiveFitResult
{
    //! The recovered SculptFittingState for the @b corrective itself: the rigid transform plus
    //! the corrective's concatenated per-region PCA parameters (p_T = A_T * b + mean_T).
    SculptFittingState<T> correctiveState;

    //! Derived PCA parameters for each @b unfrozen addend touched by this target. Keyed by
    //! the addend's name. Used by DOWNSTREAM_AND_UPSTREAM-mode callers to write the updated
    //! addend params back to the expressionStates cache. Empty when all addends were frozen.
    std::map<std::string, Eigen::Vector<T, -1>> updatedAddends;
};


template <class T>
class SculptFittingOptimization
{
public:

    //! @solve to target vertices
    static SculptFittingState<T> RegisterPose(const Eigen::Matrix<T, 3, -1>& targetVertices,
                                              const SculptFittingState<T>& previousState,
                                              const std::shared_ptr<RigGeometry<T>>& rigGeometry,
                                              const std::shared_ptr<IdentityBlendModel<T>> model,
                                              const SculptFittingParams<T>& params,
                                              const Eigen::VectorX<T>& mask);

    //! @solve to target vertices
    static SculptFittingState<T> RegisterPose(const std::map<std::string, Eigen::Matrix<T, 3, -1>>& targetVertices,
                                              const std::map<std::string, Eigen::VectorX<T>>& masks,
                                              const std::map<std::string, std::pair<int, int>>& targetToModelMapping,
                                              const SculptFittingState<T>& previousState,
                                              const std::shared_ptr<RigGeometry<T>>& rigGeometry,
                                              const std::shared_ptr<IdentityBlendModel<T>> model,
                                              const SculptFittingParams<T>& params);

    //! @solve to target vertices, while projecting the parameters to the linear model defined with
    static SculptFittingState<T> RegisterPoseProjectToLinear(const std::map<std::string, Eigen::Matrix<T, 3, -1>> &targetVertices,
                                                             const std::map<std::string, std::pair<int, int>> &targetToModelMapping,
                                                             const SculptFittingState<T> &previousState,
                                                             const std::shared_ptr<RigGeometry<T>> &rigGeometry,
                                                             const std::shared_ptr<IdentityBlendModel<T>> model,
                                                             const Eigen::Matrix<T, -1, -1> &linearModel,
                                                             const Eigen::Vector<T, -1> &linearModelMean,
                                                             const SculptFittingParams<T> &params);

    //! @solve to target vertices, for multiple expressions, while projecting the parameters to the linear model
    static std::vector<SculptFittingState<T>> RegisterMultiplePosesProjectToLinear(
        const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
        const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
        const std::vector<SculptFittingState<T>> &previousStates,
        const std::shared_ptr<RigGeometry<T>> &rigGeometry,
        const std::vector<std::shared_ptr<IdentityBlendModel<T>>> models,
        const std::vector<Eigen::Matrix<T, -1, -1>> &linearModels,
        const std::vector<Eigen::Vector<T, -1>> &linearModelsMeans,
        const SculptFittingParams<T> &params);

    static std::vector<SculptFittingState<T>> RegisterMultiplePosesPerRegionProjectToLinear(
        const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
        const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
        const std::vector<SculptFittingState<T>> &previousStates,
        const std::shared_ptr<RigGeometry<T>> &rigGeometry,
        const std::vector<std::shared_ptr<IdentityBlendModel<T>>> models,
        const std::vector<std::vector<Eigen::Matrix<T, -1, -1>>> &linearModels,
        const std::vector<std::vector<Eigen::Vector<T, -1>>> &linearModelsMeans,
        const std::vector<std::map<std::string, Eigen::Matrix<T, -1, 1>>> &inputMasks,
        const SculptFittingParams<T> &params);

    /**
     * @brief Parameterized per-region fit for a batch of @b Corrective targets (G1a).
     *
     * Generalization of @c RegisterMultiplePosesPerRegionProjectToLinear that reconstructs
     * each target's full delta as
     *
     *     fullTarget_T = M_T(p_T) + sum_J( mult_J * M_J(p_J) )
     *
     * where @c J ranges over the target's PSD addends and the per-expression PCA parameters
     * are themselves derived from a per-region set of shared mixing coefficients @c b:
     *
     *     p_X = A_X * b + mean_X     (for X in targets ∪ unfrozen addends)
     *
     * Decision variables are the shared @c b (one @c VectorVariable<T> per region; identical
     * count and dimensionality across all expressions in the call) plus the per-target rigid
     * transform when @c params.fitRigid is set. Frozen addends contribute a constant
     * @c M_J->Evaluate(freezeValue) * multiplier matrix precomputed once outside the GN loop.
     *
     * Regularization is added @b once per unique expression in (targets ∪ unfrozen-addends),
     * not per target appearance — an addend shared by many targets is therefore not
     * over-regularized while the data term still scales naturally with its appearance count.
     *
     * @param targetVertices             Per target: map<meshName, (3 x V) sculpt vertex matrix>.
     * @param targetToModelMapping       Per target: map<meshName, (startIndex, rangeSize)> describing
     *                                   how to gather the per-mesh BS columns out of the model output.
     * @param previousStates             Per target: starting PCA params + rigid transform.
     * @param rigGeometry                Shared rig geometry (cloned per-call by the caller).
     * @param correctiveModels           Per target: IdentityBlendModel @c M_T for the corrective itself.
     * @param correctiveGeneCodeMatrices Per target per region: @c A_T mapping shared @c b to the
     *                                   corrective's per-region PCA params.
     * @param correctiveGeneCodeMeans    Per target per region: @c mean_T.
     * @param targetNames                Per target: name of the corrective expression. Used to
     *                                   dedupe regularization when a target also appears as an
     *                                   unfrozen addend of some other target in the same call.
     * @param perTargetAddendSpecs       Per target: ordered list of @c (addendName, multiplier)
     *                                   pairs from the target's PSD definition.
     * @param addends                    Keyed by addend name: the @c CorrectiveFitAddendData payload
     *                                   (model, per-region gene-code A and mean, optional freeze value).
     *                                   Targets that are themselves referenced as unfrozen addends of
     *                                   another target must also have an entry here (the caller is
     *                                   responsible for keeping the gene-code data consistent between
     *                                   the @c correctiveGeneCodeMatrices/Means and this map for those
     *                                   shared expressions).
     * @param inputMasks                 Per target per mesh: vertex weight mask. Optional per mesh.
     * @param params                     Solver parameters (regularization, p2p weight, iterations, etc.).
     *
     * @return Per target: @c CorrectiveFitResult containing the corrective's
     *         @c SculptFittingState plus a map of derived params for each unfrozen addend the
     *         target touched (useful for DOWNSTREAM_AND_UPSTREAM-mode write-back).
     */
    static std::vector<CorrectiveFitResult<T>> RegisterMultiplePosesPerRegionProjectToLinearCorrective(
        const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
        const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
        const std::vector<SculptFittingState<T>> &previousStates,
        const std::shared_ptr<RigGeometry<T>> &rigGeometry,
        const std::vector<std::shared_ptr<IdentityBlendModel<T>>> &correctiveModels,
        const std::vector<std::vector<Eigen::Matrix<T, -1, -1>>> &correctiveGeneCodeMatrices,
        const std::vector<std::vector<Eigen::Vector<T, -1>>> &correctiveGeneCodeMeans,
        const std::vector<std::string> &targetNames,
        const std::vector<std::vector<CorrectiveFitAddendSpec<T>>> &perTargetAddendSpecs,
        const std::map<std::string, CorrectiveFitAddendData<T>> &addends,
        const std::vector<std::map<std::string, Eigen::Matrix<T, -1, 1>>> &inputMasks,
        const SculptFittingParams<T> &params);

    //! @solve to target vertices only with joints
    static SculptFittingState<T> RegisterPoseJointsOnly(const std::map<std::string, Eigen::Matrix<T, 3, -1>> &targetVertices,
                                                        const std::map<std::string, std::pair<int, int>> &targetToModelMapping,
                                                        const SculptFittingState<T> &previousState,
                                                        const std::shared_ptr<RigGeometry<T>> &rigGeometry,
                                                        const std::shared_ptr<IdentityBlendModel<T>> model,
                                                        const SculptFittingParams<T> &params);

    //! @solve to target vertices only with joints, while projecting the parameters to the linear model defined with
    static SculptFittingState<T> RegisterPoseJointsOnlyProjectToLinear(const std::map<std::string, Eigen::Matrix<T, 3, -1>> &targetVertices,
                                                                       const std::map<std::string, std::pair<int, int>> &targetToModelMapping,
                                                                       const SculptFittingState<T> &previousState,
                                                                       const std::shared_ptr<RigGeometry<T>> &rigGeometry,
                                                                       const std::shared_ptr<IdentityBlendModel<T>> model,
                                                                       const Eigen::Matrix<T, -1, -1> &linearModel,
                                                                       const Eigen::Vector<T, -1> &linearModelMean,
                                                                       const SculptFittingParams<T> &params);

    //! @solve to target vertices only with joints, for multiple expressions, while projecting the parameters to the linear model defined with
    static std::vector<SculptFittingState<T>> RegisterMultiplePosesJointsOnlyProjectToLinear(
        const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
        const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
        const std::vector<SculptFittingState<T>> &previousStates,
        const std::shared_ptr<RigGeometry<T>> &rigGeometry,
        const std::shared_ptr<IdentityBlendModel<T>> jointsModel,
        const std::vector<Eigen::Matrix<T, -1, -1>> &linearModels,
        const std::vector<Eigen::Vector<T, -1>> &linearModelsMeans,
        const SculptFittingParams<T> &params);
};

template <class T>
struct ExpressionParametersFittingParams
{
    //! @regularization
    T modelRegularization { T(1) };

    //! @point-to-point weight
    T geometryWeight { T(10) };

    //! @number of iterations
    int numIterations { 5 };
};


template <class T>
class ExpressionParametersFittingOptimization
{
public:
    //! @solve to target joint deltas and blendshape deltas
    static Eigen::VectorX<T> RegisterPose(const Eigen::Matrix<T, 3, -1>& targetJointDeltas,
                                          const Eigen::Matrix<T, 3, -1>& targetBlendshapeDeltas,
                                          const Eigen::VectorX<T>& previousParams,
                                          const std::shared_ptr<IdentityBlendModel<T>>& model,
                                          const ExpressionParametersFittingParams<T>& params);

    /**
     * @brief Closed-form regularized least-squares projection of observed deltas onto the
     *        PCA subspace of an IdentityBlendModel.
     *
     * Solves the regularized normal equations:
     *     x = argmin_x  ||A x - (target - mean)||^2 + regularization * ||x||^2
     *       = (A^T A + regularization * I)^-1 A^T (target - mean)
     *
     * For a linear model like IdentityBlendModel this is the same minimizer that
     * RegisterPose converges to via Gauss-Newton, just computed in one shot instead of
     * iteratively. Prefer this overload when:
     *   - The model has D != 3 (RegisterPose's signature pins the row dimension to 3, so
     *     models returned by RigCalibration::ModelData (IdentityBlendModel<T, -1>) cannot
     *     be passed there).
     *   - You want a direct one-shot solve at DNA-load / ingestion time, without GN setup.
     *
     * Templated on the IdentityBlendModel's row dimension D so it accepts both compile-time
     * 3D models and dynamic-row models. Header-defined so callers with arbitrary D work
     * without explicit instantiation.
     *
     * @param target          (3 x modelDim) matrix of observed deltas in the same layout
     *                        the model's Evaluate() output uses (joint translations / rotations
     *                        in degrees / scales, followed by per-mesh blendshape deltas).
     * @param model           IdentityBlendModel whose PCA subspace we project onto.
     *                        Must have a ModelMatrix() (i.e. built with sparse matrix).
     * @param regularization  L2 regularization weight added to the normal equations.
     *                        Default 1e-4 matches the convention used by
     *                        main_character_code.cpp::ProjectExpressionParams.
     * @return Recovered PCA parameters (size == model->NumParameters()).
     */
    template <int D>
    static Eigen::VectorX<T> ProjectPose(const Eigen::Matrix<T, 3, -1>& target,
                                         const std::shared_ptr<IdentityBlendModel<T, D>>& model,
                                         T regularization = T(1e-4))
    {
        if (!model)
        {
            CARBON_CRITICAL("ProjectPose: model is null");
        }

        // Mean-center the target (use dynamic rows so the subtraction works for both D=3 and D=-1).
        const Eigen::Matrix<T, -1, -1> centered = target - model->Base();
        Eigen::Map<const Eigen::VectorX<T>> b(centered.data(), centered.size());

        const Eigen::Index expectedRows =
            static_cast<Eigen::Index>(target.rows()) * static_cast<Eigen::Index>(target.cols());
        const int numParams = model->NumParameters();

        auto modelMatPtr = model->ModelMatrix();
        if (modelMatPtr)
        {
            // Sparse-aware fast path — never materializes the dense (3*NumVerts x NumParams)
            // basis A. On a 128-core FFA host with 412 expressions, the dense path was
            // peaking at ~233 GB of working set; sparse-sparse M^T * M produces a small
            // (NumParams x NumParams) dense result (~10-20 MB) and sparse-dense M^T * b is
            // essentially free. Requires the model to have been loaded with
            // @c buildSparseModelMatrix=true (FFA opts in via @c RigState::Setup ->
            // @c AutoriggingPipeline::Init); the dense fallback below handles other callers.
            const auto& M = *modelMatPtr;
            if (M.rows() != expectedRows)
            {
                CARBON_CRITICAL("ProjectPose: model dimension {} does not match target size {} ({} rows x {} cols)",
                                M.rows(), expectedRows, target.rows(), target.cols());
            }

            // Fastest path: if the model has a pre-built Cholesky factor of
            // (M^T M + lambda*I) and the requested lambda matches what the factor was
            // built with, skip the per-call sparse-sparse M^T*M and dense QR entirely.
            // Per-model cost falls from ~20 s to a few ms (one sparse-dense matvec for
            // M^T*b plus a triangular solve via the cached LLT). Opt in via
            // IdentityBlendModel::SetBuildProjectionCache before model load.
            //
            // Falls through to the per-call sparse path when:
            //   - the cache wasn't built (SetBuildProjectionCache(true,...) wasn't called), or
            //   - the cache was built with a different lambda than the caller wants now.
            const auto* cachedFactor = model->CachedProjectionFactor();
            if (cachedFactor && model->CachedProjectionLambda() == regularization)
            {
                const Eigen::VectorX<T> Atb = M.transpose() * b;
                return cachedFactor->solve(Atb);
            }

            const Eigen::SparseMatrix<T, Eigen::RowMajor> MtM_sparse = M.transpose() * M;
            const Eigen::Matrix<T, -1, -1> AtA(MtM_sparse);
            const Eigen::VectorX<T> Atb = M.transpose() * b;
            const Eigen::Matrix<T, -1, -1> reg =
                regularization * Eigen::Matrix<T, -1, -1>::Identity(numParams, numParams);
            return (AtA + reg).householderQr().solve(Atb);
        }

        // Dense fallback: build A explicitly from per-region modes, then do the same
        // closed-form projection on dense matrices. Used when the model was loaded
        // without the sparse matrix (the autorigging-CLI / unit-test path keeps the
        // ~60% memory savings by default). Mirrors the formula used by
        // IdentityBlendModel::Evaluate(Vector) in modules/nrr/src/IdentityBlendModel.cpp
        // around line 487:
        //   A[vID*D + d, paramStart_r + k] += w_r[i] * modes_r[i*D + d, k]
        // for each region r, each vertex index i in r (global vertex id vID, weight w_r[i]),
        // each dimension d in [0, D), each mode k in [0, p_r). Weights are NOT pre-baked
        // into modes; they're applied at scatter time, just like in Evaluate(Vector).
        const int D_runtime = static_cast<int>(model->Base().rows());
        Eigen::Matrix<T, -1, -1> A;
        A.setZero(expectedRows, numParams);
        {
            const auto& ranges = model->RegionRanges();
            const int numRegions = model->NumRegions();
            for (int r = 0; r < numRegions; ++r)
            {
                const Eigen::VectorXi& vIDs = model->RegionVertexIds(r);
                const Eigen::VectorX<T>& weights = model->RegionWeights(r);
                const Eigen::Matrix<T, -1, -1>& modes = model->RegionModes(r);
                const int paramStart = ranges[r].first;
                const int p_r = ranges[r].second - paramStart;
                const int vCount = static_cast<int>(vIDs.size());
                if (p_r == 0) { continue; }
                for (int i = 0; i < vCount; ++i)
                {
                    const int vID = vIDs[i];
                    const T w = weights[i];
                    A.block(vID * D_runtime, paramStart, D_runtime, p_r).noalias() +=
                        w * modes.block(i * D_runtime, 0, D_runtime, p_r);
                }
            }
        }

        if (A.rows() != expectedRows)
        {
            CARBON_CRITICAL("ProjectPose: model dimension {} does not match target size {} ({} rows x {} cols)",
                            A.rows(), expectedRows, target.rows(), target.cols());
        }

        const Eigen::Matrix<T, -1, -1> At = A.transpose();
        const Eigen::Matrix<T, -1, -1> AtA = At * A;
        const Eigen::Matrix<T, -1, -1> reg =
            regularization * Eigen::Matrix<T, -1, -1>::Identity(AtA.rows(), AtA.rows());
        return (AtA + reg).householderQr().solve(At * b);
    }
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
