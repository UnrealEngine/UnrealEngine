// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/utils/TaskThreadPool.h>
#include "bodyshapeeditor/Contour.h"
#include <trio/Stream.h>
#include <carbon/common/Defs.h>
#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>
#include <rig/BodyLogic.h>
#include <rig/BodyGeometry.h>
#include <nls/geometry/Mesh.h>
#include <nls/geometry/LodGeneration.h>
#include <nrr/VertexWeights.h>
#include <dna/Reader.h>
#include <dna/Writer.h>

#include <memory>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class BodyShapeEditor
{
public:
    class State;

    enum class BodyAttribute
    {
        Skeleton,
        Shape,
        Both
    };

public:
    ~BodyShapeEditor();
    BodyShapeEditor();

    void SetThreadPool(const std::shared_ptr<TaskThreadPool>& threadPool);

    void Init(const dna::Reader* reader,
              dna::Reader* InCombinedBodyArchetypeDnaReader,
              const std::vector<std::map<std::string, std::map<std::string, float>>>& JointSkinningWeightLodPropagationMap,
              const std::vector<int>& maxSkinWeightsPerVertexForEachLod = { 12, 8, 4, 4},
              std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData = nullptr);
    void Init(std::shared_ptr<BodyLogic<float>> BodyLogic,
              std::shared_ptr<BodyGeometry<float>> CombinedBodyArchetypeGeometry,
              std::shared_ptr<BodyGeometry<float>> BodyGeometry,
              av::ConstArrayView<Contour> contours,
              const std::vector<std::map<std::string, std::map<std::string, float>>>& JointSkinningWeightLodPropagationMap,
              const std::vector<int>& maxSkinWeightsPerVertexForEachLod = { 12, 8, 4, 4 },
              std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData = nullptr,
              const std::map<std::string, std::pair<int, int>>& helperJointMap = {},
              const std::map<std::string, VertexWeights<float>>& partWeights = {});

    void SetBodyToCombinedMapping(int lod, av::ConstArrayView<int> bodyToCombinedMapping);
    av::ConstArrayView<int> GetBodyToCombinedMapping(int lod = 0) const;

    int NumLODs() const;

    void EvaluateConstraintRange(const State& state, av::ArrayView<float> MinValues, av::ArrayView<float> MaxValues) const;

    std::shared_ptr<State> CreateState() const;

    void UpdateState(State& State, const Eigen::VectorXf& Pose) const;
    void UpdateState(State& State) const;

    //! Evaluate the state and update the meshes
    void EvaluateState(State& State) const;

    //! Estimate Gui from Raw controls
    void UpdateGuiFromRawControls(State& state) const;

    std::shared_ptr<State> RestoreState(trio::BoundedIOStream* InputStream);
    void DumpState(const State& State, trio::BoundedIOStream* OutputStream);

    void Solve(State& State, float priorWeight = 1.0f, const int iterations = 2) const;

    struct FitToTargetOptions {
        float regularization{0};
        bool optimizeEdges{false};
    };

    //! Template2MH - @returns raw controls
    Eigen::VectorXf SolveForTemplateMesh(const Mesh<float>& TargetMesh, const FitToTargetOptions& fitToTargetOptions);

    //! Template2MH including - @returns guis controls
    Eigen::VectorXf SolveForTemplateMesh(av::ConstArrayView<int> indices, const Eigen::Matrix<float, 3, -1>& targets, float regularization, int iterations);


    void UpdateContourPoints(State& State) const;
    void StateToDna(const State& State, dna::Writer* InOutDnaWriter) const;
    void SetCustomGeometryToState(State& state, std::shared_ptr<const BodyGeometry<float>> Geometry, bool Fit);

    //! Get mixer names
    const std::vector<std::string>& GetMixerNames() const;

    //! Select mixer body
    void SelectMixerBody(State& State, int idx);
    //! calculate the skinning weights for the supplied body state at each lod; the body must have a mixer component present for this to work
    void GetVertexInfluenceWeights(const State& state, std::vector<SparseMatrix<float>>& vertexInfluenceWeights) const;
    
    //! get the maximum number of skin weights for each joint at each LOD of the combined body model (by default this is set to 12, 8, 4, 4)
    const std::vector<int>& GetMaxSkinWeights() const;
    //! set the maximum number of skin weights for each joint at each LOD of the combined body model
    void SetMaxSkinWeights(const std::vector<int>& MaxSkinWeights);

    int GetJointIndex(const std::string& JointName) const;

    //! @returns the region names
    std::vector<std::string> GetRegionNames() const;

    //! Blends the mixer body
    bool Blend(State& state, int RegionIndex, const std::vector<std::pair<float, const State*>>& States, BodyAttribute Type);

private:
    void UpdateHelperJoints(const Eigen::Matrix<float, 3, -1>& vertices, std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& worldMatrices) const;

private:
    struct Private;
    Private* m;
};

class BodyShapeEditor::State
{
private:
    State();

public:
    ~State();
    State(const State&);

    const Mesh<float>& GetMesh(int lod) const;
    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& GetJointWorldMatrices() const;
    const Eigen::VectorX<float>& GetNamedConstraintMeasurements() const;
    const Eigen::VectorX<float>& GetPose() const;

    av::ConstArrayView<float> GetContourVertices(int ConstraintIndex) const;

    av::ConstArrayView<int> GetVertexPositionConstraintIndices() const;
    av::ConstArrayView<float> GetVertexPositionConstraintTargets() const;

    void AddCircumferenceLength(av::StringView Name, int VertexIndex, float NormalX, float NormalY, float NormalZ, int NumRays = 32);
    void AddSampledLineLength(av::StringView Name, av::ConstArrayView<int> VertexIndices, float NormalX, float NormalY, float NormalZ, int NumRays = 32);
    void AddIndexedLineLength(av::StringView Name, av::ConstArrayView<int> VertexIndices);
    void AddAxisLength(av::StringView Name, int VertexIndexA, int VertexIndexB);
    void AddSemanticConstraint(av::StringView Name, av::ConstArrayView<float> weights);

    void Reset();

    int GetConstraintNum() const;
    av::StringView GetConstraintName(int ConstraintIndex) const;

    bool GetConstraintTarget(int ConstraintIndex, float& OutTarget) const;
    void SetConstraintTarget(int ConstraintIndex, float Target);
    void RemoveConstraintTarget(int ConstraintIndex);

    void SetVertexPositionConstraint(int VertexIndex, float X, float Y, float Z, float Weight = 1.0f);
    void RemoveVertexPositionConstraint(int VertexIndex);

    void SetParameterTargetOverride(av::ConstArrayView<int> ParameterIndices, av::ConstArrayView<float> ParameterTargets);

    float VertexDeltaScale() const;
    void SetVertexDeltaScale(float VertexDeltaScale);

    void SetSymmetry(const bool sym);
    bool GetSymmetric() const;
    void SetFineTune(const bool tune);
    bool GetFineTune() const;
    void SetUseMixer(bool useMixer);
    bool GetUseMixer() const;
    void SetSemanticWeight(float weight);
    float GetSemanticWeight();

public:
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    State& operator=(const State&) = delete;

private:
    friend BodyShapeEditor;
    struct Private;
    Private* m;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
