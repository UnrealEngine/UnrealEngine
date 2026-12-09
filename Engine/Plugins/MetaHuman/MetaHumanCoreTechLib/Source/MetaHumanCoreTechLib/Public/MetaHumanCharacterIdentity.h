// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Memory/SharedBuffer.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointerFwd.h"
#include "Templates/Tuple.h"
#include "Containers/Array.h"
#include "MetaHumanCharacterIdentity.generated.h"

#define UE_API METAHUMANCORETECHLIB_API

struct FMetaHumanRigEvaluatedState;

namespace coretechlib { namespace titan {namespace api {class MetaHumanCreatorAPI; } }}

namespace dna {
	class Reader;
}

enum class EMetaHumanCharacterOrientation : uint8
{
	Y_UP = 0,
	Z_UP = 1
};

/** Options for FMetaHumanCharacterIdentity::FState::StateToFullRigDna; see MetaHumanCreatorAPI::FullRigOptions. */
USTRUCT(BlueprintType)
struct FMetaHumanRigOptions
{
	GENERATED_BODY()

	/** Run expression refinement (lip/eye closure, collision removal). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Autorig")
	bool bRefinement = true;

	/** Generate the rig with the RBF layer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Autorig")
	bool bRbf = false;

	/** Add the expression deltas of the state's high frequency variant. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Autorig")
	bool bApplyHF = false;

	/** Fit the autorig's own neutral to the state's meshes instead of taking the state's parameters and bind pose. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Autorig")
	bool bRefitNeutral = true;

	/** With bRefitNeutral, the body and neck joints keep the state's bind pose, e.g. joints aligned to a body. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Autorig")
	bool bKeepBodyJoints = true;

	/**
	 * Recompute the rig's vertex normals from its own neutral, with the neck seam taken from the body, as Evaluate does for the state.
	 * Otherwise the rig keeps the archetype's normals, which do not match its (refitted) neutral.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Autorig")
	bool bUpdateNormals = true;
};

/**
 * The head parts of the STANDARD MetaHuman mesh layout. Legacy vocabulary; other layouts declare their own
 * DNA mesh indices and use the index-based accessors. Asserted against TITAN's mirror of this enum, so the
 * two must stay in the same order.
 */
enum class EHeadFitToTargetMeshes : uint8
{
	Head,
	LeftEye,
	RightEye,
	Teeth
};


struct FFloatTriplet;

//! the alignment options used when performing FitToTarget
UENUM(meta = (ScriptName = "MetaHumanAlignmentOptions"))
enum class EAlignmentOptions : uint8
{
	None,
	Translation,
	RotationTranslation,
	ScalingTranslation,
	ScalingRotationTranslation
};

//! the options for performing fit to target: how alignment of the head is performed
USTRUCT(BlueprintType)
struct FFitToTargetOptions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Conforming")
	EAlignmentOptions AlignmentOptions{ EAlignmentOptions::ScalingRotationTranslation };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Conforming")
	bool bDisableHighFrequencyDelta = true;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Conforming")
	bool bAdaptNeck = true;
};

//! the options used when performing Blend
UENUM()
enum class EBlendOptions : uint8
{
	Proportions UMETA(ToolTip = "Blends shape-based characteristics while maintaining the core skeletal proportions."),
	Features UMETA(ToolTip = "Only skeletal proportions are blended, while maintaining shaping."),
	Both UMETA(ToolTip = "Both skeletal proportions and shaping (volume) are blended.")
};

class FMetaHumanCharacterIdentity
{
public:
	UE_API FMetaHumanCharacterIdentity();
	UE_API ~FMetaHumanCharacterIdentity();

	UE_DEPRECATED(5.8, "This function is deprecated, use Init function that accepts DNAReader instead.")
	UE_API bool Init(const FString& InMHCDataPath, const FString& InCombinedHeadBodyDNAPath, class UDNAAsset* InDNAAsset, EMetaHumanCharacterOrientation InDNAAssetOrient);


	UE_API bool Init(const FString& InMHCDataPath, const FString& InCombinedHeadBodyDNAPath, TNotNull<dna::Reader*> InDNAReader, EMetaHumanCharacterOrientation InDNAAssetOrient);

	/**
	 * Reader-based overload of the above: takes the combined head/body DNA as an in-memory reader instead of a
	 * filesystem path, for callers that already hold a loaded DNA (e.g. a UDNA asset via GetDNAReader()->Unwrap())
	 * rather than a loose .dna file. The path-based overload delegates here after loading the file. The combined
	 * reader may be null (matches the path-based behavior when the combined geometry is absent).
	 */
	UE_API bool Init(const FString& InMHCDataPath, dna::Reader* InCombinedHeadBodyDNAReader, TNotNull<dna::Reader*> InDNAReader, EMetaHumanCharacterOrientation InDNAAssetOrient);

	class FState;

	UE_API TSharedPtr<FState> CreateState() const;

	class FSettings;


	/** Retrieve all available presets */
	UE_API TArray<FString> GetPresetNames() const;

	/** The face model's names for its regions, in region order: a region's index is the index of its gizmo, if FState::HasGizmo says it has one. */
	UE_API TArray<FString> GetRegionNames() const;

	/** Copy joint bind poses from body to the face dna. Optionally update descendent joints, default behaviour is for descendent joints to not move in world space. */
	UE_API TSharedPtr<class IDNAReader> CopyBodyJointsToFace(dna::Reader* InBodyDnaReader, dna::Reader* InFaceDnaReader, bool bUpdateDescendentJoints = false) const;

	/** Apply the given joint transforms to the face DNA and return an updated reader. */
	UE_API TSharedPtr<class IDNAReader> UpdateFaceJoints(const TMap<FName, FTransform>& InJoints, TNotNull<dna::Reader*> InFaceDnaReader) const;

	/**
	 * Update skin weights for the overlapping joints in the face from the body, keeping the DNA's own normals. Use this for a
	 * face DNA whose normals are indexed per layout rather than per vertex (e.g. an autorig). Null on failure.
	 */
	UE_API TSharedPtr<class IDNAReader> UpdateFaceSkinWeightsFromBody(const TArray<TPair<int32, TArray<FFloatTriplet>>>& InCombinedBodySkinWeights, dna::Reader* InFaceDnaReader) const;

	/**
	 * For each LOD of the face DNA, the index of the head mesh whose skin weights UpdateFaceSkinWeightsFromBody* writes, or
	 * INDEX_NONE if that LOD has none. Read and write head weights through these indices so they match the meshes the update
	 * resolves, including rigs without head_lod<N>_mesh names. Empty on failure.
	 */
	UE_API TArray<int32> GetHeadMeshIndicesForSkinWeightUpdate(const dna::Reader* InFaceDnaReader) const;

	/** Update skin weights for the overlapping joints in the face from the body and vertex normals */
	UE_API TSharedPtr<class IDNAReader> UpdateFaceSkinWeightsFromBodyAndVertexNormals(const TArray<TPair<int32, TArray<FFloatTriplet>>>& InCombinedBodySkinWeights, dna::Reader* InFaceDnaReader, const FMetaHumanCharacterIdentity::FState& InState) const;

	/** Replace per-vertex skin weights in the face DNA with the supplied joint/weight map. */
	UE_API TSharedPtr<class IDNAReader> UpdateFaceSkinWeights(const TMap<int32, TMap<FName, float>>& InSkinWeights, dna::Reader* InFaceDnaReader) const;

	/** True when this build includes local autorigging, i.e. FState::StateToFullRigDna can be used once LoadAutorigging succeeds. */
	UE_API static bool IsAutoriggingAvailable();

	/**
	 * Loads the autorigging database from InAutorigDataPath, which holds uemhc_rig_calibration_data.json,
	 * autorigging_configuration.json, refinement_template.json and optionally hf_database_description.json. Its model must
	 * match this identity's. Slow and memory heavy; replaces any loaded database, and is shared by every state of this identity.
	 */
	UE_API bool LoadAutorigging(const FString& InAutorigDataPath, bool bInBlendshapes = false);

	/** True when an autorigging database is loaded. */
	UE_API bool IsAutoriggingLoaded() const;

	//! Number of meshes in the archetype geometry.
	UE_API int32 GetNumMeshes() const;

	//! Name of the archetype's mesh at the given index, or empty when the index is out of range.
	UE_API FString GetMeshName(int32 InDnaMeshIndex) const;

	//! Get the number of mesh vertices for LOD 0, for the given DNA mesh index; returns -1 if fails
	UE_API int32 GetNumLOD0MeshVertices(int32 InDnaMeshIndex) const;

	//! As above, for the standard MetaHuman layout only; returns -1 for a part that layout does not carry.
	UE_API int32 GetNumLOD0MeshVertices(EHeadFitToTargetMeshes InMeshType) const;

	/**
	 * Get the neck region falloff mask for the head mesh at LOD 0. Each pair maps a vertex index to a blend weight
	 * (0 = full face, 1 = full body) used to blend skin weights between the face and body meshes at the neck seam.
	 */
	UE_API TConstArrayView<TPair<int32, float>> GetNeckFalloffMask() const;

private:
	friend class FMetaHumanCharacterBodyIdentity;
	const coretechlib::titan::api::MetaHumanCreatorAPI* GetMHCAPIPtr() const;	
	
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};

class FMetaHumanCharacterIdentity::FSettings
{
public:
	FSettings();
	UE_API ~FSettings();
	FSettings(const FSettings& InOther);

	/** Return the global per vertex delta used when evaluating */
	UE_API float GlobalVertexDeltaScale() const;

	/** Set the global per vertex delta used when evaluating */
	UE_API void SetGlobalVertexDeltaScale(float InGlobalVertexDeltaScale);

	/** Return true if compatibility evaluation is used*/
	UE_API bool UseCompatibilityEvaluation() const;

	/** Set whether to use compatability evaluation for combining body and head*/
	UE_API void SetCompatibilityEvaluation(bool bInIsCompatibilityEvaluation);

	/** Return the global scale used for applying high frequency variant */
	UE_API float GlobalHighFrequencyScale() const;

	/** Set the global scale used for applying high frequency variant */
	UE_API void SetGlobalHighFrequencyScale(float InGlobalHighFrequencyScale);

	/** Set the iterations used when applying high frequency variant */
	UE_API void SetHighFrequencyIteration(int32 InHighFrequencyScale);

	/** Toggle whether body-driven updates are allowed to modify the face state. */
	UE_API void LockBodyFaceState(bool bInLockBodyFaceState);

	friend class FMetaHumanCharacterIdentity::FState;


private:
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};


class FMetaHumanCharacterIdentity::FState
{
public:
	UE_API FState();
	UE_API ~FState();
	UE_API FState(const FState& InOther);

	/** Evaluate the DNA vertices and vertex normals based on the state */
	UE_API FMetaHumanRigEvaluatedState Evaluate() const;

	/** Orientation captured when this state's identity model was initialized. */
	UE_API EMetaHumanCharacterOrientation GetModelOrientation() const;

	/** Get vertex in UE coordinate system for a specific dna mesh and dna vertex index */
	UE_API FVector3f GetVertex(const TArray<FVector3f>& InVertices, int32 InDNAMeshIndex, int32 InDNAVertexIndex) const;

	/** Get vertex in unconverted for a specific dna mesh and dna vertex index */
	UE_API FVector3f GetRawVertex(const TArray<FVector3f>& InVertices, int32 InDNAMeshIndex, int32 InDNAVertexIndex) const;

	/** Get the raw bind pose (in DNA coord system) */
	UE_API void GetRawBindPose(const TArray<FVector3f>& InVertices, TArray<float>& OutBindPose) const;
	
	/* Get the triangle indices from the state */
	UE_API void GetTrianglesIndices(TArray<int32>& OutTriangleIndices) const;

	/** Get the coefficients of the underlying model */
	UE_API void GetFaceModelCoefficients(TArray<float>& OutCoefficients) const;

	/** Set the coefficients of the underlying model */
	UE_API void SetFaceModelCoefficients(const TArray<float>& InCoefficients);

	/** Get the identifier of the underlying model */
	UE_API void GetModelIdentifier(FString& OutModelIdentifier) const;

	/** Evaluate the Gizmos */
	UE_API TArray<FVector3f> EvaluateGizmos(const TArray<FVector3f>& InVertices) const;

	/** Get the number of gizmos */
	UE_API int32 NumGizmos() const;

	/** Whether the region with this index has a gizmo: false for a region the face model gives no gizmo, and for an index out of range. */
	UE_API bool HasGizmo(int32 InGizmoIndex) const;
	
	/** Evaluate the Landmarks */
	UE_API TArray<FVector3f> EvaluateLandmarks(const TArray<FVector3f>& InVertices) const;

	/** get the number of landmarks */
	UE_API int32 NumLandmarks() const;

	/** Is there a landmark present for the supplied vertex index */
	UE_API bool HasLandmark(int32 InVertexIndex) const ;

	/** The face vertex index of each landmark, in landmark order: the index AddLandmark and HasLandmark take. */
	UE_API TArray<int32> GetLandmarkVertexIndices() const;

	/**
	 * The InMaxCount face vertices of this state nearest InPoint, nearest first, as the indices SelectFaceVertex returns,
	 * and their positions in OutPositions. Vertices equally near are in ascending index order. InPoint is in the space of
	 * GetVertex.
	 */
	UE_API TArray<int32> FindNearestFaceVertices(const FVector3f& InPoint, int32 InMaxCount, TArray<FVector3f>& OutPositions) const;

	/** Adds a single landmark.  */
	UE_API void AddLandmark(int32 InVertexIndex);

	/** Removes a single landmark for a given landmark index. The landmark index must be in the range 0-NumLandmarks() - 1 */
	UE_API void RemoveLandmark(int32 InLandmarkIndex);

	/** Selects a face vertex given the input ray */
	UE_API int32 SelectFaceVertex(FVector3f InOrigin, FVector3f InDirection, FVector3f& OutVertex, FVector3f& OutNormal);

	/** Reset the face to the archetype */
	UE_API void Reset();

	/** Adapt the neck region to fit the current body. */
	UE_API void AdaptNeck();

	/** Reset the neck region to the body state */
	UE_API void ResetNeckRegion();

	/** Randomize the face */
	UE_API void Randomize(float InMagnitude);

	/** Create a state based on preset */
	UE_API void GetPreset(const FString& PresetName, int32 InPresetType, int32 InPresetRegion);

	/** Blend region based on preset weights */
	UE_API void BlendPresets(int32 InGizmoIndex, const TArray<TPair<float, const FState*>>& InStates, EBlendOptions InBlendOptions, bool bInBlendSymmetrically);

	/** Set the gizmo position */
	UE_API void SetGizmoPosition(int32 InGizmoIndex, const FVector3f& InPosition, bool bInSymmetric, bool bInEnforceBounds);

	/** Get the gizmo position */
	UE_API void GetGizmoPosition(int32 InGizmoIndex, FVector3f& OutPosition) const;

	/** Get the gizmo position bounds */
	UE_API void GetGizmoPositionBounds(int32 InGizmoIndex, FVector3f& OutMinPosition, FVector3f& OutMaxPosition, float InBBoxReduction, bool bInExpandToCurrent) const;

	/** Set the gizmo rotation */
	UE_API void SetGizmoRotation(int32 InGizmoIndex, const FVector3f& InRotation, bool bInSymmetric, bool bInEnforceBounds);

	/** Get the gizmo rotation */
	UE_API void GetGizmoRotation(int32 InGizmoIndex, FVector3f& OutRotation) const;

	/** Get the gizmo rotation bounds */
	UE_API void GetGizmoRotationBounds(int32 InGizmoIndex, FVector3f& OutMinRotation, FVector3f& OutMaxRotation, bool bInExpandToCurrent) const;

	/** Scale the gizmo */
	UE_API void SetGizmoScale(int32 InGizmoIndex, float InScale, bool bInSymmetric, bool bInEnforceBounds);

	/** Get the gizmo scale */
	UE_API void GetGizmoScale(int32 InGizmoIndex, float& OutScale) const;

	/** Get the gizmo scale bounds */
	UE_API void GetGizmoScaleBounds(int32 InGizmoIndex, float& OutMinScale, float& OutMaxScale, bool bInExpandToCurrent) const;

	/** Translate the landmarks */
	UE_API void TranslateLandmark(int32 InLandmarkIndex, const FVector3f& InDelta, bool bInSymmetric);

	/** Set the face scale relative to the body. */
	UE_API void SetFaceScale(float InFaceScale);

	/** Returns the face scale relative to the body. */
	UE_API float GetFaceScale() const;

	/* Fits the face state to the supplied body joints and vertices, calculates the M2MH delta from NoDelta to WithDelta vertices */
	UE_API bool FitWithVertexDeltasFromBody(const TArray<FMatrix44f>& InBodyJoints,
		const TArray<FVector3f>& InBodyStateVerticesNoDelta,
		const TArray<FVector3f>& InBodyStateVerticesWithDelta,
		const TArray<FVector3f>& InBodyVertexNormals,
		const TArray<int32>& InNumVerticesPerLod);

	/* Update the face state from body (bind pose, vertices) */
	UE_API void SetBodyJointsAndBodyFaceVertices(const TArray<FMatrix44f>& InBodyJoints, const TArray<FVector3f>& InVertices);

	/* Set the body vertex normals, and an array giving the number of vertices for each lod */
	UE_API void SetBodyVertexNormals(const TArray<FVector3f>& InVertexNormals, const TArray<int32>& InNumVerticesPerLod);

	/** Reset the neck exclusion mask */
	UE_API void ResetNeckExclusionMask();

	/** Returns the number of variants for variant of name InVariantName (can be "eyelashes" or "teeth") */
	UE_API int32 GetVariantsCount(const FString& InVariantName) const;

	/** Sets variant of name InVariantName  to State (can be "eyelashes" or "teeth")  **/
	UE_API void SetVariant(const FString& InVariantName, TConstArrayView<float> InVariantWeights);

	/** Set the expression activations for the face state to those defined in the InExpressionActivations map*/	
	UE_API void SetExpressionActivations(TMap<FString, float>& InExpressionActivations);

	/** Returns the maximum number of High Frequency variants supported by the state */
	UE_API int32 GetNumHighFrequencyVariants() const;

	/** Set the high frequency variant to be used by this state. Set <0 for no variant. */
	UE_API void SetHighFrequencyVariant(int32 InHighFrequencyVariant);

	/** Returns the high frequency variant used by this state. */
	UE_API int32 GetHighFrequencyVariant() const;

	/** Gets internal face serialization version */
	UE_API int32 GetInternalSerializationVersion() const;

	/** 
	 * Fit the Character Identity to the map of supplied part vertices (which must contain the Head, but also optionally can contain Eyes and Teeth), using the supplied options.
	 * Note that this leaves the Identity in a state where it needs autorigging. Returns true if successful, false if not
	 */
	UE_API bool FitToTarget(const TMap<int32, TArray<FVector3f>>& InPartsVertices, const FFitToTargetOptions& InFitToTargetOptions);
	
	/** 
	 * Fit the Character Identity to the body state vertices, using the supplied options.
	 * Note that this leaves the Identity in a state where it needs autorigging. Returns true if successful, false if not
	 */
	UE_API bool FitFromBodyVertices(const TArray<FVector3f>& InBodyStateVertices, const FFitToTargetOptions& InFitToTargetOptions);

	/** Extract the head-mesh vertices from a combined body vertex array.
	 *  Returns the leading face-vertex-count entries of InBodyStateVertices, matching
	 *  the slice that FitFromBodyVertices feeds to the underlying MHC state.
	 *  Returns an empty array if InBodyStateVertices has too few vertices. */
	UE_API TArray<FVector3f> GetHeadPartVerticesFromBody(const TArray<FVector3f>& InBodyStateVertices) const;


	/** Sets the runtime scale applied to the M2MH vertex delta during Evaluate */
	UE_API void SetFromBodyVertexDeltaScale(float InFromBodyVertexDeltaScale);
	
	/** Clears the M2MH vertex delta applied during Evaluate */
	UE_API void ClearFromBodyVertexDeltas();
	
	/** Gets the runtime scale applied to the M2MH vertex delta during Evaluate */
	UE_API float GetFromBodyVertexDeltaScale() const;

	/** 
	 * Fit the Character Identity to the supplied DNA, using the supplied options.
	 * Note that this leaves the Identity in a state where it needs autorigging. Returns true if successful, false otherwise (for example if the DNA selected is not appropriate)
	 */
	UE_API bool FitToFaceDna(TSharedRef<class IDNAReader> InFaceDna, const FFitToTargetOptions& InFitToTargetOptions); 

	/** get settings */
	UE_API FMetaHumanCharacterIdentity::FSettings GetSettings() const;

	/** set settings */
	UE_API void SetSettings(const FMetaHumanCharacterIdentity::FSettings& InSettings);

	/** get global scale */
	UE_API bool GetGlobalScale(float& scale) const;

	UE_API void WriteDebugAutoriggingData(const FString& DirectoryPath) const;

	UE_API void Serialize(FSharedBuffer& OutArchive) const;
	UE_API bool Deserialize(const FSharedBuffer& InArchive);

	UE_API TSharedRef<class IDNAReader> StateToDna(TNotNull<dna::Reader*> InDnaReader) const;

	UE_DEPRECATED(5.8, "Use StateToDna with reader as argument instead because old DNAAsset stored as asset user data is deprecated")
	UE_API TSharedRef<class IDNAReader> StateToDna(class UDNAAsset* InFaceDNA) const;

	/**
	 * Generates the full rig (joints, skinning, expressions) for this state's neutral. Requires the identity's LoadAutorigging.
	 * As with the autorig service, the face skin weights still need updating from the body afterwards. Null on failure.
	 */
	UE_API TSharedPtr<class IDNAReader> StateToFullRigDna(const FMetaHumanRigOptions& InOptions) const;

	friend class FMetaHumanCharacterIdentity;

private:
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};

#undef UE_API
