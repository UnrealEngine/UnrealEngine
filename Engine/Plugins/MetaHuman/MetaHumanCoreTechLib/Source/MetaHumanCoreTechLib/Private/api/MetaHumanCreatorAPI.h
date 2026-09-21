// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Defs.h"

#include <carbon/Math.h>

#include <map>
#include <memory>
#include <stdint.h>
#include <string>
#include <vector>

namespace dna
{
class Reader;
class Writer;
} // namespace dna

namespace trio
{
class BoundedIOStream;
} // namespace trio

namespace TITAN_NAMESPACE
{
template <class T> class PatchBlendModel;
template <class T> class MeshLandmarks;
template <class T> class VertexWeights;
}

namespace TITAN_API_NAMESPACE
{

enum class AlignmentOptions
{
    None,
    Translation,
    RotationTranslation,
    ScalingTranslation,
    ScalingRotationTranslation
};

//! The head parts of the STANDARD MetaHuman mesh layout. Legacy vocabulary; other layouts declare their own
//! DNA mesh indices and use the index-based accessors. Asserted against the mirror of this enum in
//! MetaHumanCharacterIdentity.h, so the two must stay in the same order.
enum class HeadFitToTargetMeshes
{
    Head,
    LeftEye,
    RightEye,
    Teeth
};

class MetaHumanCreatorAPI : public std::enable_shared_from_this<MetaHumanCreatorAPI>
{

public:
    class State;
    class Settings;

public:
    TITAN_API ~MetaHumanCreatorAPI();
    MetaHumanCreatorAPI(MetaHumanCreatorAPI&&) = delete;
    MetaHumanCreatorAPI(const MetaHumanCreatorAPI&) = delete;
    MetaHumanCreatorAPI& operator=(MetaHumanCreatorAPI&&) = delete;
    MetaHumanCreatorAPI& operator=(const MetaHumanCreatorAPI&) = delete;

    static std::shared_ptr<MetaHumanCreatorAPI> TITAN_API CreateMHCApi(
        dna::Reader* InDnaReader,
        const char* InMhcDataPath,
        int numThreads = -1,
        dna::Reader* InBodyDnaReader = nullptr);

    void TITAN_API SetNumThreads(int numThreads);
    int TITAN_API GetNumThreads() const;

    std::shared_ptr<State> TITAN_API CreateState() const;

    const std::vector<int> TITAN_API& GetVertexSymmetries() const;

    const std::vector<std::string> TITAN_API& GetExpressionNames() const;

    //! @returns all region names
    TITAN_API const std::vector<std::string>& GetRegionNames() const;

    int TITAN_API NumVertices() const;
    
    //! @returns LOD 0 triangle indices
    Eigen::Matrix<int, 3, -1> TITAN_API GetLod0TriangleIndices() const;

    //! @returns the face-only PatchBlendModel (reduced to face mesh vertices only, no teeth/eyes)
    std::shared_ptr<TITAN_NAMESPACE::PatchBlendModel<float>> TITAN_API GetFacePatchBlendModel() const;
	
	//! @returns the landmarks used for face landmark tracking 
    std::shared_ptr<TITAN_NAMESPACE::MeshLandmarks<float>> TITAN_API GetFaceTrackingLandmarks() const;

    //! @returns the named vertex-weight mask loaded from the MHC config (e.g. "body_blend"),
    //! or nullptr if not present. Indexed against the face patch blend model's vertex layout
    //! (shares indices with the combined BSE mesh).
    TITAN_API const TITAN_NAMESPACE::VertexWeights<float>* GetMask(const std::string& name) const;

    bool TITAN_API Evaluate(const State& State, float* OutVertices) const;

    //! Evaluates the state and sets all joints and vertices that are defined by the dna
    bool TITAN_API Evaluate(const State& State, Eigen::Matrix<float, 3, -1>& OutVertices) const;

    //! Computes the normals for all meshes and stores it to @p OutNormals
    bool TITAN_API EvaluateNormals(const State& State, const Eigen::Matrix<float, 3, -1>& InVertices, Eigen::Matrix<float, 3, -1>& OutNormals, const std::vector<Eigen::Ref<const Eigen::Matrix<float, 3, -1>>>& InBodyNormals) const;

    bool TITAN_API GetVertex(const float* InVertices, int DNAMeshIndex, int DNAVertexIndex, float OutVertexXYZ[3]) const;

    //! Gets the mesh vertices @p OutVertices based on @p InVertices (as calculated by @see Evaluate())
    bool TITAN_API GetMeshVertices(const float* InVertices, int DNAMeshIndex, Eigen::Matrix<float, 3, -1>& OutVertices) const;

    //! Gets the joint positions @p OutBindPose based on @p InVertices (as calculated by @see Evaluate())
    bool TITAN_API GetBindPose(const float* InVertices, Eigen::Matrix<float, 3, -1>& OutBindPose) const;

    //! Gets the state parameters @p OutParameters based on @p State
    bool TITAN_API GetParameters(const State& State, Eigen::VectorXf& OutParameters) const;

    //! Sets the state parameters @p InParameters into @p State
    bool TITAN_API SetParameters(State& State, const Eigen::VectorXf& InParameters) const;
    
    //! Gets the model identifier
    bool TITAN_API GetModelIdentifier(const State& State, std::string& OutIdentifier) const;

    //! @returns all available presets
    std::vector<std::string> TITAN_API GetPresetNames() const;

    //! adds state @p State as preset with name @p PresetName
    bool TITAN_API AddPreset(const std::string& PresetName, std::shared_ptr<const State>& State);

    //! remove preset @p PresetName from the list
    bool TITAN_API RemovePreset(const std::string& PresetName);

    int TITAN_API NumHFVariants() const;

    //! @return types of variants e.g. eyelashes or teeth
    std::vector<std::string> TITAN_API GetVariantTypes() const;

    //! @return get name of variants for a certain variant type
    std::vector<std::string> TITAN_API GetVariantNames(const std::string& variantType) const;

    //! Convert the current face state to DNA. Note that this does NOT currently include the updated skinning weights which should be generated post auto-rigging using func UpdateFaceSkinningWeightsFromBody
    bool TITAN_API StateToDna(const State& State, dna::Writer* InOutDnaWriter) const;

    bool TITAN_API CopyBodyJointsToFace(const dna::Reader* InBodyDnaReader, const dna::Reader* InFaceDnaReader, dna::Writer* InOutDnaWriter, bool bUpdateDescendentJoints) const;

    bool TITAN_API AddRbfControlsFromReference(dna::Reader* InReferenceDnaReader, dna::Reader* InTargetDnaReader, dna::Writer* InOutDnaWriter) const;

    //! Update the face skinning weights from the combined body, such that the skinning weights exactly match those of the body at the neck seam and are blended between body and head in the neck region;
    //! weights should be provided for each lod as a pair of number of combined model vertices at that lod and triplets from a sparse joint influence matrix
    bool TITAN_API UpdateFaceSkinWeightsFromBody(const std::vector<std::pair<int, std::vector<Eigen::Triplet<float>>>>& InCombinedBodySkinWeights, const dna::Reader* InFaceDnaReader, dna::Writer* InOutDnaWriter) const;

    //! Selects a vertex from @p Vertices based on the ray defined by @p Origin and @p Direction.
    int TITAN_API SelectVertex(const Eigen::Matrix<float, 3, -1>& Vertices, const Eigen::Vector3f& Origin, const Eigen::Vector3f& Direction) const;

    //! @returns the neck region index
    int TITAN_API GetNeckRegionIndex() const;

    //! Returns a view of the neck falloff mask
	TITAN_API const std::vector<std::pair<int, float>>& GetNeckFalloffMask() const;

    //! Number of meshes in the archetype geometry.
    int TITAN_API NumMeshes() const;

    //! Name of the archetype's mesh at the given index, or empty when the index is out of range.
    std::string TITAN_API GetMeshName(int InDnaMeshIndex) const;

    //! Get the number of vertices for the supplied DNA mesh index at LOD 0; -1 when out of range.
    int TITAN_API GetNumLOD0MeshVertices(int InDnaMeshIndex) const;

    //! As above, for the standard MetaHuman layout only. Returns -1 for a part that layout does not carry.
    int TITAN_API GetNumLOD0MeshVertices(HeadFitToTargetMeshes InMeshType) const;

private:
    MetaHumanCreatorAPI();

    struct Private;
    Private* m {};
};

class MetaHumanCreatorAPI::State
{
public:
    enum class FaceAttribute
    {
        Proportions,
        Features,
        Both
    };

public:
    TITAN_API ~State();
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    State& operator=(const State&) = delete;

    TITAN_API std::shared_ptr<State> Clone() const;

    TITAN_API int NumGizmos() const;
    TITAN_API bool EvaluateGizmos(const float* InVertices, float* OutGizmos) const;

    TITAN_API int NumLandmarks() const;
    TITAN_API bool EvaluateLandmarks(const float* InVertices, float* OutLandmarks) const;

    //! Update the underlying dmt model
    TITAN_API bool UpdateDmt();

    //! Reset the model to the mean
    TITAN_API bool Reset(bool resetBody = false);

    struct BlendOptions
    {
        FaceAttribute Type = FaceAttribute::Both;
        bool bBlendSymmetrically { true };
        bool bBlendRelativeTranslation { false };
    };

    //! Reset a region using @p alpha as a blend factor (1.0 will do a full reset). @p Type defines whether proportions, features, or both are reset.
    TITAN_API bool ResetRegion(int GizmoIndex, float Alpha, const BlendOptions& InBlendOptions);

    /**
     *  Blend region @p GizmoIndex (all regions besides neck if -1) to @p States.
     * @p Type defines whether proportions, features, or both are blended.
     */
    TITAN_API bool Blend(int GizmoIndex, const std::vector<std::pair<float, const State*>>& States, const BlendOptions& InBlendOptions);

    TITAN_API bool Randomize(float magnitude);

    TITAN_API bool SelectPreset(int GizmoIndex, const std::string& PresetName, const BlendOptions& InBlendOptions);

    TITAN_API bool BlendPresets(int GizmoIndex, const std::vector<std::pair<float, std::string>>& alphaAndPresetNames, const BlendOptions& InBlendOptions);

    struct FitToTargetOptions
    {
        //! alignment when fitting meshes or a dna file
        AlignmentOptions alignmentOptions { AlignmentOptions::ScalingRotationTranslation };
    };


#ifdef _MSC_VER
    // disabling warning about padded structure
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

    struct FitToTargetResult
    {
        Eigen::Matrix4f transform;
        float scale;
    };


#ifdef _MSC_VER
#pragma warning(pop)
#endif


    TITAN_API bool FitToTarget(const float* InVertices, int NumVertices);

    TITAN_API bool FitToTarget(const std::map<int, Eigen::Ref<const Eigen::Matrix<float, 3, -1>>>& InVertices, const FitToTargetOptions& options, FitToTargetResult* result = nullptr, bool useStabModel = true);

    TITAN_API bool FitToTarget(const dna::Reader* InDnaReader, const FitToTargetOptions& option, FitToTargetResult* result = nullptr);

    TITAN_API bool FitToTarget(const Eigen::Matrix<float, 3, -1>& InBodyVertices, const FitToTargetOptions& options);

    //! Extract the head-mesh vertex block from a combined body vertex array.
    TITAN_API bool GetHeadPartVerticesFromBody(const Eigen::Matrix<float, 3, -1>& InBodyVertices, Eigen::Matrix<float, 3, -1>& OutHeadVertices) const;

    //! Adapt the neck by blending the vertex delta to zero. Does not do anything if the vertex delta of the neck seam is alerady zero.
    TITAN_API bool AdaptNeck();

    /**
     * Capture a runtime residual delta between @p targetFaceVertices and the face mesh
     * the current state evaluates to, so subsequent Evaluate() calls land on the target.
     *
     * @param targetFaceVertices  3 x numFaceVertices, in canonical face DNA topology, in
     *                            the same scaled output space that Evaluate produces.
     *                            Caller is responsible for slicing combined-body topology
     *                            down to the face range before calling.
     *
     * Subsequent Evaluate() calls add @c scale * delta on top of the regular pipeline.
     * Calling Calculate again replaces (does not accumulate) the delta. The delta is
     * captured against the *current* face state - if the caller mutates face state
     * afterwards the delta becomes stale until Reset / Calculate is called again.
     * Runtime-only - not serialized.
     */
    TITAN_API bool CalculateM2MHDelta(const Eigen::Matrix<float, 3, -1>& targetFaceVertices);
	
	//! Calculate targetFaceVertices from body vertices and calculates M2MH Delta
	TITAN_API bool CalculateM2MHDeltaFromBodyVertices(const Eigen::Matrix<float, 3, -1>& InBodyVertices);

    //! Clear the M2MH residual delta. Does not change face PCA / per-patch state.
    TITAN_API void ResetM2MHDelta();

    //! Runtime-only scale applied to the M2MH delta during Evaluate. Not serialized.
    TITAN_API void SetM2MHDeltaScale(float scale);
	
	//! Get scale applied to the M2MH delta.
	TITAN_API float GetM2MHDeltaScale() const;

    /**
     * Runtime toggle: when @p enabled is false, UpdateCombinedState skips the bodyState
     * merge so combinedState mirrors faceState (face-only render). Use during M2MH /
     * preview flows where the body-side contribution should be temporarily ignored.
     * Defaults to true; not serialized.
     */
    TITAN_API void SetEvaluateBodyState(bool enabled);

    TITAN_API bool HasGizmo(int GizmoIndex) const;

    struct TranslateGizmoOptions
    {
        bool bSymmetric { true };
        bool bEnforceBounds { true };
        float BBoxSoftBound { 0.2f };
        float BBoxReduction { 0.2f };
    };
    TITAN_API bool TranslateGizmo(int GizmoIndex, const float DeltaXYZ[3], bool bInSymmetric);
    TITAN_API bool TranslateGizmo(int GizmoIndex, const float DeltaXYZ[3], const TranslateGizmoOptions& InTranslateGizmoOptions);

    struct GizmoPositionOptions
    {
        bool bSymmetric { true };
        bool bEnforceBounds { true };
        float BBoxReduction { 0.2f };
    };
    TITAN_API bool SetGizmoPosition(int InGizmoIndex, const float InPosition[3], const GizmoPositionOptions& InGizmoPositionOptions);
    TITAN_API bool GetGizmoPosition(int InGizmoIndex, float OutPosition[3]) const;
    /**
     * Get the bounds of the gizmo
     * @param [in] InBBoxReduction      How much to reduce the bounding box ratio.
     * @param [in] bInExpandToCurrent   Whether to expand the bounds to include the current gizmo position
     */
    TITAN_API bool GetGizmoPositionBounds(int InGizmoIndex, float OutMinPosition[3], float OutMaxPosition[3], float InBBoxReduction, bool bInExpandToCurrent) const;

    struct GizmoRotationOptions
    {
        bool bSymmetric { true };
        bool bEnforceBounds { true };
    };
    TITAN_API bool SetGizmoRotation(int GizmoIndex, const float Eulers[3], bool bInSymmetric);
    TITAN_API bool SetGizmoRotation(int GizmoIndex, const float Eulers[3], const GizmoRotationOptions& InGizmoRotationOptions);
    TITAN_API bool GetGizmoRotation(int GizmoIndex, float Euler[3]) const;
    TITAN_API bool GetGizmoRotationBounds(int InGizmoIndex, float OutMinEuler[3], float OutMaxEuler[3], bool bInExpandToCurrent) const;

    struct GizmoScalingOptions
    {
        bool bSymmetric { true };
        bool bEnforceBounds { true };
    };
    TITAN_API bool SetGizmoScale(int GizmoIndex, float scale, bool bInSymmetric);
    TITAN_API bool SetGizmoScale(int GizmoIndex, float scale, const GizmoScalingOptions& InGizmoScalingOptions);
    TITAN_API bool GetGizmoScale(int GizmoIndex, float& scale) const;
    TITAN_API bool GetGizmoScaleBounds(int GizmoIndex, float& OutMinScale, float& OutMaxScale, bool bInExpandToCurrent) const;

    TITAN_API bool SetGlobalScale(float scale);

    TITAN_API bool GetGlobalScale(float& scale) const;

    TITAN_API bool SetFaceScale(float scale);

    TITAN_API bool GetFaceScale(float& scale) const;

    TITAN_API bool TranslateLandmark(int LandmarkIndex, const float DeltaXYZ[3], bool bInSymmetric);

    TITAN_API bool AddLandmark(int VertexIndex);

    TITAN_API bool HasLandmark(int VertexIndex) const;

    TITAN_API bool RemoveLandmark(int LandmarkIndex);

    TITAN_API int SelectFaceVertex(const Eigen::Vector3f& InOriginXYZ, const Eigen::Vector3f& InDirectionXYZ, Eigen::Vector3f& OutVertex, Eigen::Vector3f& OutNormal) const;

    /*
     * Serialize the state to a string.
     * IMPORTANT: variants, expressions, HF variant, face scale and global scale are not currently serialized; we may address this in future
     */
    TITAN_API bool Serialize(std::string& OutArchive) const;

    /*
     * Serialize the state to a stream.
     * IMPORTANT: variants, expressions, HF variant, face scale and global scale are not currently serialized; we may address this in future
     */
    TITAN_API bool Serialize(trio::BoundedIOStream* OutputStream) const;

    TITAN_API bool Deserialize(const std::string& InArchive);
    TITAN_API bool Deserialize(trio::BoundedIOStream* InputStream);

    TITAN_API const std::shared_ptr<const Settings>& GetSettings() const;

    TITAN_API void SetSettings(const std::shared_ptr<Settings>& settings);

    TITAN_API bool SetExpressionActivations(const std::map<std::string, float>& expressionActivations);

    TITAN_API bool ResetNeckExclusionMask();

    //! Update the face state base on the body bind pose and body "face" vertices (face vertices in the combined body/face model)
    TITAN_API bool SetBodyJointsAndBodyFaceVertices(const float* InBodyBindPoses, const float* InBodyVertices);

    //! Set high frequency variant @p HFIndex. Disable HF if @p HFIndex < 0
    TITAN_API bool SetHFVariant(int HFIndex);
    TITAN_API int GetHFVariant() const;

    //! Set values for variant @p VariantType. Set VariantValues to nullptr to clear the variants.
    TITAN_API bool SetVariant(const std::string& VariantType, const float* VariantValues);

    TITAN_API bool GetVariant(const std::string& VariantType, float* VariantValues) const;

    //! Calibrate expressions based on the Neutral state
    TITAN_API bool Calibrate();

    //! Dump all data required for auto rigging to local directory @p directoryName
    TITAN_API bool DumpDataForAR(const std::string& directoryName) const;

    TITAN_API int GetSerializationVersion() const;

private:
    State();
    State(const State&);

    struct Private;
    Private* m {};

private:
    friend class MetaHumanCreatorAPI;
};

class MetaHumanCreatorAPI::Settings
{
public:
    TITAN_API Settings();
    TITAN_API ~Settings();
    Settings(Settings&&) = delete;
    Settings& operator=(Settings&&) = delete;
    Settings& operator=(const Settings&) = delete;

    TITAN_API std::shared_ptr<Settings> Clone() const;

    TITAN_API float GlobalVertexDeltaScale() const;
    TITAN_API void SetGlobalVertexDeltaScale(float globalVertexDeltaScale);

    TITAN_API float RegionVertexDeltaScale(int patchId) const;
    TITAN_API void SetRegionVertexDeltaScale(int patchId, float vertexDeltaScale);

    TITAN_API bool GenerateAssetsAndEvaluateAllLODs() const;
    TITAN_API void SetGenerateAssetsAndEvaluateAllLODs(bool bGenerateAssetsAndEvaluateAllLODs);

    TITAN_API bool DmtWithSymmetry() const;
    TITAN_API void SetDmtWithSymmetry(bool isDmtWithSymmetry);

    TITAN_API float DmtPcaThreshold() const;
    TITAN_API void SetDmtPcaThreshold(float DmtPcaThreshold);

    TITAN_API float DmtRegularization() const;
    TITAN_API void SetDmtRegularization(float bInDmtRegularization);

    TITAN_API bool DmtStabilizeFixLandmarks() const;
    TITAN_API void SetDmtStabilizeFixLandmarks(bool bInDmtStabilizeFixLandmarks);

    TITAN_API bool LockFaceScale() const;
    TITAN_API void SetLockFaceScale(bool lockFaceScale);

    TITAN_API bool LockBodyFaceState() const;
    TITAN_API void SetLockBodyFaceState(bool lockBodyState);

    TITAN_API bool UpdateBodyJointsInEvaluation() const;
    TITAN_API void SetUpdateBodyJointsInEvaluation(bool updateBodyJoints);

    TITAN_API bool UpdateFaceSurfaceJointsInEvaluation() const;
    TITAN_API void SetUpdateFaceSurfaceJointsInEvaluation(bool updateFaceSurfaceJoints);

    TITAN_API bool UpdateFaceVolumetricJointsInEvaluation() const;
    TITAN_API void SetUpdateFaceVolumetricJointsInEvaluation(bool updateFaceVolumetricJoints);

    TITAN_API bool UpdateBodySurfaceJointsInEvaluation() const;
    TITAN_API void SetUpdateBodySurfaceJointsInEvaluation(bool updateFaceSurfaceJoints);

    //Used for restoring old states as they were dependent on body state
    TITAN_API bool UseCompatibilityEvaluation() const;
    //Used for restoring old states as they were dependent on body state
    TITAN_API void SetUseCompatibilityEvaluation(bool useCompatibilityEvaluation);


    TITAN_API bool UseScaleInBodyFit() const;
    TITAN_API void SetUseScaleInBodyFit(bool useScaleInBodyFit);

    TITAN_API float BodyFitRegularization() const;
    TITAN_API void SetBodyFitRegularization(float bodyFitRegularization);

    TITAN_API bool UseCanoncialBodyInEvaluation() const;
    TITAN_API void SetUseCanonicalBodyInEvaluation(bool useCanconicalBodyInEvaluation);

    TITAN_API float GlobalHFScale() const;
    TITAN_API void SetGlobalHFScale(float Scale);

    TITAN_API float RegionHfScale(int patchId) const;
    TITAN_API void SetRegionHfScale(int patchId, float vertexDeltaScale);

    TITAN_API int HFIterations() const;
    TITAN_API void SetHFIterations(int Iterations);

private:
    Settings(const Settings&);

    struct Private;
    Private* m {};

private:
    friend class MetaHumanCreatorAPI;
};

} // namespace TITAN_API_NAMESPACE
