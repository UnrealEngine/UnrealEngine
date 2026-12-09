// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

    /**
     * Writes into @p InOutDnaWriter the vertex normals of every mesh of @p InDnaReader, computed as in EvaluateNormals but from the
     * DNA's own vertex positions, e.g. the refitted neutral of an autorig. The normals are written per vertex layout, so the DNA's
     * normal indexing is kept. @p InBodyNormals must be in the frame of the DNA up to scale; it may be empty (no neck seam copy).
     * Meshes whose vertex count differs from the archetype are left unchanged.
     */
    bool TITAN_API UpdateDnaNormals(const dna::Reader* InDnaReader, dna::Writer* InOutDnaWriter, const std::vector<Eigen::Ref<const Eigen::Matrix<float, 3, -1>>>& InBodyNormals) const;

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

    //! Convert the current face state to DNA. Note that this does NOT currently include the updated skinning weights which should be generated post auto-rigging using func UpdateFaceSkinWeightsFromBody
    bool TITAN_API StateToDna(const State& State, dna::Writer* InOutDnaWriter) const;

    //! @returns true when this build includes the autorigging pipeline, i.e. StateToFullRigDna can be used
    static bool TITAN_API IsAutoriggingAvailable();

    /**
     * Loads the autorigging database used by StateToFullRigDna. @p InAutorigDataPath contains
     * uemhc_rig_calibration_data.json (or, as made for autorig_service_v2, rig_calibration_data_description.json),
     * autorigging_configuration.json, refinement_template.json and optionally hf_database_description.json. The files
     * are read through the resource loader, so the host can provide them (e.g. from a UE pak). Its model version identifier must match the one of this API's model.
     * Loading takes the memory of all expression models, more with @p bBlendshapes; call UnloadAutorigging to release it.
     * Replaces a previously loaded autorigging database once the new one is loaded; on failure the previous one stays.
     */
    bool TITAN_API LoadAutorigging(const char* InAutorigDataPath, bool bBlendshapes = false);

    //! Releases the autorigging database loaded by LoadAutorigging; a StateToFullRigDna that is still running keeps it
    //! until it finishes
    void TITAN_API UnloadAutorigging();

    //! @returns true when an autorigging database is loaded
    bool TITAN_API IsAutoriggingLoaded() const;

    struct FullRigOptions
    {
        //! run expression refinement (lip/eye closure, collision removal)
        bool bRefinement { true };
        //! generate the rig with the RBF layer
        bool bRbf { true };
        //! add the expression deltas of the state's high frequency variant; skipped with a warning, and the rig generated
        //! without them, when the database has no high frequency set for the loaded rig (e.g. a joints-only rig without
        //! a joints-only high frequency set); StateToFullRigDna fails when the database lists the variant but its DNA
        //! cannot be read, or lists too few for the state's variant (the two are out of sync). The neutral is the
        //! evaluated state's either way, which carries the variant's detail when the state has one.
        bool bApplyHF { true };
        /**
         * The meshes the state was fitted to (FitToTarget), keyed by mesh index; they need the head (mesh 0). When given,
         * the rig is placed on them the way autorigging places a rig on its targets, following the result coordinates of
         * the autorigging configuration: "data" overlays them, "data_archetype_up" takes their scale and position but
         * keeps the archetype up axis (e.g. Z-up targets give a Y-up rig), "default" (model space) ignores them. Without them the rig
         * is in the space of Evaluate (with bRefitNeutral, see there). "data_with_fixed_body_joints" places the rig as "data";
         * it gives the archetype's body joints only with bRefitNeutral, as it does only for a cold start.
         */
        std::map<int, Eigen::Matrix<float, 3, -1>> targetVertices;
        /**
         * Fit the autorig's own neutral to the evaluated state instead of taking the state's parameters and bind pose:
         * the state's LOD0 meshes, with every edit made in MHC, are the targets of a cold start, as AutoriggingCmdApp
         * autorigs target meshes. The meshes of the rig are the state's, placed as the result coordinates of the
         * autorigging configuration place a cold start on its targets ("default" gives the model space of the autorig's
         * neutral fit, unscaled, whereas without bRefitNeutral it is the space of Evaluate at the state's scale); its
         * joints and expressions come from the autorig's fit, so they differ from the state's bind pose
         * and expression preview, and joints moved onto a body are not kept unless bKeepBodyJoints. With targetVertices
         * the meshes are first moved onto them.
         */
        bool bRefitNeutral { false };
        /**
         * With bRefitNeutral: the body and neck joints (the inactive joints of the autorigging configuration) keep the
         * state's bind pose, e.g. joints moved onto a body, instead of the refitted ones; the expressions are updated to
         * stay the same in world space. Without bRefitNeutral it is ignored: the rig has the state's bind pose anyway.
         * StateToFullRigDna fails when the configuration has no inactive joints or its result coordinates are
         * "data_with_fixed_body_joints", which takes the body joints from the archetype instead.
         */
        bool bKeepBodyJoints { false };
    };

    /**
     * Generates the full rig (joints, skinning, expressions) for the neutral of @p State and writes it to
     * @p InOutDnaWriter, which the caller then writes. This is the autorig that autorig_service_v2 runs, done locally:
     * the state's LOD0 meshes, bind pose, parameters and scale are passed to the autorigging pipeline, which skips
     * its neutral fit (FullRigOptions::bRefitNeutral fits it to the state's meshes instead). Expression activations of
     * @p State are ignored. Requires LoadAutorigging. See FullRigOptions::targetVertices for where the rig is placed.
     * As with the service result, the face skinning weights still need UpdateFaceSkinWeightsFromBody. Fails when the
     * MHC data has LOD0 assets (meshes that are not model meshes) and the state does not evaluate them
     * (Settings::GenerateAssetsAndEvaluateAllLODs, and lod generation data in the MHC data), as the pipeline takes every
     * LOD0 mesh as given.
     */
    bool TITAN_API StateToFullRigDna(const State& State, const FullRigOptions& InOptions, dna::Writer* InOutDnaWriter) const;

    bool TITAN_API CopyBodyJointsToFace(const dna::Reader* InBodyDnaReader, const dna::Reader* InFaceDnaReader, dna::Writer* InOutDnaWriter, bool bUpdateDescendentJoints) const;

    bool TITAN_API AddRbfControlsFromReference(dna::Reader* InReferenceDnaReader, dna::Reader* InTargetDnaReader, dna::Writer* InOutDnaWriter) const;

    //! Update the face skinning weights from the combined body, such that the skinning weights exactly match those of the body at the neck seam and are blended between body and head in the neck region;
    //! weights should be provided for each body lod the face lods use (face lod n uses body lod n / 2, so (face lod count + 1) / 2 of them) as a pair of number of combined model vertices at that lod
    //! and triplets from a sparse joint influence matrix, with the joint indices of the body DNA the API was created with. The face DNA may be any rig of the model (e.g. an autorigged one): its joints
    //! are matched to the body's by name. The head mesh of a lod is head_lod<n>_mesh, otherwise the first mesh of the lod with a neck seam snap config in the skinning weights config (e.g. head_mesh), whose neck falloff mask is loaded for it. A lod without a head mesh, or whose
    //! fallback head mesh has no neck data, keeps its weights with a warning; it fails for lod 0 and for a head_lod<n>_mesh without neck data. A head mesh shared by several lods is updated at the
    //! first of them that has its neck data (a snap config and a falloff mask, with seam vertices or a nonzero mask weight (at least one), and, for an odd lod, barycentric coordinates), and the other lods repeat that result; a lod whose mask or
    //! barycentric coordinates do not match the shared mesh fails rather than being skipped.
    bool TITAN_API UpdateFaceSkinWeightsFromBody(const std::vector<std::pair<int, std::vector<Eigen::Triplet<float>>>>& InCombinedBodySkinWeights, const dna::Reader* InFaceDnaReader, dna::Writer* InOutDnaWriter) const;

    //! Returns, for each face DNA lod, the head mesh index whose weights UpdateFaceSkinWeightsFromBody writes (-1 if that lod has none); the index is also returned for a lod skipped for missing optional neck data, whose mesh keeps its weights unless another lod sharing it is updated; lods sharing a head mesh give the same index
    bool TITAN_API GetFaceHeadMeshIndicesForSkinWeightUpdate(const dna::Reader* InFaceDnaReader, std::vector<int>& OutHeadMeshIndices) const;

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

    //! @returns the face mesh vertex index of each landmark, in landmark order
    TITAN_API std::vector<int> GetLandmarkVertexIndices() const;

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
