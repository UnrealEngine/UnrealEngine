// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanSkeletalMeshEditTool.h"
#include "MetaHumanRigEvaluatedState.h"

class IDNAReader;
class USkeletalMesh;
class UObject;
class FDNAToSkelMeshMap;
class UPhysicsAsset;

namespace UE::MetaHuman
{
	// ------------------------------------------------------------------------
	// StateOps. Pure transforms on FState, DNA, and identity-model values.
	// ------------------------------------------------------------------------
	namespace StateOps
	{
		using FFaceState = FMetaHumanCharacterIdentity::FState;
		using FBodyState = FMetaHumanCharacterBodyIdentity::FState;
		using FIdentityModels = UMetaHumanSkeletalMeshEditTool::FIdentityModels;
		using FEditState = UMetaHumanSkeletalMeshEditTool::FEditState;
		using FTeethVariantParams = UMetaHumanSkeletalMeshEditTool::FTeethVariantParams;
		using EImportErrorCode = UMetaHumanSkeletalMeshEditTool::EImportErrorCode;

		// -- Hydration --
		// Transactional: on false, NEITHER out-param is modified -- the caller's states are left exactly as
		// they were, whichever input (face data, body data, or both) was invalid. Hydration works on internal
		// states and publishes them only after every step (deserialize, fallback, migration) has succeeded.
		// An EMPTY payload is NOT a failure: it is the first-run case and hydrates the archetype state.
		bool HydrateStates(const FEditState& InState, const FIdentityModels& InIdentityModels, TSharedPtr<FFaceState>& OutFaceState, TSharedPtr<FBodyState>& OutBodyState);

		// Converts version-one states in place by re-deriving the face from the body slice and writing the
		// converted head vertices back into the body mesh, so both states are mutated. Failure can occur at different
		// points with partial mutation; callers must discard both states after a false return.
		bool MigrateLegacyV1States(const FIdentityModels& InIdentityModels, FFaceState& InOutFaceState, FBodyState& InOutBodyState);

		// -- DNA --
		// BuildMergedFaceDna returns nullptr when either reader is invalid.
		// Returns a merged reader, or nullptr when either input reader is invalid.
		TSharedPtr<IDNAReader> BuildMergedFaceDna(const FIdentityModels& InIdentityModels, const FBodyState& InBodyState, const FFaceState& InFaceState, TSharedPtr<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InFaceDna, bool bInUpdateDescendentFaceJoints);
		// Returns nullptr when the face Dna is invalid; returns the input face Dna unchanged when the reference/face Dna is incompatible or the body Dna is invalid; otherwise returns an aligned reader when alignment is needed.
		TSharedPtr<IDNAReader> AlignFaceDnaWithBody(const FIdentityModels& InIdentityModels, TSharedPtr<IDNAReader> InFaceMeshReferenceDna, const FBodyState& InBodyState, const FFaceState& InFaceState, TSharedPtr<IDNAReader> InFaceDna, TSharedPtr<IDNAReader> InBodyDna, bool bInUpdateDescendentFaceJoints);
		// Serializes the face state against a caller-supplied base reader. Returns nullptr when the base Dna
		// is absent or face serialization returns no reader.
		TSharedPtr<IDNAReader> FaceStateToDna(const FFaceState& InFaceState, TSharedPtr<IDNAReader> InBaseDna);
		// Serializes the body state against a caller-supplied base reader. Returns nullptr when the base Dna
		// is absent or body serialization returns no reader.
		TSharedPtr<IDNAReader> BodyStateToDna(const FBodyState& InBodyState, TSharedPtr<IDNAReader> InBaseDna);

		// -- Identity-model vertex queries --
		// Returns the face model's LOD0 vertex count for InMeshType.
		int32 GetNumFaceLOD0MeshVertices(const FIdentityModels& InIdentityModels, EHeadFitToTargetMeshes InMeshType);
		// Returns the body's LOD0 vertex count, optionally for the combined mesh.
		// Requires FIdentityModels::Body: a fixed body-mesh identity carries none, so callers must establish that
		// it is valid first.
		int32 GetNumBodyLOD0MeshVertices(const FIdentityModels& InIdentityModels, bool bInCombined);
		// Returns the body-to-combined vertex mapping by value. Requires FIdentityModels::Body, as above.
		TArray<int32> GetBodyToCombinedMapping(const FIdentityModels& InIdentityModels);

		// -- State queries --
		TArray<FVector3f> EvaluateFaceGizmos(const FFaceState& InFaceState);
		// Evaluates face gizmo positions from caller-supplied vertices without changing the state.
		TArray<FVector3f> EvaluateFaceGizmosFromVertices(const FFaceState& InFaceState, const TArray<FVector3f>& InVertices);
		TArray<FVector3f> EvaluateFaceLandmarks(const FFaceState& InFaceState);
		// Evaluates face landmarks from caller-supplied vertices without changing the state.
		TArray<FVector3f> EvaluateFaceLandmarksFromVertices(const FFaceState& InFaceState, const TArray<FVector3f>& InVertices);
		// Writes the face model coefficients to OutCoefficients.
		void GetFaceModelCoefficients(const FFaceState& InFaceState, TArray<float>& OutCoefficients);
		int32 SelectFaceVertex(FFaceState& InOutFaceState, const FRay& InRay, FVector& OutHitVertex, FVector& OutHitNormal);
		// Returns the body's region gizmos by value.
		TArray<FVector3f> GetBodyGizmos(const FBodyState& InBodyState);
		int32 SelectBodyVertex(const FBodyState& InBodyState, const FRay& InRay, FVector& OutHitVertex, FVector& OutHitNormal);
		// Returns body constraints, optionally scaled with height.
		TArray<FMetaHumanCharacterBodyConstraint> GetBodyConstraints(const FBodyState& InBodyState, bool bInScaleWithHeight);
		// Returns the body's global delta scale.
		float GetBodyGlobalDeltaScale(const FBodyState& InBodyState);
		// Returns body measurements and includes face-derived input when the face archetype Dna reader is available; otherwise returns degraded body-only measurements.
		TMap<FString, float> GetFaceAndBodyMeasurements(const FIdentityModels& InIdentityModels, const FFaceState& InFaceState, const FBodyState& InBodyState);

		// -- Face mutation cores. Input const; output a NEW mutated state (UCLASS installs it).
		//    Cores that can reject their arguments return TSharedPtr and yield nullptr WITHOUT mutating --
		// Returns a new state with the gizmo position applied; InState is not mutated.
		TSharedRef<FFaceState> SetGizmoPositionCore(const FFaceState& InState, int32 InGizmoIndex, const FVector3f& InPosition, bool bInSymmetric, bool bInEnforceBounds);
		// Returns a new state with the gizmo rotation applied; InState is not mutated.
		TSharedRef<FFaceState> SetGizmoRotationCore(const FFaceState& InState, int32 InGizmoIndex, const FVector3f& InRotation, bool bInSymmetric, bool bInEnforceBounds);
		// Returns a new state with the gizmo scale applied; InState is not mutated.
		TSharedRef<FFaceState> SetGizmoScaleCore(const FFaceState& InState, int32 InGizmoIndex, float InScale, bool bInSymmetric, bool bInEnforceBounds);
		// Returns a new state with the landmark translated; InState is not mutated.
		TSharedRef<FFaceState> TranslateLandmarkCore(const FFaceState& InState, int32 InLandmarkIndex, const FVector3f& InDelta, bool bInSymmetric);
		// The outer preset array must be non-empty and no larger than the weights. Null preset entries are skipped;
		// an all-null non-empty array may produce a no-op blended copy. The start state is not mutated.
		TSharedPtr<FFaceState> BlendFaceRegionCore(const FFaceState& InStartState, int32 InRegionIndex, const TArray<TSharedPtr<const FFaceState>>& InPresetStates, TConstArrayView<float> InPresetWeights, EBlendOptions InBlendOptions, bool bInBlendSymmetrically);

		// -- Body mutation cores --
		// The outer preset array must be non-empty and no larger than the weights. Null preset entries are skipped;
		// an all-null non-empty array may produce a no-op blended copy. The start state is not mutated.
		TSharedPtr<FBodyState> BlendBodyRegionCore(const FBodyState& InStartState, int32 InRegionIndex, EBodyBlendOptions InBodyBlendOptions, const TArray<TSharedPtr<const FBodyState>>& InPresetStates, TConstArrayView<float> InPresetWeights);

		// -- Face variant / evaluation setters (mutate a caller-supplied state in place) --
		// Mutates InOutFaceState by applying the supplied evaluation scales and head scale.
		void ApplyFaceEvaluationSettings(FFaceState& InOutFaceState, const FMetaHumanSkelMeshToolFaceEvaluationSettings& InSettings);
		// Mutates InOutFaceState; INDEX_NONE or an out-of-range index clears the eyelashes weights.
		void SetEyelashesVariant(FFaceState& InOutFaceState, int32 InVariantIndex);
		// No-op (with an error log) when the model's teeth variant table is shorter than the option table.
		void SetTeethVariant(FFaceState& InOutFaceState, const FTeethVariantParams& InTeethParams);
		// Mutates InOutFaceState by setting teeth expression activations from InTeethParams.
		void SetTeethExpressionActivations(FFaceState& InOutFaceState, const FTeethVariantParams& InTeethParams);
		// Mutates InOutFaceState by clamping the texture index to the available high-frequency variants.
		void SetHighFrequencyVariantFromTextureIndex(FFaceState& InOutFaceState, int32 InFaceTextureIndex);

		// -- Fit / conform solver cores --
		// Returns a fitted face state on success, or nullptr on failure. Remaps EHeadFitToTargetMeshes keys.
		// Every supplied part is validated against the model's LOD0 vertex count before solving.
		// Returns a fitted copy or nullptr when required input is missing, counts mismatch, or fitting fails.
		TSharedPtr<FFaceState> FitFaceToTargetVertices(const FFaceState& InState, const FIdentityModels& InIdentityModels, const TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& InTargetVertices, const FFitToTargetOptions& InOptions);
		// Returns a fitted copy or nullptr when fitting fails; optionally resets its neck region.
		TSharedPtr<FFaceState> FitFaceToDna(const FFaceState& InState, TSharedRef<IDNAReader> InFaceDna, const FFitToTargetOptions& InOptions, bool bInResetNeckRegion);
		// Returns a conformed copy or nullptr when input is empty or the solver fails.
		TSharedPtr<FBodyState> ConformBodyState(const FBodyState& InState, const TArray<FVector3f>& InVertices, const TArray<FVector3f>& InJointRotations, bool bInRepose, bool bInEstimateJointsFromMesh);
		// Returns a copy with joints applied or nullptr for empty/mismatched input or setter failure.
		TSharedPtr<FBodyState> SetBodyJointsState(const FBodyState& InState, const TArray<FVector3f>& InTranslations, const TArray<FVector3f>& InRotations, bool bInImportHelperJoints);
		// Returns a copy with the mesh applied or nullptr for empty input or setter failure.
		TSharedPtr<FBodyState> SetBodyMeshState(const FBodyState& InState, const TArray<FVector3f>& InVertices, bool bInRepositionHelperJoints);
		// Returns nullptr when editor-only fitting is unavailable, including non-editor builds, or when fitting fails.
		TSharedPtr<FBodyState> FitBodyToDna(const FBodyState& InState, TSharedRef<IDNAReader> InBodyDna, EMetaHumanCharacterBodyFitOptions InOptions);
		// Returns a copy with pose evaluation forced on, regardless of the base state's prior flag; returns nullptr when deserialization fails.
		TSharedPtr<FBodyState> DeserializePosedBodyState(const FBodyState& InBaseState, const FSharedBuffer& InPosedBodyStateBuffer);
		// nullptr when the body vertices are empty or the solve fails.
		// Returns a fitted copy or nullptr when body vertices are empty or fitting fails.
		TSharedPtr<FFaceState> FitFaceFromBodyVertices(const FFaceState& InFaceState, const TArray<FVector3f>& InBodyVertices);

		// -- Face-from-body cores. Return a new face state; UCLASS installs it, then MeshOps reproduces the mesh --
		// Returns a new face state containing body pose, vertices, and normals. Does not touch meshes or delegates.
		TSharedRef<FFaceState> FaceFromBodyCore(const FFaceState& InFaceState, const FBodyState& InBodyState);

		// -- Conforming vertex extraction that needs only DNA and identity models.
		//    Out-params are empty on every non-Success return --
		// Clears OutVertices on every non-Success return; corrupt Dna coordinate arrays trigger a hard check rather than an error return.
		EImportErrorCode GetMeshForBodyConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InHeadDna, TArray<FVector3f>& OutVertices);
		// Clears both outputs on failure, including mismatched result counts; writes matching joint translations and rotations on success.
		EImportErrorCode GetJointsForBodyConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations);
	}

	// ------------------------------------------------------------------------
	// MeshOps. Mesh reproduction from StateOps values + meshes/maps + explicit environment inputs.
	// Never broadcasts.
	// ------------------------------------------------------------------------
	namespace MeshOps
	{
		using FFaceState = FMetaHumanCharacterIdentity::FState;
		using FBodyState = FMetaHumanCharacterBodyIdentity::FState;
		using FIdentityModels = UMetaHumanSkeletalMeshEditTool::FIdentityModels;
		using EImportErrorCode = UMetaHumanSkeletalMeshEditTool::EImportErrorCode;

		// -- Mesh reproduction. DNA maps are passed as shared pointers so the
		//    UpdateSkelMeshFromDNA rebuild can be synced back into the caller's shared map object. --
		// The preview merged mesh and mapping are the tool's environment inputs, passed explicitly: null
		// preview mesh = no merged-preview update.
		// Mutates the caller-owned face mesh and optional merged preview; a null preview skips preview mutation. The shared map is synchronized if mesh update rebuilds it, and no delegate is broadcast.
		void ReproduceFaceMesh(USkeletalMesh* InFaceMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, const FFaceState& InFaceState, const FMetaHumanRigEvaluatedState& InVerticesAndNormals, ELodUpdateOption InUpdateOption, USkeletalMesh* InPreviewMergedHeadAndBody, const FMergedMeshMapping* InPreviewMergedMeshMapping);
		// Mutates the caller-owned body mesh and optional merged preview; a null preview skips preview mutation. Updates the shared map when Dna state is written. When bInUpdateDnaState is false, temporarily writes neutral/reference-pose joint data into the body mesh and restores it before returning; this mutation window is not thread-safe. No delegate is broadcast.
		void ReproduceBodyMesh(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, const FBodyState& InBodyState, const FMetaHumanRigEvaluatedState& InVerticesAndNormals, ELodUpdateOption InUpdateOption, bool bInUpdateDnaState, USkeletalMesh* InPreviewMergedHeadAndBody, const FMergedMeshMapping* InPreviewMergedMeshMapping);
		// Temporarily mutates the body reference pose from state and restores it afterward; missing Dna logs a warning and leaves the mesh unchanged.
		void UpdateBodyMeshNeutralJointsFromState(USkeletalMesh* InBodyMesh, const FBodyState& InBodyState);
		// Copies the source bind pose into the caller-owned target face mesh; this mutates the target and does not broadcast.
		void UpdateBindPose(USkeletalMesh* InSourceBodyMesh, USkeletalMesh* InTargetFaceMesh);

		// -- Face-from-body reproduction. UCLASS installs the StateOps face-state result before calling this --
		// Reproduces the installed face state after face-from-body evaluation, then optionally updates the face bind pose from the body. Caller-owned meshes and map are mutated. Preview mutation requires both InPreviewMergedHeadAndBody and InPreviewMergedMeshMapping to be valid; a missing mapping prevents a valid preview update. No delegate is broadcast.
		void ReproduceFaceAfterBody(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, const FFaceState& InInstalledFaceState, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, ELodUpdateOption InUpdateOption, bool bInUpdateNeutral, USkeletalMesh* InPreviewMergedHeadAndBody, const FMergedMeshMapping* InPreviewMergedMeshMapping);

		// -- Neck adaptation. SnapshotNeckAdaptInputs reads the combined mesh; AdaptNeckState is a StateOps transform --
		struct FNeckAdaptInputs
		{
			TArray<FMatrix44f> BodyJoints;
			TArray<FVector3f> CombinedVertices;
		};
		// Snapshots combined-mesh joints and vertices into value-owned inputs; a missing LOD0 description logs a warning and returns empty arrays.
		FNeckAdaptInputs SnapshotNeckAdaptInputs(USkeletalMesh* InCombinedHeadBodyMesh, TSharedRef<IDNAReader> InCombinedArchetypeDna);
		// Returns a new face state from the snapshot without mutating the input state, meshes, or delegates.
		TSharedRef<FFaceState> AdaptNeckState(const FFaceState& InFaceState, const FNeckAdaptInputs& InInputs);

		// -- DNA apply to mesh --
		// Mutates the caller-owned face mesh with joint, skin-weight, and Dna data, then syncs the rebuilt shared map; no delegate is broadcast.
		void ApplyDnaToFaceMeshJointsOnly(USkeletalMesh* InFaceMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, TSharedRef<IDNAReader> InMergedDna);
		// Returns false on reader incompatibility without applying the update; on success mutates the body mesh in place and synchronizes the rebuilt shared map.
		bool UpdateBodyMeshFromDnaInPlace(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, TSharedRef<IDNAReader> InBodyDNAReader);
		// Mutates the body mesh for a build, synchronizes the rebuilt shared map, and refreshes state-derived normals and mesh-description data. This function is void and does not report failures from delegated updates; if a delegated operation fails, partial mesh or map mutation may remain.
		void UpdateBodyMeshFromDnaForBuild(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, TSharedRef<IDNAReader> InBodyDNAReader, const FBodyState& InBodyState);

		// -- Conform iteration writes and debug bones --
		//    OutDebugBoneTransforms is RESET on entry, so the failure/skip paths hand back an empty array,
		//    never stale caller data --
		// Resets OutDebugBoneTransforms on entry; missing body reader returns false with empty output. On success mutates both caller-owned meshes in place and returns true; both face and body reproduction use LOD0Only regardless of other reproduction options. It never broadcasts.
		bool UpdateMeshesFromConformIteration(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, const FFaceState& InFaceState, const FBodyState& InBodyState, const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, const TArray<FVector3f>& InJointPositions, const TArray<FRotator3f>& InJointRotations, TArray<FTransform>& OutDebugBoneTransforms);
		// Resets the output, then fills debug transforms when a body reader exists; a missing reader logs a warning and leaves the output empty.
		void GetDebugBoneTransforms(USkeletalMesh* InBodyMesh, TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap, const FBodyState& InBodyState, TArray<FTransform>& OutDebugBoneTransforms);

		// -- Physics and combined mesh --
		// Mutates the caller-owned physics asset's body volumes and non-user constraints; user constraints are preserved, and there is no return status or delegate broadcast.
		void UpdatePhysicsAssetFromBodyState(TNotNull<UPhysicsAsset*> InPhysicsAsset, const FBodyState& InBodyState);
		// Delegates to the asset-creating merge path with InAssetPathAndName and returns the newly created UObject pointer. Ownership and persistence follow that merge path's outer convention; measurement attachment remains the caller's responsibility.
		USkeletalMesh* CreateCombinedFaceAndBodyMesh(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, const FString& InAssetPathAndName);

		// -- Template-mesh conforming extraction (touches meshes, so it belongs in MeshOps).
		//    Out-params are EMPTY on every non-Success return (matches the StateOps DNA siblings) --
		// Clears OutVertices on entry and on every non-Success result; invalid readers, meshes, or extraction failures return an error. In non-editor builds, editor-only extraction is not performed; the output remains empty and the function returns Success.
		EImportErrorCode GetDataForConforming(const FIdentityModels& InIdentityModels, const UMetaHumanSkeletalMeshEditTool::FConformTemplateMeshes& InTemplateMeshes, const UMetaHumanSkeletalMeshEditTool::FImportFromTemplateParams& InImportParams, TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& OutVertices);
		// Clears OutVertices on entry and on every failure; invalid templates, readers, or mappings return an error. In non-editor builds, editor-only extraction is not performed; the output remains empty and the function returns Success.
		EImportErrorCode GetMeshForBodyConformingFromMeshes(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector3f>& OutVertices);
		// Clears both outputs on entry and on every failure, including an unmapped bone; successful outputs are sized to the reader's joint count. In non-editor builds, editor-only extraction is not performed; both outputs remain empty and the function returns Success.
		EImportErrorCode GetJointsForBodyConformingFromMesh(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations);
	}

	// ------------------------------------------------------------------------
	// Construction. Builds editing state, meshes, and identity models.
	// ------------------------------------------------------------------------
	namespace Construction
	{
		using FBodyState = FMetaHumanCharacterBodyIdentity::FState;
		using FIdentityModels = UMetaHumanSkeletalMeshEditTool::FIdentityModels;
		using FIdentityModelInitParams = UMetaHumanSkeletalMeshEditTool::FIdentityModelInitParams;
		using FEditState = UMetaHumanSkeletalMeshEditTool::FEditState;
		using FCreationParams = UMetaHumanSkeletalMeshEditTool::FCreationParams;

		/**
		 * Checks the face archetype asset, then uses it to initialize the face model. Failure to load the face archetype
		 * asset or initialize either identity model triggers a check. Optional body and combined-body archetype DNA paths
		 * are loaded when non-empty; their readers remain unset if the optional loads fail. The returned shared pointers
		 * refer to the initialized models.
		 */
		FIdentityModels CreateIdentityModels(const FIdentityModelInitParams& InParams);

		/**
		 * Creates and populates a face skeletal mesh from InDNAReader using InSkeleton and InOuter for the generated
		 * object name and package path. InOuter supplies the package in which the mesh is created. Returns nullptr when
		 * mesh generation fails after logging an error; a valid result is populated with face mesh data. The function
		 * does not broadcast a mesh update.
		 */
		USkeletalMesh* CreateFaceMeshFromDna(const FSoftObjectPath& InSkeleton, UObject* InOuter, const TSharedPtr<IDNAReader>& InDNAReader);

		/**
		 * Creates and populates a body skeletal mesh from InDNAReader using InSkeleton and InOuter for the generated
		 * object name and package path. InOuter supplies the package in which the mesh is created. Returns nullptr when
		 * mesh generation fails after logging an error; a valid result is populated with body mesh data. The function
		 * does not broadcast a mesh update.
		 */
		USkeletalMesh* CreateBodyMeshFromDna(const FSoftObjectPath& InSkeleton, UObject* InOuter, const TSharedPtr<IDNAReader>& InDNAReader);

		/**
		 * Builds the face and body working meshes for an editing context. Face DNA with blend shapes takes precedence
		 * for the face mesh, and fixed-body DNA takes precedence for the body mesh. Otherwise, when both
		 * bCreateMeshFromDNA and bBuildArchetypeMeshesFromDna are true, the code attempts to create an
		 * archetype mesh and duplicates it when creation returns one. Otherwise each mesh is duplicated from the caller-supplied archetype mesh. The generated
		 * meshes use InParams.OuterForGeneratedAssets as their outer. The output references are required to be valid on
		 * return; failure to produce either mesh triggers a check.
		 */
		void GetFaceAndBodySkeletalMeshes(const FEditState& InState, const FCreationParams& InParams, USkeletalMesh*& OutFaceMesh, USkeletalMesh*& OutBodyMesh);

		/**
		 * Duplicates InArchetype into InOuter with a unique name based on InCharacterName, then updates its body volumes
		 * and non-user constraints from InBodyState. The returned physics asset is the duplicated UObject; ownership and
		 * persistence follow InOuter. The archetype and outer are required by the operations used here, and the function
		 * returns the duplicated asset after applying the body state, or nullptr when duplication fails.
		 */
		UPhysicsAsset* CreatePhysicsAssetForCharacter(TNotNull<UPhysicsAsset*> InArchetype, const FString& InCharacterName, TNotNull<UObject*> InOuter, const FBodyState& InBodyState);
	}
}
