// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/common/Pimpl.h>
#include <pma/ScopedPtr.h>
#include <trio/streams/MemoryStream.h>
#include <nls/geometry/Affine.h>
#include <nls/geometry/Mesh.h>

#include <Eigen/Dense>
#include <map>
#include <optional>
#include <string>

namespace dna
{
class Reader;
class Writer;
} // namespace dna

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class AutoriggingSettings;
class ExpressionRefinementDataDescription;
class RigCalibrationDatabaseDescription;
class HighFrequencyDatabaseDescription;
class ModelData;

class AutoriggingInputHandler
{
public:
    static bool CheckForDegenerateTriangles(const Mesh<float>& targetMesh);
};

class AutoriggingPipeline
{
public:
    AutoriggingPipeline();
    ~AutoriggingPipeline();
    AutoriggingPipeline(AutoriggingPipeline&& other) = delete;
    AutoriggingPipeline(const AutoriggingPipeline& other) = delete;
    AutoriggingPipeline& operator=(AutoriggingPipeline&& other) = delete;
    AutoriggingPipeline& operator=(const AutoriggingPipeline& other) = delete;

    /**
     * @brief Initialize the pipeline.
     *
     * @param buildSparseModelMatrix
     *      When false (default), expression PCA models are loaded without the internal
     *      sparse model matrix in order to save ~60% of per-model memory. The autorigging
     *      pipeline itself only calls @c Evaluate(Vector) and is happy with that.
     *
     *      Consumers that subsequently call DiffData / @c ModelMatrix() on the loaded
     *      models — e.g. FFA's @c RigState during G1d expression-state ingestion, which
     *      needs the sparse matrix to do a sparse-aware closed-form PCA projection —
     *      must pass true to opt in. The cost is ~5-10 GB of permanently-held sparse
     *      data on a typical MetaHuman database; the benefit is that the per-call
     *      projection avoids materializing the dense (3*NumVerts) x NumParameters basis,
     *      which on a 128-core machine peaks at >100 GB.
     *
     * @param buildProjectionCache
     *      When true, each expression model precomputes a Cholesky factor of
     *      @c (M^T M + projectionLambda * I) at load time. This makes per-call
     *      projection via @c ExpressionParametersFittingOptimization::ProjectPose
     *      roughly 150x faster (~20 s/model → ~few ms/model on the test FFA DB) at
     *      the cost of ~18 MB/model persistent RAM (~7 GB for a typical 400-model
     *      database). Requires @c buildSparseModelMatrix == true (no-op otherwise).
     *
     * @param projectionLambda
     *      L2 regularization weight baked into the projection-cache factor. Must
     *      match the @c regularization that @c ProjectPose callers pass; a mismatch
     *      silently falls back to the slow path.
     */
    bool Init(const std::string &databaseDescriptionFile,
              const std::string &settingsFile,
              const std::string &refinementConfigFile,
              const std::string &highFrequencyDescFile,
              bool blendshapes,
              int numThreads = -1,
              bool buildSparseModelMatrix = false,
              bool buildProjectionCache = false,
              float projectionLambda = 1e-4f);

    bool Init(const RigCalibrationDatabaseDescription& databaseDescription,
              const AutoriggingSettings &autoriggingSettings,
              const ExpressionRefinementDataDescription& refinementConfigFile,
              const HighFrequencyDatabaseDescription& highFrequencyDescription,
              bool blendshapes,
              int numThreads = -1,
              bool buildSparseModelMatrix = false,
              bool buildProjectionCache = false,
              float projectionLambda = 1e-4f);

    /**
     * Generates the rig for @p targets. With @p maybeBindPose and @p maybeParamsVector the neutral fit is skipped
     * (warm start; giving only one of them is an error): the targets, the bind pose and the parameters are those of a model state scaled by
     * @p maybeToTargetScale, and the result has that scale unless @p maybeModelToTarget places it.
     * @p maybeModelToTarget maps the model of a state onto targets, as target = scale * (transform * model): with a warm
     * start the targets the state was fitted to, and the result is placed on them like the neutral fit places it without
     * warm start, as the configured result coordinates say ("data_archetype_up" keeps the archetype up axis, "default",
     * i.e. model space, ignores it); with a cold start the @p targets, and it only places @p maybeFixedJointPositions.
     * @p maybeFixedJointPositions (cold start only) are the bind pose joint positions of a state in its model space, e.g.
     * joints moved onto a body: the inactive joints of the configuration take the bind pose a warm start would give them
     * instead of the fitted one, placed like the result, and the expressions are updated so that they are unchanged in
     * world space (as for "data_with_fixed_body_joints"); without @p maybeModelToTarget the state's model space is taken
     * to be that of the targets.
     * Not reentrant, although const: it keeps the parameters of the last solve and changes the refinement data in place,
     * so concurrent calls on one pipeline must be serialized by the caller.
     */
    pma::ScopedPtr<trio::MemoryStream> Solve(const std::map<std::string, Mesh<float>>& targets,
                                             const std::optional<Eigen::Matrix<float, 3, -1>> & maybeBindPose,
                                             const std::optional<Eigen::VectorX<float>>& maybeParamsVector,
                                             const std::optional<float>& maybeToTargetScale,
                                             int hfId,
                                             bool refinement,
                                             bool rbf,
                                             const std::optional<std::pair<float, Affine<float, 3, 3>>>& maybeModelToTarget = std::nullopt,
                                             const std::optional<Eigen::Matrix<float, 3, -1>>& maybeFixedJointPositions = std::nullopt) const;

    void SetNeckExclusionMask(const Eigen::VectorXf& weights);

    const std::shared_ptr<ModelData>& GetModelData() const;

    //! @returns the number of high frequency DNAs Solve can apply to the loaded rig; 0 when there are none for it, and Solve
    //! then needs hfId -1 (with a high frequency set loaded it fails for any other id; without one it ignores the id)
    int NumHighFrequencyDnas() const;

    /**
     * @brief The PCA parameters the most recent @c Solve() used to generate the DNA.
     *
     * Keyed by model name, covering every entry of @c ModelData::GetModelNames() — which
     * includes the neutral and every @c _phase_N model — plus the skinning entry. These are
     * **pre-refinement**: refinement operates on the reconstructed joint and blendshape
     * deltas inside @c UpdateExpressions and never writes back to this map, so the values
     * are identical whether or not @c Solve() ran with refinement enabled.
     *
     * Exposed so that rig calibration can be handed the autorig's own identity instead of
     * re-deriving it by geometric fitting at ingestion. Consumers must filter the neutral
     * and skinning entries — the ingestion cache contract covers expressions only.
     * See notes/design-pca-parameter-provenance.md chapters 3 and 7.
     *
     * Empty before the first @c Solve(); overwritten by each subsequent call.
     */
    const std::map<std::string, Eigen::VectorXf>& GetLastExpressionParameters() const;

private:
    struct Private;
    TITAN_NAMESPACE::Pimpl<Private> m;
};

/**
 * Writes @p rigReader to @p writer with the joint orients of @p archetypeReader (same joints), keeping every joint position;
 * the joint deltas are updated so that every control alone at full weight gives the same joint world transforms as before
 * (several controls at once are close, not exact). Outputs defined in joint frames (twist/swing, RBF) are not rewritten and act
 * in the archetype's joint frames.
 * Used by "data_archetype_up". Errors (CARBON_CRITICAL) if the joint rotations are not XYZ euler angles in degrees (positive signs), if the rig has no LOD, if a
 * joint is driven by more than one joint group, if a joint belonging to an LOD is not a part of LOD0, or if a lower LOD keeps
 * only a part of the rows of a joint (the joint deltas are saved from LOD0).
 */
void KeepArchetypeJointOrients(const dna::Reader* archetypeReader, const dna::Reader* rigReader, dna::Writer* writer);

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
