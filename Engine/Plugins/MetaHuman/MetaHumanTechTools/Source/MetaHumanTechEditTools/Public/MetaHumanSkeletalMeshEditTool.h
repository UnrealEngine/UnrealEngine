// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Math/Ray.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"
#include "Memory/SharedBuffer.h"

#include "SkelMeshDNAUtils.h"
#include "MetaHumanBodyType.h"
#include "MetaHumanSkelMeshToolEditState.h"
#include "MetaHumanCharacterIdentity.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanMeshMerge.h"

#include "Tools/CharacterEditToolBase.h"

#include "MetaHumanSkeletalMeshEditTool.generated.h"

#define UE_API METAHUMANTECHEDITTOOLS_API

class USkeletalMesh;
class UStaticMesh;
class UPhysicsAsset;
class IDNAReader;
class FDNAToSkelMeshMap;
class UMetaHumanSkeletalMeshEditToolConfig;
struct FMetaHumanIdentityBodyMesh;
struct FMetaHumanRigEvaluatedState;

// Delegates
DECLARE_MULTICAST_DELEGATE(FMetaHumanSkelMeshToolStateChanged);
DECLARE_MULTICAST_DELEGATE_OneParam(FMetaHumanSkelMeshToolMeshUpdated, bool /*bNeedsUpdateComponent*/);
DECLARE_MULTICAST_DELEGATE(FMetaHumanSkelMeshToolMeshTargetsChanged);

/**
 * How face-from-body updates adapt the neck against a combined head+body source.
 * Presence of this data on the tool selects the neck-adapt algorithm; absence selects the state-driven algorithm.
 */
struct FMetaHumanSkelMeshToolNeckAdaptParams
{
	/** Combined head+body archetype DNA (drives joint mapping in the neck adapt). */
	TSharedPtr<IDNAReader> CombinedArchetypeDna;

	/** Resolves the combined head+body mesh for the current body type. */
	TFunction<USkeletalMesh*(EMetaHumanBodyType)> GetCombinedBodyMesh;
};

/**
 * The working face and body meshes, plus the DNA maps used to reproduce them. One per character.
 *
 * The host's per-character data owns this object; the edit tool references the same instance. Everyone shares
 * one object instead of copying the values, because copies went stale whenever a mesh was swapped.
 *
 * The meshes are reflected, so any holder keeps them alive. The DNA maps are not UObjects, so they ride along
 * unreflected. NonTransactional: undo must not rewind the meshes without the maps beside them.
 */
UCLASS(MinimalAPI, Transient)
class UMetaHumanSkelMeshTargetSet : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY(NonTransactional)
	TObjectPtr<USkeletalMesh> FaceMesh;

	UPROPERTY(NonTransactional)
	TObjectPtr<USkeletalMesh> BodyMesh;

	/** DNA map for face reproduction. Not reflected. */
	TSharedPtr<FDNAToSkelMeshMap> FaceDnaMap;

	/** DNA map for solver-driven body meshes. Null after a fixed-body swap. Not reflected. */
	TSharedPtr<FDNAToSkelMeshMap> BodyDnaMap;
};

/**
 * Coordinates identity models, state operations, mesh reproduction, imports, and transactions.
 *   - Identity model management (face + body states)
 *   - State and mesh changes are centralized so this class controls delegate ordering.
 *   - Face/body sculpting (gizmos, landmarks, blending, constraints)
 *   - Import / fit / conform / DNA
 *   - Physics asset generation
 *
 * The inherited OnCommitted fires after a commit or PostEditUndo, but NOT for RevertToCommitted or
 * CancelInteraction: neither writes the committed slot, so the host's mirror is still accurate.
 */
UCLASS(MinimalAPI, Transient)
class UMetaHumanSkeletalMeshEditTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:

	using FFaceState = FMetaHumanCharacterIdentity::FState;
	using FBodyState = FMetaHumanCharacterBodyIdentity::FState;
	using FEditState = FMetaHumanSkelMeshToolEditState;

	enum class EImportErrorCode : uint8
	{
		FittingError,
		InvalidInputData,
		InvalidInputBones,
		InvalidHeadMesh,
		InvalidLeftEyeMesh,
		InvalidRightEyeMesh,
		InvalidTeethMesh,
		NoHeadMeshPresent,
		NoEyeMeshesPresent,
		NoTeethMeshPresent,
		IdentityNotConformed,
		GeneralError,
		CombinedBodyCannotBeImportedAsWholeRig,
		Success
	};

	enum class EBodyMeshUpdateMode : uint8
	{
		/** Fast update for interactive drags: only data needed for immediate rendering. */
		Minimal,
		/** Full update; run once the interaction completes. */
		Full
	};

	/** Groups face/body identity models and the archetype readers used together. */
	struct FIdentityModels
	{
		TSharedPtr<FMetaHumanCharacterIdentity> Face;
		TSharedPtr<FMetaHumanCharacterBodyIdentity> Body;
		TSharedPtr<IDNAReader> FaceArchetypeDna;
		TSharedPtr<IDNAReader> BodyArchetypeDna;
		TSharedPtr<IDNAReader> CombinedArchetypeDna;
	};

	/** Explicit inputs for creating one face+body identity-model pair (no template enum). */
	struct FIdentityModelInitParams
	{
		FString FaceModelPath;
		FString BodyModelPath;
		FString LegacyBodiesPath;
		FString CombinedBodyDnaPath;
		FString FaceArchetypeDnaPath;
		FString BodyArchetypeDnaPath;
		EMetaHumanCharacterOrientation HeadOrientation = EMetaHumanCharacterOrientation::Y_UP;
	};

	/** Groups the scalar parameters used to apply teeth geometry and expression variants. */
	struct FTeethVariantParams
	{
		float ToothLength = 0.0f;
		float ToothSpacing = 0.0f;
		float UpperShift = 0.0f;
		float LowerShift = 0.0f;
		float Overbite = 0.0f;
		float Overjet = 0.0f;
		float WornDown = 0.0f;
		float Polycanine = 0.0f;
		float RecedingGums = 0.0f;
		float Narrowness = 0.0f;
		float Variation = 0.0f;
		float JawOpen = 0.0f;
		bool bShowTeethExpression = false;
	};

	/** Import options for template-mesh conforming */
	struct FImportFromTemplateParams
	{
		bool bIsolateHeadFromBody = false;
		bool bMatchVerticesByUVs = false;
		bool bUseEyeMeshes = true;
		bool bUseTeethMesh = true;
		EAlignmentOptions AlignmentOptions = EAlignmentOptions::ScalingRotationTranslation;
	};

	/** Holds caller-supplied meshes used by conforming. */
	struct FConformTemplateMeshes
	{
		TNotNull<UObject*> TemplateMesh;
		UObject* TemplateLeftEyeMesh = nullptr;
		UObject* TemplateRightEyeMesh = nullptr;
		UObject* TemplateTeethMesh = nullptr;
	};

	/** Supplies models, asset paths, and mode switches used during initialization. */
	struct FCreationParams
	{
		/** Outer package for generated skeletal-mesh assets. */
		TNotNull<UObject*> OuterForGeneratedAssets = GetTransientPackage();

		/** Interchange import from DNA vs. content-mesh duplication. */
		bool bCreateMeshFromDNA = false;

		/** Build archetype meshes from DNA (true) vs. always load prebuilt (false). */
		bool bBuildArchetypeMeshesFromDna = false;

		/** Prebuilt archetype meshes to duplicate when not building from DNA. */
		FSoftObjectPath FaceArchetypeMeshAsset;
		FSoftObjectPath BodyArchetypeMeshAsset;

		/** Skeletons the meshes are built against from DNA. */
		FSoftObjectPath FaceSkeleton;
		FSoftObjectPath BodySkeleton;

		/** Identity models retained for state hydration and undo reconciliation. */
		TSharedPtr<FIdentityModels> IdentityModels;

		/** Neck-adapt data; unset -> state-driven face-from-body. */
		TOptional<FMetaHumanSkelMeshToolNeckAdaptParams> NeckAdaptParams;

		/** False when the body mesh is a prebuilt asset rather than deformed from BodyState. */
		bool bBodyMeshDrivenByState = true;
	};

	/** Shallow snapshot (shared refs) of both live states. */
	struct FStateSnapshot
	{
		TSharedRef<const FFaceState> Face;
		TSharedRef<const FBodyState> Body;
	};

public:

	/** 
	 * Constructs empty live-state containers; UObject ownership controls the tool lifetime. 
	 * Creates an empty editing tool. Use Initialize before operations that require identity models or mesh targets. 
	 * The object is owned by the UObject system and must be used on the editor/game thread. 
	 */
	UMetaHumanSkeletalMeshEditTool();

	/**
	 * True when this tool has a parametric (sculptable) body model. False for a fixed body-mesh character: the
	 * body is a prebuilt asset and the config builds no body solver, so parametric body editing is unavailable.
	 *
	 * These self-guard on this and no-op entirely when it is false: BlendBodyRegion, SetBodyConstraints,
	 * SetBodyGlobalDeltaScale, ResetParametricBody, ParametricFitToCompatibilityBody, ApplyBodyState,
	 * SetMetaHumanBodyType, ReproduceBody, CommitBodyState, UpdatePhysicsAssetFromBodyState and
	 * GetDebugBoneTransforms.
	 *
	 * Commit is a partial guard, not a no-op: it drops only the body half and still commits the face, clears the
	 * face dirty flag and broadcasts NotifyCommitted. A fixed-body character therefore persists its face edits
	 * normally, leaving CommittedEditState::BodyStateData empty - which is what HydrateStates expects to find.
	 *
	 * The conform and DNA-fit entry points (ConformBody, SetBodyJoints, SetBodyMesh, ParametricFitToDnaBody,
	 * FitToBodyDna, SetToTargetPosedState, GetBodyDnaFromCurrentState) do NOT self-guard - they drive the solver
	 * directly and the solver-less body state check()s on evaluation and serialization. Callers MUST test this
	 * before invoking those, and before offering any body UI.
	 */
	UE_API bool HasBodyModel() const;

	/** Broadcast after the live face state changes. Broadcasts occur on the editor/game thread. */
	FMetaHumanSkelMeshToolStateChanged OnFaceStateChanged;
	/** Broadcast after the live body state changes. Face-coupled operations may broadcast the face delegate afterward. */
	FMetaHumanSkelMeshToolStateChanged OnBodyStateChanged;
	/** Broadcast after the face mesh is reproduced. The boolean requests component refresh when true. */
	FMetaHumanSkelMeshToolMeshUpdated OnFaceMeshUpdated;
	/** Broadcast after the body mesh is reproduced. The boolean requests component refresh when true. */
	FMetaHumanSkelMeshToolMeshUpdated OnBodyMeshUpdated;
	/** Broadcast after a fixed-body selection replaces the current mesh targets. */
	FMetaHumanSkelMeshToolMeshTargetsChanged OnMeshTargetsChanged;

	// =========================================================================
	// Internal tool logic preserves state, mesh, and delegate invariants.
	// =========================================================================

	static FIdentityModels CreateIdentityModels(const FIdentityModelInitParams& InParams);

	/**
	 * Optional extensions layered onto the archetype model after the base face/body build.
	 *
	 * Each entry is independent, and unset means "leave that part of the archetype alone" - which is not the same
	 * as applying an empty or none variant over it. New things that extend the model belong here rather than as
	 * further loose fields on FInitParams.
	 */
	struct FInitExtensionParams
	{
		/** Eyelash variant applied after face-from-body. */
		TOptional<int32> EyelashesVariantIndex;

		/** Teeth variant and expression activations applied after face-from-body. */
		TOptional<FTeethVariantParams> Teeth;
	};

	/** Everything needed to bring the tool up for one character. Supplied once, via Initialize(). */
	struct FInitParams
	{
		/**
		 * Identity config this tool derives everything from: the solver models, the archetype meshes, and whether
		 * the body is parametric or a fixed catalog selection. Required - there is nothing to build without it.
		 */
		TNotNull<const UMetaHumanSkeletalMeshEditToolConfig*> Config;

		/**
		 * Seed state for the live face/body. Empty face/body payloads mean "never committed" and start the
		 * character from the config's archetype, which is what a newly registered character wants.
		 */
		FEditState InitialState;

		/** Label for undo transactions. Empty selects the default per-commit labels. */
		FText TransactionSessionName;

		/** Registry id used by tool builders. */
		FName ToolName;

		/** Outer package for the generated skeletal-mesh assets. */
		TNotNull<UObject*> OuterForGeneratedAssets = GetTransientPackage();

		/**
		 * The host-owned target set this tool populates and then works through. Required: the host outlives the
		 * tool and keeps the generated meshes alive through it, so the tool never owns them outright.
		 */
		TNotNull<UMetaHumanSkelMeshTargetSet*> TargetSet;

		/** Optional additions layered onto the archetype; all unset builds the archetype as authored. */
		FInitExtensionParams Extensions;
	};

	/**
	 * Brings the tool up for one character: derives the creation and setup parameters from InParams.Config,
	 * builds and attaches the working face/body meshes, hydrates the live states from InParams.InitialState,
	 * and runs the reproduction pass (body, face-from-body, then any requested variants).
	 *
	 * Returns false when the config cannot produce the meshes - a config whose identity models fail to build, or
	 * whose fixed body catalog does not resolve to a usable mesh pair. Failures are logged; the tool is left
	 * uninitialized and must not be used. On success InParams.TargetSet holds the created meshes.
	 *
	 * Call once. Editor/game thread only.
	 */
	UE_API bool Initialize(const FInitParams& InParams);

	/** The shared target set, or null once the tool has been shut down. */
	UE_API UMetaHumanSkelMeshTargetSet* GetMeshTargets() const;

	/** Supplies the shared target set used by direct tool fixtures and host initialization. */
	UE_API void SetTargetSet(UMetaHumanSkelMeshTargetSet* InTargetSet);

	/** Returns the fixed body catalog from the initialized config. */
	UE_API TConstArrayView<FMetaHumanIdentityBodyMesh> GetAvailableBodyMeshes() const;

	/** Returns the currently selected fixed body name. */
	UE_API FName GetSelectedBodyMesh() const;

	/** Replaces the selected fixed body and re-adapts the face to its combined mesh. */
	UE_API bool SetFixedBodyMesh(FName InBodyMeshName);


	/** Creates a face mesh from the supplied reader. Returns null if construction fails; the caller supplies the outer and owns the UObject result. Editor/game thread only. */
	static USkeletalMesh* CreateFaceMeshFromDna(const FSoftObjectPath& InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader);
	/** Creates a body mesh from the supplied reader. Returns null if construction fails; the caller supplies the outer and owns the UObject result. Editor/game thread only. */
	static USkeletalMesh* CreateBodyMeshFromDna(const FSoftObjectPath& InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader);

	/** Imports compatible body data into a new body mesh. Returns null when the body target is absent or incompatible. The reader is caller-owned. Editor/game thread only. */
	USkeletalMesh* ImportBodyDna(TSharedRef<IDNAReader> InBodyDNAReader);

	/** Creates a physics asset from the archetype and body state. Returns the created asset or null on failure; the result follows normal UObject ownership. Editor/game thread only. */
	UPhysicsAsset* CreatePhysicsAssetForCharacter(UPhysicsAsset* InArchetype, const FString& InCharacterName, TNotNull<UObject*> InOuter, const FBodyState& InBodyState) const;

	// =========================================================================
	// State access & queries (const; never broadcast)
	// =========================================================================

	/** Returns a shared reference to the live face state, not a copy. It is valid while held; this API is not thread-safe. */
	UE_API TSharedRef<const FFaceState> GetFaceState() const;
	/** Returns a shared reference to the live body state, not a copy. It is valid while held; this API is not thread-safe. */
	TSharedRef<const FBodyState> GetBodyState() const;
	/** Returns an independent copy of the live face state. Mutating the copy does not change the tool. */
	TSharedRef<FFaceState> CopyFaceState() const;
	/** Returns an independent copy of the live body state. Mutating the copy does not change the tool. */
	TSharedRef<FBodyState> CopyBodyState() const;
	/** Returns a shallow snapshot containing shared references to the current states. It does not copy either state. */
	FStateSnapshot SnapshotStates() const;
	/** Returns a const reference to the live face evaluation settings. The reference is owned by the tool and must not outlive it. */
	const FMetaHumanSkelMeshToolFaceEvaluationSettings& GetFaceEvaluationSettings() const;

	/** Returns evaluated face gizmo positions as a value array. */
	UE_API TArray<FVector3f> GetFaceGizmos() const;
	/** Writes the position bounds for one face gizmo. Bounds follow the underlying identity model; the reduction and expansion flags match the state API. */
	void GetFaceGizmoPositionBounds(int32 InGizmoIndex, FVector3f& OutMinPosition, FVector3f& OutMaxPosition, float InBBoxReduction, bool bInExpandToCurrent) const;
	/** Writes the rotation bounds for one face gizmo. */
	void GetFaceGizmoRotationBounds(int32 InGizmoIndex, FVector3f& OutMinRotation, FVector3f& OutMaxRotation, bool bInExpandToCurrent) const;
	/** Writes the scale bounds for one face gizmo. */
	void GetFaceGizmoScaleBounds(int32 InGizmoIndex, float& OutMinScale, float& OutMaxScale, bool bInExpandToCurrent) const;
	/** Returns true when the live face state has a landmark referring to InMeshVertexIndex. */
	UE_API bool HasFaceLandmark(int32 InMeshVertexIndex) const;
	/** Returns evaluated face landmark positions as a value array. */
	UE_API TArray<FVector3f> GetFaceLandmarks() const;
	/** Returns body gizmo positions as a value array. */
	TArray<FVector3f> GetBodyGizmos() const;
	/** Returns body constraints, optionally scaled with height, as a value array. */
	TArray<FMetaHumanCharacterBodyConstraint> GetBodyConstraints(bool bInScaleWithHeight) const;
	/** Writes current face model coefficients to OutCoefficients. */
	void GetFaceModelCoefficients(TArray<float>& OutCoefficients) const;
	/** Returns the current body global delta scale. */
	float GetBodyGlobalDeltaScale() const;

	/** Selects the face vertex under InRay, writes hit outputs, and returns its index or the underlying invalid index when no hit exists. */
	UE_API int32 SelectFaceVertex(const FRay& InRay, FVector& OutHitLocation, FVector& OutHitNormal) const;
	/** Selects the body vertex under InRay, writes hit outputs, and returns its index or the underlying invalid index when no hit exists. */
	int32 SelectBodyVertex(const FRay& InRay, FVector& OutHitLocation, FVector& OutHitNormal) const;

	/** Returns measurements; callers attach external user data separately. */
	TMap<FString, float> GetFaceAndBodyMeasurements(const FIdentityModels& InIdentityModels) const;

	/** Writes debug autorigging data to InOutputPath. Failure behavior follows the underlying writer. Editor/game thread only. */
	void WriteDebugAutoriggingData(const FString& InOutputPath) const;

	// =========================================================================
	// Interactive editing (edit state-> reproduce mesh -> broadcast; MeshUpdated inside reproduce, StateChanged last)
	// =========================================================================

	/** Starts an interaction by snapshotting live face and body state. No transaction or delegate broadcast occurs. */
	UE_API void BeginInteraction();
	/** Ends an interaction, discards its snapshots, and commits dirty halves through the tool-owned transaction path. */
	UE_API void EndInteraction();
	/** Restores the interaction snapshots and reproduces attached meshes without a transaction or OnCommitted broadcast. Missing snapshots make this a no-op. */
	UE_API void CancelInteraction();

	/** 
	 * Sets one face gizmo's position from InState, reproduces the face mesh, marks face state dirty, 
	 * and broadcasts a face-state change. Returns evaluated gizmo positions; bounds and symmetry follow the flags. 
	 * Editor/game thread only. 
	 */
	UE_API TArray<FVector3f> SetFaceGizmoPosition(TSharedRef<const FFaceState> InState, int32 InGizmoIndex, const FVector3f& InPosition, bool bInSymmetric, bool bInEnforceBounds);
	
	/** 
	 * Sets one face gizmo's rotation from InState, reproduces the face mesh, marks face state dirty, 
	 * and broadcasts a face-state change. Returns evaluated gizmo positions; bounds and symmetry follow the flags. 
	 * Editor/game thread only. 
	 */
	TArray<FVector3f> SetFaceGizmoRotation(TSharedRef<const FFaceState> InState, int32 InGizmoIndex, const FVector3f& InRotation, bool bInSymmetric, bool bInEnforceBounds);
	
	/** 
	 * Sets one face gizmo's scale from InState, reproduces the face mesh, marks face state dirty, 
	 * and broadcasts a face-state change. Returns evaluated gizmo positions; bounds and symmetry follow the flags. 
	 * Editor/game thread only. 
	 */
	TArray<FVector3f> SetFaceGizmoScale(TSharedRef<const FFaceState> InState, int32 InGizmoIndex, float InScale, bool bInSymmetric, bool bInEnforceBounds);

	/** 
	 * Translates one face landmark from InState, reproduces the face mesh, marks face state dirty, and broadcasts 
	 * a face-state change. Returns evaluated landmark positions; symmetry follows the flag. Editor/game thread only. 
	 */
	UE_API TArray<FVector3f> TranslateFaceLandmark(TSharedRef<const FFaceState> InState, int32 InLandmarkIndex, const FVector3f& InDelta, bool bInSymmetric);

	/**
	 * Translates each indexed face landmark by its corresponding delta, reproduces the face mesh, marks face state dirty, 
	 * and broadcasts one face-state change. The arrays are consumed during the call and must correspond by index. 
	 * Editor/game thread only. 
	 */
	void TranslateFaceLandmarks(const TArray<int32>& InLandmarkIndices, const TArray<FVector3f>& InDeltas);

	/**
	 * Adds a landmark referring to InMeshVertexIndex to the live face state, marks face state dirty, and
	 * broadcasts a face-state change. Landmarks do not change geometry, so no mesh reproduction or MeshUpdated
	 * broadcast occurs.
	 *
	 * Returns the positions of ALL landmarks on the live face state after the add - not just the new one -
	 * evaluated against the current face vertices. One entry per landmark, ordered by landmark index: the same
	 * indices RemoveFaceLandmark and TranslateFaceLandmark take, so the returned array can be used directly to
	 * redraw the landmark set without a follow-up query. Callers that only want the mutation may discard it.
	 */
	UE_API TArray<FVector3f> AddFaceLandmark(int32 InMeshVertexIndex);
	/**
	 * Removes the landmark at InLandmarkIndex (in the range 0 - NumLandmarks-1) from the live face state, marks
	 * face state dirty, and broadcasts a face-state change. Landmarks do not change geometry, so no mesh
	 * reproduction or MeshUpdated broadcast occurs.
	 *
	 * Returns the positions of the REMAINING landmarks, evaluated against the current face vertices, in the same
	 * landmark-index order as AddFaceLandmark. Note the removal re-indexes every landmark after InLandmarkIndex,
	 * so previously held indices must be refreshed from this result.
	 */
	UE_API TArray<FVector3f> RemoveFaceLandmark(int32 InLandmarkIndex);

	/** Replaces face model coefficients, reproduces the face mesh, marks face state dirty, and broadcasts a face state change. The input is read during the call. */
	void SetFaceModelCoefficients(const TArray<float>& InCoefficients);

	/** 
	 * Blends a face region from the supplied start and preset states. On success, installs the result, reproduces the face mesh, marks it dirty, and broadcasts. 
	 * If blending returns no result, the live state is unchanged and current gizmo positions are returned. Editor/game thread only. 
	 */
	TArray<FVector3f> BlendFaceRegion(
		int32 InRegionIndex, 
		const TSharedPtr<const FFaceState>& InStartState, 
		const TArray<TSharedPtr<const FFaceState>>& InPresetStates, 
		TConstArrayView<float> InPresetWeights, 
		EBlendOptions InBlendOptions, 
		bool bInBlendSymmetrically);
	/** 
	 * Blends a body region from the supplied start and preset states. On success, reproduces the body and dependent face, marks body state dirty, 
	 * and broadcasts body then face changes; returns current body gizmos. Editor/game thread only. 
	 */
	TArray<FVector3f> BlendBodyRegion(
		int32 InRegionIndex, 
		EBodyBlendOptions InBodyBlendOptions, 
		const TSharedPtr<const FBodyState>& InStartState, 
		const TArray<TSharedPtr<const FBodyState>>& InPresetStates, 
		TConstArrayView<float> InPresetWeights);

	/** Replaces body constraints with InConstraints, reproduces body and dependent face meshes, marks body state dirty, 
	 * and broadcasts body then face changes. The input is read during the call. Editor/game thread only. 
	 */
	void SetBodyConstraints(const TArray<FMetaHumanCharacterBodyConstraint>& InConstraints);
	/** Sets the body's global delta scale, reproduces body and dependent face meshes, marks body state dirty, 
	 * and broadcasts body then face changes. Editor/game thread only. 
	 */
	void SetBodyGlobalDeltaScale(float InDelta);

	/** Applies face evaluation settings, reproduces the face mesh, marks face state dirty, and broadcasts a face state change. The input is not retained. */
	void ApplyFaceEvaluationSettings(const FMetaHumanSkelMeshToolFaceEvaluationSettings& InFaceEvaluationSettings);
	/** Applies requested eyelash and teeth variants, reproduces the face mesh, marks face state dirty, and broadcasts a face state change. */
	void ApplyEyelashesAndTeethProperties(int32 InEyelashesVariantIndex, const FTeethVariantParams& InTeethParams, bool bInApplyEyelashes, bool bInApplyTeeth, ELodUpdateOption InLodUpdateOption);

	/** Resets the live face state, reproduces the face mesh, marks face state dirty, and broadcasts a face-state change. Editor/game thread only. */
	void ResetFace();
	/**
	 * Reverts the live face state's neck region and re-aligns it to the body (face-from-body pass with a
	 * neutral update). Reproduces the face mesh, marks face state dirty, and broadcasts face-state changes.
	 * Editor/game thread only.
	 */
	void ResetFaceNeckRegion();
	/** Resets the live body state, reproduces body and dependent face meshes, marks body state dirty, and broadcasts body then face changes. Editor/game thread only. */
	void ResetParametricBody();
	/** Fits a non-blendable body to the compatibility body and reproduces dependent meshes. Returns true when applied and false when already blendable. */
	bool ParametricFitToCompatibilityBody();

	// =========================================================================
	// -- State-only variant setters (operate on a caller-supplied state; no tool state touched, no broadcast) --
	// =========================================================================

	/** Applies an eyelash variant to InOutFaceState only. The supplied state is mutated; the tool state and delegates are unchanged. */
	void SetEyelashesVariant(TSharedRef<FFaceState> InOutFaceState, int32 InVariantIndex) const;
	/** Applies teeth settings to InOutFaceState only. The supplied state is mutated; the tool state and delegates are unchanged. */
	void SetTeethVariant(TSharedRef<FFaceState> InOutFaceState, const FTeethVariantParams& InTeethParams) const;
	/** Applies the texture-index high-frequency variant to InOutFaceState only. The supplied state is mutated; the tool state and delegates are unchanged. */
	void SetHighFrequencyVariantFromTextureIndex(TSharedRef<FFaceState> InOutFaceState, int32 InFaceTextureIndex) const;

	// =========================================================================
	// State application, reproduces meshes, and broadcasts; commits persist into CommittedEditState.
	// =========================================================================

	/** Installs a copy of InState, reproduces the face mesh, marks face state dirty, and broadcasts a face state change. */
	void ApplyFaceState(TSharedRef<const FFaceState> InState);
	/** 
	 * Installs a copy of InState, optionally evaluates its pose, reproduces dependent meshes using InUpdateMode, 
	 * and writes debug transforms when requested. The input is not mutated. Marks body state dirty and broadcasts body then face changes. 
	 */
	void ApplyBodyState(const FBodyState& InState, EBodyMeshUpdateMode InUpdateMode, bool bInEvaluateBodyPose, TArray<FTransform>& OutDebugBoneTransforms);
	/** Applies InState only when the body mesh is state-driven. Otherwise it performs no mesh or state update. The input is not mutated. */
	void ApplyBodyStateIfMeshDriven(const FBodyState& InState, EBodyMeshUpdateMode InUpdateMode);

	// =========================================================================
	// Commit
	// =========================================================================

	/** Returns the committed serialized state by const reference. The reference belongs to the tool and must not outlive it. */
	UE_API const FEditState& GetCommittedState() const;

	/** Sets the label used by commit transactions. An empty label selects the default per-commit labels. */
	void SetTransactionLabel(const FText& InLabel);

	/** 
	 * Serializes the live face half into CommittedEditState under a transaction. No-op when clean. 
	 * Commits the face half in an internal transaction. Clean state is a no-op; successful commit broadcasts OnCommitted. Editor/game thread only. 
	 */
	void CommitFaceState();

	/** 
	 * Serializes the live body half into CommittedEditState under a transaction. No-op when clean.
	 * Commits the body half in an internal transaction. Clean state is a no-op; 
	 * serialization failure leaves committed state unchanged and does not broadcast. 
	 */
	void CommitBodyState();

	/** 
	 * Full commit: both halves + evaluation settings/texture index, one transaction. No-op when clean. 
	 * Commits dirty face and body halves in one internal transaction. Clean state is a no-op; 
	 * body serialization failure can commit only the face half. Successful commit broadcasts OnCommitted. */
	void Commit();

	/** 
	 * Discards live divergence entirely: re-hydrates live from CommittedEditState, reproduces the
	 * attached meshes, broadcasts state-changed only (no OnCommitted, no transaction).
	 * Re-hydrates live state from committed state, reconciles attached meshes, and broadcasts state-changed delegates. 
	 * It does not broadcast OnCommitted or open a transaction.
	 */
	void RevertToCommitted();

	//~Begin UCharacterEditToolBase interface
	/**
	 * Detaches the working meshes and drops the identity models. Undo transactions outlive the editing
	 * session, so releasing the models here is what makes a post-teardown ReconcileAfterUndo a no-op
	 * (it early-returns on invalid models) instead of reproducing into released resources.
	 */
	virtual void Shutdown() override;
	//~End UCharacterEditToolBase interface

	// =========================================================================
	// Import & Conform
	// =========================================================================

	/** Imports and fits template mesh data. Returns a detailed status; on failure the live face state is unchanged. Editor/game thread only. */
	EImportErrorCode ImportFromTemplateMeshes(const FIdentityModels& InIdentityModels, const FConformTemplateMeshes& InTemplateMeshes, const FImportFromTemplateParams& InImportParams);

	/** Fits the live face to target vertices. Returns a detailed status; on failure the live face state is unchanged. */
	EImportErrorCode ImportFromTargetVertices(const FIdentityModels& InIdentityModels, const TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& InTargetVertices, const FFitToTargetOptions& InFitToTargetOptions);

	/** Fits the live face to the supplied face reader using the supplied options. Returns false when fitting fails; successful fitting updates meshes and state delegates. The reader is caller-owned. */
	bool FitToFaceDna(TSharedRef<IDNAReader> InFaceDna, const FFitToTargetOptions& InFitToTargetOptions);

	/** Fits the live body to the supplied body reader using InBodyFitOptions. Returns false when fitting fails; successful fitting updates dependent meshes and delegates. The reader is caller-owned. */
	bool FitToBodyDna(TSharedRef<IDNAReader> InBodyDna, EMetaHumanCharacterBodyFitOptions InBodyFitOptions);

	/** Conforms the body from vertices and joint rotations, optionally reposing or estimating joints. Writes a resulting state to OutBodyStateToCommit and returns false when conforming fails. */
	bool ConformBody(const TArray<FVector3f>& InVertices, const TArray<FVector3f>& InJointRotations, bool bInRepose, bool bInEstimateJointsFromMesh, TSharedPtr<FBodyState>& OutBodyStateToCommit);

	/** Applies imported body joints and writes the resulting state to OutBodyStateToCommit. Returns false when the operation fails. */
	bool SetBodyJoints(const TArray<FVector3f>& InTranslations, const TArray<FVector3f>& InRotations, bool bInImportHelperJoints, TSharedPtr<FBodyState>& OutBodyStateToCommit);

	/** Applies imported body vertices and writes the resulting state to OutBodyStateToCommit. Returns false when the operation fails. */
	bool SetBodyMesh(const TArray<FVector3f>& InVertices, bool bInRepositionHelperJoints, TSharedPtr<FBodyState>& OutBodyStateToCommit);

	/** Fits the body to stored body Dna and returns the resulting state for commit. */
	bool ParametricFitToDnaBody(const FEditState& InEditState, const FIdentityModels& InIdentityModels, TSharedPtr<FBodyState>& OutBodyStateToCommit);

	/** Applies a posed body-state buffer to the live body and fits the face from the posed vertices. Returns false when deserialization fails; the input buffer is read but not retained. */
	bool SetToTargetPosedState(const FSharedBuffer& InPosedBodyStateBuffer);

	/** Updates attached meshes for one conform iteration and writes debug bone transforms. Returns false when either mesh target is unavailable. */
	bool UpdateMeshesFromConformIteration(
		const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals,
		const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals,
		const TArray<FVector3f>& InJointPositions,
		const TArray<FRotator3f>& InJointRotations,
		TArray<FTransform>& OutDebugBoneTransforms);

	// =========================================================================
	// Conform helpers
	// =========================================================================

	// Builds conforming input data for the public import entry points.
	static EImportErrorCode GetDataForConforming(
		const FIdentityModels& InIdentityModels, 
		const FConformTemplateMeshes& InTemplateMeshes, 
		const FImportFromTemplateParams& InImportParams, 
		TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& OutVertices);

	/** Builds conforming vertices from body and optional head readers. Writes OutVertices and returns the underlying import status; failure leaves status to the delegated operation. Editor/game thread only. */
	static EImportErrorCode GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InHeadDna, TArray<FVector3f>& OutVertices);
	/** Builds conforming vertices from body and head template meshes, optionally matching by UVs. Writes OutVertices and returns the delegated import status. Editor/game thread only. */
	static EImportErrorCode GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector3f>& OutVertices);
	/** Builds conforming vertices through the float-vector overload, converts them to FVector values in OutVertices, and returns its status. OutVertices is reset before conversion. Editor/game thread only. */
	static EImportErrorCode GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector>& OutVertices);

	/** Extracts conforming joint translations and rotations from InBodyDna into the output arrays and returns the delegated import status. Editor/game thread only. */
	static EImportErrorCode GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations);
	/** Extracts conforming joint translations and rotations from InSkelMesh into the output arrays and returns the delegated import status. The mesh is not owned by this function. Editor/game thread only. */
	static EImportErrorCode GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations);
	/** Extracts joint data through the FVector3f overload, converts both outputs to FVector, resets them first, and returns its status. The mesh is not owned by this function. Editor/game thread only. */
	static EImportErrorCode GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector>& OutJointWorldTranslations, TArray<FVector>& OutJointRotations);

	// =========================================================================
	// DNA
	// =========================================================================

	/** 
	 * Applies InFaceDna and returns the merged reader used for the face, or nullptr when 
	 * no compatible face target exists, the Dna is incompatible, or face Dna merging fails. 
	 * It writes bOutFaceMeshWasUpdated and OutFaceMesh when a face mesh is updated. 
	 * When InFaceDna has blendshapes, it creates a new face skeletal mesh, replaces 
	 * the stored face mesh target, creates a fresh face Dna map, and returns that mesh through OutFaceMesh. 
	 * Joint-only Dna updates the existing face mesh in place and returns that mesh through OutFaceMesh. 
	 * The returned raw mesh pointer is not owned by this function; normal UObject ownership applies. 
	 * This is UObject/editor/game-thread work and is not thread-safe. 
	 */
	TSharedPtr<IDNAReader> ApplyFaceDna(
		const FEditState& InEditState, 
		const FIdentityModels& InIdentityModels, 
		TSharedRef<IDNAReader> InFaceDna, 
		ELodUpdateOption InLodUpdateOption, 
		bool bInResettingToArchetypeDNA, 
		bool& bOutFaceMeshWasUpdated, 
		USkeletalMesh*& OutFaceMesh);
	
	/** 
	 * Aligns face and body reader data using the current live face/body states and optional reference data. 
	 * Returns the delegated reader or an unset pointer when the underlying alignment cannot produce one; 
	 * inputs are shared, not retained, and the call is const but not thread-safe. 
	 */
	TSharedPtr<IDNAReader> AlignFaceDnaWithBody(
		const FIdentityModels& InIdentityModels, 
		TSharedPtr<IDNAReader> InFaceDna, 
		TSharedPtr<IDNAReader> InBodyDna, 
		TSharedPtr<IDNAReader> InFaceMeshReferenceDna, 
		bool bInUpdateDescendantFaceJoints) const;

	/**
	 * Serializes the current live face state onto InBaseDna and returns a shared reader result.
	 * The base reader is not modified in place or retained; an unset result indicates
	 * delegated conversion failure. This const query is not thread-safe.
	 */
	UE_API TSharedPtr<IDNAReader> GetFaceDNAFromState(TSharedPtr<IDNAReader> InBaseDna) const;
	
	/** 
	 * Serializes the current live body state onto InBaseDna and returns a shared reader result. 
	 * The base reader is not modified in place or retained; an unset result indicates 
	 * delegated conversion failure. This const query is not thread-safe. 
	 */
	TSharedPtr<IDNAReader> GetBodyDnaFromCurrentState(TSharedPtr<IDNAReader> InBaseDna) const;
	
	/** Updates the attached body mesh from compatible reader data in place. Returns false when no body target exists or the update fails. */
	bool UpdateBodyMeshFromDnaInPlace(TSharedRef<IDNAReader> InBodyDNAReader);

	// =========================================================================
	// Reconfiguration / outputs
	// =========================================================================

	/** Sets the live body type, reproduces dependent meshes using InUpdateMode, marks body state dirty, and broadcasts body then face state changes. */
	void SetMetaHumanBodyType(EMetaHumanBodyType InBodyType, EBodyMeshUpdateMode InUpdateMode);
	
	/** 
	 * Sets the body type, duplicates and reattaches InPrebuiltBodyMesh, and updates the face. 
	 * Writes the duplicate to OutBodyMesh. It does not rebuild a reader map; callers own the duplicate through UObject ownership.
	 * Re-attaches the body target internally.
	 */
	void SetMetaHumanBodyTypeWithPrebuiltMesh(EMetaHumanBodyType InBodyType, TNotNull<USkeletalMesh*> InPrebuiltBodyMesh, TNotNull<UObject*> InMeshOuter, USkeletalMesh*& OutBodyMesh);
	
	/** Writes current debug bone transforms to OutDebugBoneTransforms, or clears it when no body target is available. */
	void GetDebugBoneTransforms(TArray<FTransform>& OutDebugBoneTransforms) const;

	/** Creates a combined face and body mesh at InAssetPath. Returns null when either target is unavailable or creation fails. */
	USkeletalMesh* CreateCombinedFaceAndBodyMesh(const FString& InAssetPath) const;

	/** Updates InOutPhysicsAsset from the live body state. The asset is caller-owned and mutated in place. */
	void UpdatePhysicsAssetFromBodyState(TNotNull<UPhysicsAsset*> InOutPhysicsAsset) const;

	/** Applies caller-provided face and body ABP paths to the supplied meshes. */
	static void EnableSkeletalPostProcessing(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, const FSoftObjectPath& InFaceABP, const FSoftObjectPath& InBodyABP);
	/** Clears post-process animation blueprints on each non-null input mesh. Meshes remain caller-owned; null inputs are ignored. Editor/game thread only. */
	static void DisableSkeletalPostProcessing(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh);

	/** Reads the editing CVar and selects the face-edit LOD update scope. */
	static ELodUpdateOption GetUpdateOptionForEditing();

protected:
	//~Begin UCharacterEditToolBase interface
	/**
	 * Re-hydrates live from the undo-restored CommittedEditState, reproduces the attached meshes,
	 * and broadcasts — the base runs this under bSuppressCommit (no nested transaction, no persist).
	 */
	virtual void ReconcileAfterUndo() override;
	//~End UCharacterEditToolBase interface

private:
	/**
	 * Controls the post-initialize body, face-from-body, and variant reproduction pass. Derived from the config
	 * and the init params by Initialize; not part of the tool's public surface.
	 */
	struct FSetupParams
	{
		/** Model extensions to apply after face-from-body; carried through from FInitParams. */
		FInitExtensionParams Extensions;

		/** Evaluate the face state into the face mesh before running face-from-body. */
		bool bEvaluateFaceStateBeforeFaceFromBody = false;

		/** Update the face neutral only when face DNA is present; otherwise always update. */
		bool bUpdateNeutralOnlyWithFaceDna = false;
	};

	/**
	 * Builds the working face/body meshes and their DNA maps from InParams, hydrates the live states from
	 * InEditState (seeding CommittedEditState), and attaches the meshes as targets. Returns an empty result when
	 * mesh construction or state hydration fails, leaving the tool uninitialized.
	 */
	bool BuildMeshesAndHydrateStates(const FEditState& InEditState, const FCreationParams& InParams);

	/**
	 * Reproduces attached meshes, adapts face state from body state, and applies any requested variants.
	 * It does not dirty committed state or broadcast delegates.
	 * Missing targets cause an early no-op. Editor/game thread only.
	 */
	void Setup(const FEditState& InEditState, const FSetupParams& InParams);

	/** Attaches a face mesh and its DNA map to the shared target set. */
	void AttachFaceMeshTarget(USkeletalMesh* InFaceMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap);

	/** Attaches a body mesh and its DNA map to the shared target set. */
	void AttachBodyMeshTarget(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap);

	/** Re-adapts the face after a fixed body mesh replacement and returns whether the face state was rebuilt. */
	bool RebuildFaceForFixedBody();

	/** Reproduces the face mesh and broadcasts MeshUpdated when a target is attached. */
	void ReproduceFace(const FMetaHumanRigEvaluatedState& InFaceEval, ELodUpdateOption InLodUpdateOption);

	/** Reproduces the body mesh and broadcasts MeshUpdated when a target is attached. */
	void ReproduceBody(const FMetaHumanRigEvaluatedState& InBodyEval, ELodUpdateOption InLodUpdateOption, bool bInUpdateDnaState);

	/**
	 * Derives a new face state from the current body state (via neck-adapt when NeckAdaptParams is set, or
	 * FaceFromBodyCore otherwise) and reproduces the dependent face mesh.
	 * Internal operation: preserves the tool's state and mesh-update contract.
	 * ReproduceFaceAfterBody -> OnFaceMeshUpdated(false). Callers fire the state-changed pair.
	 */
	void UpdateFaceFromBody(ELodUpdateOption InLodUpdateOption, bool bInUpdateNeutral);

	/**
	 * Resolves the combined head+body mesh the neck-adapt algorithm runs against, or null when the caller-supplied
	 * catalog lookup cannot produce one. Requires NeckAdaptParams to be set. Logs the failure, so callers only need
	 * to skip their neck-adapt work; every neck-adapt path routes through here so they all fail identically.
	 */
	USkeletalMesh* ResolveNeckAdaptCombinedMesh() const;


private:

	// Identity models for this editing context (seeded by Initialize from FCreationParams). Stored so
	// RevertToCommitted/ReconcileAfterUndo can re-hydrate the live states with no caller on the stack.
	TSharedPtr<FIdentityModels> IdentityModels;

	/** Identity configuration used to resolve fixed body selections. */
	UPROPERTY()
	TObjectPtr<const UMetaHumanSkeletalMeshEditToolConfig> Config;

	/**
	 * Combined mesh corresponding to the current fixed body selection. Reflected for GC keep-alive but
	 * NonTransactional, for the same reason TargetSet is: it is runtime state re-derived from the selected body,
	 * and its two companions - the attached body target and ActiveFixedBodyMeshName below - are not restored by
	 * undo either. Letting the transaction buffer rewind this one alone would neck-adapt the face against a
	 * different body than the one actually attached. ReconcileAfterUndo re-resolves it alongside them.
	 */
	UPROPERTY(NonTransactional)
	TObjectPtr<USkeletalMesh> FixedBodyCombinedMesh;

	/** Runtime name of the body represented by the currently attached fixed-body mesh target and combined mesh. */
	FName ActiveFixedBodyMeshName;

	/**
	 * Outer for the meshes this tool generates, from Initialize. A fixed-body swap duplicates the catalog mesh
	 * into it rather than attaching the catalog asset directly: the preview-material tool writes its dynamic
	 * instances into the attached mesh's slots, which would otherwise dirty shared content.
	 */
	UPROPERTY()
	TObjectPtr<UObject> OuterForGeneratedAssets;

	/**
	 * The host-owned targets, supplied by Initialize. NonTransactional so undo cannot swap the tool onto a
	 * different set. Null before Initialize and after Shutdown, which makes a post-teardown reconcile a no-op.
	 */
	UPROPERTY(NonTransactional)
	TObjectPtr<UMetaHumanSkelMeshTargetSet> TargetSet;

	// Serialized state
	UPROPERTY()
	FMetaHumanSkelMeshToolEditState CommittedEditState;
	
	// Live state
	TSharedRef<FFaceState> FaceState;
	TSharedRef<FBodyState> BodyState;
	TSharedPtr<IDNAReader> FaceDna;     // hydrated from CommittedEditState.FaceDNABuffer
	TSharedPtr<IDNAReader> BodyDna;     // hydrated from CommittedEditState.BodyDNABuffer
	FMetaHumanSkelMeshToolFaceEvaluationSettings FaceEvaluationSettings;

	// Interaction helpers
	TSharedPtr<FFaceState> InteractionFaceSnapshot;   // live snapshot at BeginInteraction (drag baseline)
	TSharedPtr<FBodyState> InteractionBodySnapshot;
	bool bFaceDirtySinceCommit = false;               // cheap no-op-commit gate (no byte compare per drag)
	bool bBodyDirtySinceCommit = false;

	// Read through the shared set above, so there is no second copy to fall out of step.
	USkeletalMesh* GetFaceMeshTarget() const;
	USkeletalMesh* GetBodyMeshTarget() const;
	TSharedPtr<FDNAToSkelMeshMap> GetFaceDnaMap() const;
	TSharedPtr<FDNAToSkelMeshMap> GetBodyDnaMap() const;

	// Merged head+body mesh used for fast outfit resizing while editing (LOD0 only). GC via reflection;
	// Internal tool logic preserves state, mesh, and delegate invariants.
	UPROPERTY(Transient, NonTransactional)
	TObjectPtr<USkeletalMesh> PreviewMergedHeadAndBodyMesh;

	// Non-reflected plain data.
	UE::MetaHuman::FMergedMeshMapping PreviewMergedMeshMapping;

	// Set -> face-from-body runs the neck-adapt algorithm; unset -> state-driven.
	TOptional<FMetaHumanSkelMeshToolNeckAdaptParams> NeckAdaptParams;

	// False when the body mesh is a prebuilt asset rather than deformed from BodyState.
	bool bBodyMeshDrivenByState = true;

	/** Whether fixed-body face adaptation should update the neutral face mesh. */
	bool bUpdateNeutralOnlyWithFaceDna = false;

	// False when there is no body solver (fixed body-mesh mode), making BodyState an inert placeholder that must
	// not be evaluated or serialized - FState::Serialize/Deserialize/GetVerticesAndVertexNormals all check() a
	// solver state. Derived from FIdentityModels::Body at Initialize.
	bool bHasBodyModel = true;

	// Skeletons the DNA-driven mesh construction paths assign to meshes they create.
	//
	// KNOWN GAP: Initialize() does not populate FCreationParams::FaceSkeleton/BodySkeleton (the identity config
	// has no skeleton properties), so on any tool created through it both stay empty. They are only consumed by
	// ApplyFaceDna's blendshape branch (CreateFaceMeshFromDna) and ImportBodyDna (CreateBodyMeshFromDna), which
	// therefore build meshes with no skeleton assigned. Either the config must author them or they should be
	// derived from the built archetype meshes - unresolved, see the original TODO.
	FSoftObjectPath FaceSkeleton;
	FSoftObjectPath BodySkeleton;
};

#undef UE_API
