// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "bodyshapeeditor/BodyJointEstimator.h"
#include <carbon/utils/TaskThreadPool.h>
#include <bodyshapeeditor/BodyMeasurement.h>
#include <trio/Stream.h>
#include <carbon/common/Defs.h>
#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>
#include <rig/BodyLogic.h>
#include <rig/BodyGeometry.h>
#include <nls/geometry/Affine.h>
#include <rig/RigLogic.h>
#include <nls/geometry/Mesh.h>
#include <nls/geometry/LodGeneration.h>
#include <nrr/VertexWeights.h>
#include <nrr/PatchBlendModel.h>
#include <nls/utils/ConfigurationParameter.h>
#include <dna/Reader.h>
#include <dna/Writer.h>

#include <memory>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class JsonElement;

struct Constraint2D
{
    Eigen::Vector2f screenPosition;  // Normalized screen coords [-1,1]
    int index = -1;                        // Joint or vertex index
    bool isJoint = false;
    float weight = 1.0f;
};

// <projection matrix, list of constraints>
using ViewportConstraints2D = std::pair<Eigen::Matrix4f, std::vector<Constraint2D>>;

template <class T> class Mesh;
template <class T> class LandmarkConstraints2D;

struct SolveTarget {
    std::shared_ptr<const Mesh<float>> targetMesh;
    std::vector<std::pair<int, Eigen::Vector3f>> keypointCorrespondences;
    std::vector<std::pair<int, Eigen::Vector3f>> jointCorrespondences;
    std::vector<ViewportConstraints2D> viewportConstraints2D;
    std::shared_ptr<LandmarkConstraints2D<float>> landmarkConstraints2D;

    bool HasTargetMesh() const { return targetMesh != nullptr; }
};

class BodyShapeEditor
{
public:
    class State;

    struct Keypoint
    {
        int index = 0;
        std::string name;
    };

    enum class BodyAttribute
    {
        Skeleton,
        Shape,
        Both
    };

public:
    ~BodyShapeEditor();
    BodyShapeEditor();

    BodyShapeEditor(const BodyShapeEditor& other) = delete;
    BodyShapeEditor(BodyShapeEditor&& other) = delete;
    BodyShapeEditor& operator=(const BodyShapeEditor& other) = delete;
    BodyShapeEditor& operator=(BodyShapeEditor&& other) = delete;

    void SetThreadPool(const std::shared_ptr<TaskThreadPool>& threadPool);

    void Init(const dna::Reader* reader,
              trio::BoundedIOStream* rbfModelStream,
              trio::BoundedIOStream* skinModelStream,
              dna::Reader* InCombinedBodyArchetypeDnaReader,
              const std::vector<std::map<std::string, std::map<std::string, float>>>& JointSkinningWeightLodPropagationMap,
              const std::vector<int>& maxSkinWeightsPerVertexForEachLod = { 12, 8, 8, 4},
              std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData = nullptr);
    void Init(std::shared_ptr<BodyLogic<float>> BodyLogic,
              std::shared_ptr<BodyGeometry<float>> CombinedBodyArchetypeGeometry,
              std::shared_ptr<RigLogic<float>> CombinedBodyRigLogic,
              std::shared_ptr<BodyGeometry<float>> BodyGeometry,
              av::ConstArrayView<BodyMeasurement> contours,
              const std::vector<std::map<std::string, std::map<std::string, float>>>& JointSkinningWeightLodPropagationMap,
              const std::vector<int>& maxSkinWeightsPerVertexForEachLod = { 12, 8, 8, 4 },
              std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData = nullptr,
              const std::map<std::string, VertexWeights<float>>& partWeights = {});

    void SetFittingVertexIDs(const std::vector<int>& vertexIds);

    void SetNeckSeamVertexIDs(const std::vector<std::vector<int>>& vertexIds);

    void SetBodyToCombinedMapping(int lod, const std::vector<int>& bodyToCombinedMapping);

    const std::vector<int>& GetBodyToCombinedMapping(int lod = 0) const;

    int NumLODs() const;

    void EvaluateConstraintRange(const State& state, av::ArrayView<float> MinValues, av::ArrayView<float> MaxValues, bool bScaleWithHeight) const;

    std::shared_ptr<State> CreateState() const;

    //! Evaluate the state and update the meshes
    void EvaluateState(State& State) const;

    std::shared_ptr<BodyLogic<float>> GetBodyLogic() const;

    const std::vector<std::string>& GetGuiControlNames() const;
    const std::vector<std::string>& GetRawControlNames() const;

    //! Estimate Gui from Raw controls
    void UpdateGuiFromRawControls(State& state) const;

    std::shared_ptr<State> RestoreState(trio::BoundedIOStream* InputStream);
    void DumpState(const State& State, trio::BoundedIOStream* OutputStream);

    void Solve(State& State, float priorWeight = 1.0f, const int iterations = 2) const;

    struct FitToTargetOptions {
        int iterations = 20;
        float epsilon1 = 1e-3;
        float epsilon2 = 1e-3;
    };

    using IterationFunc = std::function<void(const Eigen::Matrix<float, 3, -1>&, const Eigen::Matrix<float, 3, -1>&, int, float, std::vector<Eigen::Transform<float, 3, Eigen::Affine>>)>;
    Vector<float> SolveForTemplateMesh(State& State, const Eigen::Ref<const Eigen::Matrix<float, 3, -1>>& InVertices, const FitToTargetOptions& fitToTargetOptions, av::ConstArrayView<float> inJointRotations = {}, Eigen::VectorXf vertexWeightsOverride = {}, 
    IterationFunc func = [](const Eigen::Matrix<float, 3, -1>&,
						const Eigen::Matrix<float, 3, -1>&,
                        int,
                        float,
                        std::vector<Eigen::Transform<float, 3, Eigen::Affine>>) {} );

    struct SolveConfiguration {
        Configuration body;
        Configuration face;
        Configuration refinement;
        Eigen::VectorXf vertexMask;
        Eigen::VectorXf jointMask;
        Eigen::VectorXf faceIcpMask;

        SolveConfiguration();
        SolveConfiguration(Configuration body, Configuration face, Configuration refinement);
    };


    static Configuration CreateBodySolveConfig();
    static Configuration CreateFaceSolveConfig();
    static Configuration CreateRefinementConfig();

	CARBON_SUPRESS_MS_WARNING(4324)
    struct FacePlaneResult
    {
        Camera<float> camera;
        Eigen::Vector3f centroid = Eigen::Vector3f::Zero();
        Eigen::Vector3f normal = Eigen::Vector3f::Zero();
        float radius = 0;
        std::vector<Eigen::Vector3f> positions;
        bool valid = false;
    };
	CARBON_REENABLE_MS_WARNING

    static Camera<float> ComputeCameraFromLandmarks(const std::vector<Eigen::Vector3f>& positions, int imageWidth = 1024, int imageHeight = 1024);
    static FacePlaneResult ComputeCameraFromLandmarksEx(const std::vector<Eigen::Vector3f>& positions, int imageWidth = 1024, int imageHeight = 1024);
    static Camera<float> ComputeOptimalLandmarkCamera(
        const LandmarkConstraints2D<float>& landmarks,
        const Mesh<float>& targetMesh,
        const Eigen::Vector3f& targetOffset = Eigen::Vector3f::Zero());
    static FacePlaneResult ComputeOptimalLandmarkCameraEx(
        const LandmarkConstraints2D<float>& landmarks,
        const Mesh<float>& targetMesh,
        const Eigen::Vector3f& targetOffset = Eigen::Vector3f::Zero(),
        const AABBTree<float>* aabbTree = nullptr);
    int GetNumFaceVertices() const;

    void SetFacePatchBlendModel(std::shared_ptr<PatchBlendModel<float>> facePatchModel);

    Eigen::Vector3f GetModelMeshExtents() const;

    bool SetTargetScaleAndRigidSolve(State& state,
        const Eigen::Matrix<float, 3, -1>& targetVertices,
        const SolveConfiguration& options);

    Vector<float> SolveForArbitraryMeshWithICP(
        State& state,
        const SolveTarget& target,
        const SolveConfiguration& options,
        av::ConstArrayView<float> inJointRotations = {},
        const std::vector<int>& lockedControlIndices = {},
        IterationFunc iterationFunc = [](const Eigen::Matrix<float, 3, -1>&,
                                        const Eigen::Matrix<float, 3, -1>&,
                                        int,
                                        float,
                                        std::vector<Eigen::Transform<float, 3, Eigen::Affine>>) {} );

    void SolveFace(
        State& state,
        const SolveTarget& target,
        const SolveConfiguration& options,
        IterationFunc iterationFunc = [](const Eigen::Matrix<float, 3, -1>&,
                                       const Eigen::Matrix<float, 3, -1>&,
                                       int,
                                       float,
                                       std::vector<Eigen::Transform<float, 3, Eigen::Affine>>) {} );

    struct SolveStep {
        std::string name;
        std::string configPreset;
        std::vector<std::string> maskNames;
        std::vector<std::string> controlGroupNames;
        std::map<std::string, float> initialControls;
        bool runScale = false;
        bool runBody = true;
        bool runFace = false;
        bool runRefine = false;
        bool enabled = true;
    };

    static JsonElement SolveConfigurationToJson(const SolveConfiguration& cfg);
    static bool SolveConfigurationFromJson(SolveConfiguration& cfg, const JsonElement& json);

    static JsonElement ControlGroupsToJson(const std::map<std::string, std::vector<int>>& groups);
    static bool ControlGroupsFromJson(std::map<std::string, std::vector<int>>& groups, const JsonElement& json);

    static JsonElement PipelineToJson(const std::vector<SolveStep>& steps);
    static bool PipelineFromJson(std::vector<SolveStep>& steps, const JsonElement& json);

    static JsonElement PipelinePresetsToJson(const std::map<std::string, std::vector<SolveStep>>& pipelines);
    static bool PipelinePresetsFromJson(std::map<std::string, std::vector<SolveStep>>& pipelines, const JsonElement& json);

    void RunPipeline(
        State& state,
        const SolveTarget& target,
        const SolveConfiguration& defaultConfig,
        const std::vector<SolveStep>& steps,
        const std::map<std::string, SolveConfiguration>& configPresets,
        const std::map<std::string, VertexWeights<float>>& maskPresets,
        const std::map<std::string, std::vector<int>>& controlGroups,
        IterationFunc iterationFunc = [](const Eigen::Matrix<float, 3, -1>&,
                                        const Eigen::Matrix<float, 3, -1>&, int, float,
                                        std::vector<Eigen::Transform<float, 3, Eigen::Affine>>) {},
        std::function<void(int, int, bool, const std::string&)> progressFunc = [](int, int, bool, const std::string&) {});

    void RefineVertices(
        State& state,
        const SolveTarget& target,
        const SolveConfiguration& solveConfig);

    void SetNeutralJointRotations(State& state, av::ConstArrayView<float> inJointRotations);

    void VolumetricallyFitHandAndFeetJoints(State& state);

    void SetNeutralJointsTranslations(State& State, const Eigen::Ref<const Eigen::Matrix<float, 3, -1>>& InJoints);
    void SetNeutralMesh(State& State, const Eigen::Ref<const Eigen::Matrix<float, 3, -1>>& inMesh);
    
    void ResetPoseGuiControls(State& State);

    void ResetFaceState(State& State);

    const BodyJointEstimator& JointEstimator();

    void UpdateMeasurementPoints(State& State) const;

    void StateToDna(const State& State, dna::Writer* InOutDnaWriter, bool combinedBodyAndFace = false) const;

    int NumJoints() const;
    void GetNeutralJointTransform(const State& State, std::uint16_t JointIndex, Eigen::Vector3f& OutJointTranslation, Eigen::Vector3f& OutJointRotation) const;
    void GetNeutralJointTransform(const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& BindPoseMatrices, std::uint16_t JointIndex, Eigen::Vector3f& OutJointTranslation, Eigen::Vector3f& OutJointRotation) const;

    void SetCustomGeometryToState(State& state, std::shared_ptr<const BodyGeometry<float>> Geometry, bool Fit);

    //! calculate the skinning weights for the supplied body state at each lod; the body must have a skin weights pca present for this to work
    void GetVertexInfluenceWeights(const State& state, std::vector<SparseMatrix<float>>& vertexInfluenceWeights) const;

    //! get the maximum number of skin weights for each joint at each LOD of the combined body model (by default this is set to 12, 8, 8, 4)
    const std::vector<int>& GetMaxSkinWeights() const;
    //! set the maximum number of skin weights for each joint at each LOD of the combined body model
    void SetMaxSkinWeights(const std::vector<int>& MaxSkinWeights);

    int GetJointIndex(const std::string& JointName) const;

    //! @returns the region names
    const std::vector<std::string>& GetRegionNames() const;

    //! Blends the states
    bool Blend(State& state, int RegionIndex, const std::vector<std::pair<float, const State*>>& States, BodyAttribute Type);

    //! Calculate measurements on the combined body vertices
    bool GetMeasurements(Eigen::Ref<const Eigen::Matrix<float, 3, -1>> combinedBodyAndFaceVertices, Eigen::VectorXf& measurements, std::vector<std::string>& measurementNames) const;

    //! Calculate measurements on the body and face vertices
    bool GetMeasurements(Eigen::Ref<const Eigen::Matrix<float, 3, -1>> faceVertices, Eigen::Ref<const Eigen::Matrix<float, 3, -1>> bodyVertices, Eigen::VectorXf& measurements, std::vector<std::string>& measurementNames) const;

    //! Get the number of mesh vertices for LOD 0, either for the standalone body, or the combined body
    int GetNumLOD0MeshVertices(bool bInCombined) const;

    //! Get the mesh triangle indices for LOD
    const Eigen::Matrix<int, 3, -1>& GetMeshTriangles(int lod) const;

    //! Get the names of all available part weights (masks)
    std::vector<std::string> GetPartWeightNames() const;

    //! Get a specific part weight by name, returns nullptr if not found
    const VertexWeights<float>* GetPartWeight(const std::string& name) const;

    //! Get the list of default keypoints
    const std::vector<Keypoint>& GetKeypoints() const;

private:
    void UpdateSkinningAndRBF(const Eigen::VectorXf& rawControls, const Eigen::VectorXf& joints, std::shared_ptr<BodyGeometry<float>> poseLogic, std::shared_ptr<BodyLogic<float>> poseGeometry) const;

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
    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& GetJointBindMatrices() const;
    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& GetWorldMatrices() const;
    const Eigen::VectorX<float>& GetNamedConstraintMeasurements() const;
    const Eigen::VectorX<float>& GetCustomPose() const;
    Eigen::Matrix3Xf GetContourVertices(int ConstraintIndex) const;
    Eigen::Matrix3Xf GetContourDebugVertices(int ConstraintIndex) const;

    void Reset();

    int GetConstraintNum() const;
    const std::string& GetConstraintName(int ConstraintIndex) const;

    bool GetConstraintTarget(int ConstraintIndex, float& OutTarget) const;
    void SetConstraintTarget(int ConstraintIndex, float Target);
    void RemoveConstraintTarget(int ConstraintIndex);

    void SetVertexInfluenceWeights(const SparseMatrix<float>& vertexInfluenceWeights);

    float VertexDeltaScale() const;
    void SetVertexDeltaScale(float VertexDeltaScale);

    const Eigen::Matrix<float, 3, -1>& GetVertexDeltas() const;
    void SetVertexDeltas(const Eigen::Matrix<float, 3, -1>& vertexDeltas);

    void SetSymmetry(const bool sym);
    bool GetSymmetric() const;
    void SetSemanticWeight(float weight);
    float GetSemanticWeight();

    bool GetApplyFloorOffset() const;
    void SetApplyFloorOffset(bool floorOffset);

    bool GetEvaluatePose() const;
    void SetEvaluatePose(bool evaluatePose);

    void SetGuiControls(const Eigen::VectorXf& guiControls);
    const Eigen::VectorXf& GetGuiControls() const;
    const Eigen::VectorXf& GetRawControls() const;
    
    float GetUniformScale() const;
    void SetUniformScale(float scale);

    void SetLockedControlIndices(const std::vector<int>& indices);
    void ClearLockedControls();
    const std::vector<int>& GetLockedControlIndices() const;

    PatchBlendModel<float>::State* GetFaceState();
    const PatchBlendModel<float>::State* GetFaceState() const;

    float GetFaceBlend() const;
    void SetFaceBlend(float blend);

public:
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    State& operator=(const State&) = delete;

private:
    friend BodyShapeEditor;
    struct Private;
    std::unique_ptr<Private> m;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
