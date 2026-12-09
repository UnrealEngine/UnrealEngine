// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "SkelMeshDNAUtils.h"

#include "MetaHumanCharacterIdentity.h"
#include "MetaHumanCharacterBodyIdentity.h"

#define UE_API METAHUMANTECHEDITTOOLS_API

class IDNAReader;
class USkeletalMesh;
class USkeleton;
struct FSkeletalMaterial;
enum class EMetaHumanImportDNAType : uint8;

namespace UE::MetaHuman
{
	struct FMergedMeshMapping;
}

enum class EVertexPositionsAndNormals : uint8
{
	PositionOnly, 	// vertex positions only
	NormalsOnly,	// vertex normals only
	Both			// both vertex positions and normals
};

// Reusable utilities to modify Skeletal Mesh assets from DNA. These utilities depend on MetaHumanCharacter identity types.
struct FMetaHumanSkeletalMeshUtils
{
	enum class EUpdateFlags : uint32
	{
		None = 0,
		BaseMesh = 1 << 0,
		Joints = 1 << 1,
		SkinWeights = 1 << 2,
		DNA = 1 << 3,
		//MorphTargets = 1 << 6, // TODO
		All = MAX_uint32
	};
	FRIEND_ENUM_CLASS_FLAGS(EUpdateFlags);

	/**
	 * Updates only requested DNA channels and rebuilds the mesh; InOutDNAToSkelMeshMap must match the reader/mesh.
	 * Adopts only a valid, nonempty CreateMapForUpdatingNeutralMesh result; otherwise warns and retains the old map.
	 */
	UE_API static void UpdateSkelMeshFromDNA(
		TSharedRef<IDNAReader> InDNAReader, 
		EUpdateFlags InUpdateFlags, 
		TSharedRef<FDNAToSkelMeshMap>& InOutDNAToSkelMeshMap, 
		EMetaHumanCharacterOrientation InCharacterOrientation,
		TNotNull<USkeletalMesh*> OutSkeletalMesh);

	/**
	 * Gives a duplicated mesh its own DNA. DuplicateObject copies the DNA user data but keeps its reference to the
	 * source's UDNA (a separate object outside the mesh's subobject graph), so later DNA writes on the copy would
	 * mutate the source and every other copy made from it. The new DNA is outered to the mesh.
	 * @param InDNAName Name for the new DNA, made unique within the mesh; NAME_None keeps the source DNA's name.
	 * @return false if the mesh carries DNA that could not be duplicated; the mesh then still references the source DNA.
	 */
	UE_API static bool DuplicateDNAIntoMesh(TNotNull<USkeletalMesh*> InOutSkeletalMesh, FName InDNAName = NAME_None);

	/**
	 * Updates and commits the Mesh Description of the input Skeletal Mesh for Import Model LODs of the mesh 
	 */
	UE_API static void UpdateMeshDescriptionFromLODModel(TNotNull<USkeletalMesh*> InSkeletalMesh);

	/**
	 * Updates the vertex, normal, and tangent positions of the input mesh descriptions based on the input Skeletal Mesh Import Model LODs
	 * 
	 * The method uses a subset of 
	 * void FSkeletalMeshLODModel::GetMeshDescription(const USkeletalMesh *InSkeletalMesh, const int32 InLODIndex, FMeshDescription& OutMeshDescription) const
	 * where instead of recreating the mesh description from scratch, vertices, normals, and tangents are updated. If the mesh description
	 * does not match the LOD model, then it falls back to a full MeshDescription update using GetMeshDescription()
	 */
	UE_API static void UpdateMeshDescriptionFromLODModelVerticesNormalsAndTangents(TNotNull<USkeletalMesh*> InSkeletalMesh);

	/**
	 * Compares DNA vertex positions against the caller-provided evaluated state vertices for each DNA mesh.
	 *
	 * InDNAReader and InState must be valid.
	 *
	 * @param InMeshIndicesToCheck Optional DNA mesh indices to check. When empty, every mesh in the DNA is checked.
	 */
	UE_API static bool CompareDnaToStateVertices(
		TSharedPtr<const IDNAReader> InDNAReader, 
		const TArray<FVector3f>& InStateVertices,
		TSharedPtr<const FMetaHumanCharacterIdentity::FState> InState,
		float Tolerance = UE_KINDA_SMALL_NUMBER,
		TConstArrayView<int32> InMeshIndicesToCheck = {});

	// Copy from the FDNAUtilities::CheckDNACompatibility in MetaHuman plugin
	UE_API static bool CheckDNACompatibility(IDNAReader* InDnaReaderA, IDNAReader* InDnaReaderB);

	// Function overloads for body & face states to update the vertex positions of the Import Model in the input Skeletal Mesh
	// based on the input (evaluated) vertices of the state.
	//
	// If InMergedHeadAndBody is provided together with a valid InMergedMeshMapping for the current LOD, the merged mesh's vertex
	// positions are updated as well; updating the merged mesh's normals additionally requires bInUpdateMergedMeshNormals to be true.
	UE_API static void UpdateLODModelVertexPositions(
		TNotNull<USkeletalMesh*> InSkelMesh,
		const FMetaHumanRigEvaluatedState& InVerticesAndNormals,
		const FMetaHumanCharacterIdentity::FState& InState,
		const FDNAToSkelMeshMap& InDNAToSkelMeshMap,
		ELodUpdateOption InUpdateOption, 
		EVertexPositionsAndNormals InVertexUpdateOption,
		TObjectPtr<USkeletalMesh> InMergedHeadAndBody = nullptr,
		const UE::MetaHuman::FMergedMeshMapping* InMergedMeshMapping = nullptr,
		bool bInUpdateMergedMeshNormals = false);

	UE_API static void UpdateLODModelVertexPositions(
		TNotNull<USkeletalMesh*> InSkelMesh,
		const FMetaHumanRigEvaluatedState& InVerticesAndNormals,
		const FMetaHumanCharacterBodyIdentity::FState& InState,
		const FDNAToSkelMeshMap& InDNAToSkelMeshMap,
		ELodUpdateOption InUpdateOption, 
		EVertexPositionsAndNormals InVertexUpdateOption,
		TObjectPtr<USkeletalMesh> InMergedHeadAndBody = nullptr,
		const UE::MetaHuman::FMergedMeshMapping* InMergedMeshMapping = nullptr,
		bool bInUpdateMergedMeshNormals = false);

	/**
	 * Converts component joint positions and rotations in DNA space and converts them to UE coordinates.
	 *
	 * An empty result indicates failure, including a null InDNAToSkelMeshMap or mismatched joint input counts.
	 * InDNAToSkelMeshMap is rebuilt in place via MapJoints() when its mapped joint count does not match the DNA joint count.
	 */
	UE_API static TArray<FTransform> GetUECoordinateComponentTransforms(TNotNull<USkeletalMesh*> InSkelMesh, 
		const TSharedPtr<IDNAReader>& InArchetypeDNAReader, 
		const TArray<FVector3f>& InJointPositions, 
		const TArray<FRotator3f>& InJointRotations,
		FDNAToSkelMeshMap* InDNAToSkelMeshMap, 
		EMetaHumanCharacterOrientation InCharacterOrientation);
	
	/**
	 * Uses an explicit DNA-joint-to-bone mapping instead of FDNAToSkelMeshMap; skips INDEX_NONE entries.
	 * Returns empty when input counts disagree with each other, the reader, or the mapping.
	 */
	UE_API static TArray<FTransform> GetUECoordinateComponentTransforms(TNotNull<USkeletalMesh*> InSkelMesh,
		const TSharedPtr<IDNAReader>& InArchetypeDNAReader,
		const TArray<FVector3f>& InJointPositions,
		const TArray<FRotator3f>& InJointRotations,
		TConstArrayView<int32> InJointToBoneIndices,
		EMetaHumanCharacterOrientation InCharacterOrientation);

	/**
	 * Copies name-matched reference poses using FName; null InBoneNameFilter copies all matches.
	 */
	UE_API static TMap<FName, FTransform> UpdateBindPoseFromSource(TNotNull<USkeletalMesh*> InSourceSkelMesh,
																   TNotNull<USkeletalMesh*> InTargetSkelMesh,
																   const TSet<FName>* InBoneNameFilter = nullptr);

	/**
	 * Writes neutral joint transforms to case-insensitive GetJointName(i) matches using
	 * GetUECoordinateComponentTransforms(Y_UP), including root Y_UP to Z_UP conversion; unmatched bones keep local poses.
	 * Returns updated local transforms by target name, or empty for mismatched counts.
	 */
	UE_API static TMap<FName, FTransform> UpdateBindPoseFromJointTransforms(const TArray<FVector3f>& InJointTranslations,
																			const TArray<FRotator3f>& InJointRotations,
																			TSharedRef<IDNAReader> InArchetypeDna,
																			TNotNull<USkeletalMesh*> InTargetSkelMesh);

	// Optional caller-supplied material policy applied to a face mesh's materials during PopulateSkelMeshData.
	// Use the overload without FMaterialPolicy to leave the imported materials untouched.
	using FMaterialPolicy = TFunctionRef<void(TArray<FSkeletalMaterial>&)>;

	// Attach DNA + finalize (face: optional material policy + recompute tangents; body: PostEditChange).
	// Callers connect dependencies separately.
	UE_API static void PopulateSkelMeshData(TNotNull<USkeletalMesh*> InSkelMesh, TSharedPtr<IDNAReader> InDNAReader, bool bIsFaceMesh);
	UE_API static void PopulateSkelMeshData(TNotNull<USkeletalMesh*> InSkelMesh, TSharedPtr<IDNAReader> InDNAReader, bool bIsFaceMesh, FMaterialPolicy InFaceMaterialPolicy);

	UE_API static void EnableRecomputeTangents(TNotNull<USkeletalMesh*> InSkelMesh);

	UE_API static TArray<FVector3f> GetComponentSpaceJointTranslations(TNotNull<USkeletalMesh*> InSkelMesh);

	/** Get vertices from template static mesh in vertex order of the mesh description */
	UE_API static bool GetStaticMeshVertices(const TNotNull<UStaticMesh*> InTemplateStaticMesh, int32 InLodIndex, TArray<FVector3f>& OutVertices);

	/** Get vertices from template skeletal mesh, using DNAToSkelMeshMap to map vertex order from source model */
	UE_API static bool GetSkeletalMeshVertices(
		const TNotNull<USkeletalMesh*> InTemplateSkeletalMesh,
		int32 InLodIndex,
		const TNotNull<FDNAToSkelMeshMap*> InDNAToSkelMeshMap,
		int32 InDNAMeshIndex,
		TArray<FVector3f>& OutVertices);

	/**
	 * Gets corresponding vertices from template static mesh in the vertex order of the DNA archetype.
	 * Finds corresponding vertices by matching UVs.
	 * UV map of template mesh and DNA archetype should match and should have non-overlapping UVs with each part of the mesh its unique UV space.
	 */
	UE_API static bool GetUVCorrespondingStaticMeshVertices(
		const TNotNull<UStaticMesh*> InTemplateStaticMesh,
		int32 InLodIndex,
		const TSharedPtr<IDNAReader>& InArchetypeDNAReader,
		int32 InDNAMeshIndex,
		TArray<FVector3f>& OutVertices);

	/**
	* Gets corresponding vertices from template skeletal mesh in the vertex order of the DNA archetype.
	* Finds corresponding vertices by matching UVs.
	* UV map of template mesh and DNA archetype should match and should have non-overlapping UVs with each part of the mesh its unique UV space.
	*/
	UE_API static bool GetUVCorrespondingSkeletalMeshVertices(
		const TNotNull<USkeletalMesh*> InTemplateSkelMesh,
		int32 InLodIndex,
		const TNotNull<FDNAToSkelMeshMap*> InDNAToSkelMeshMap,
		const TSharedPtr<IDNAReader>& InArchetypeDNAReader,
		int32 InDNAMeshIndex,
		TArray<FVector3f>& OutVertices);

	/**
	 * Creates a USkeletalMesh asset at the provided path using the DNA interchange system for the given DNA data and name.
	 * The skeletal mesh is imported against the caller-supplied resolved skeleton, which may be null.
	 * If InAssetPath is under Engine/Transient (i.e. contains "Engine/Transient" or "Engine.Transient"), the imported asset's package is flagged RF_Transient after import.
	 */
	UE_API static USkeletalMesh* GetSkeletalMeshAssetFromDNA(const TSharedPtr<IDNAReader>& InDNAReader, const FString& InAssetPath, const FString& InAssetName, USkeleton* InSkeleton);

	UE_API static USkeletalMesh* CreateArchetypeSkelMeshFromDNA(const EMetaHumanImportDNAType InImportDNAType, TSharedPtr<IDNAReader>& OutArchetypeDnaReader, USkeleton* InSkeleton);

	UE_API static FString GetTransientArchetypeMeshAssetName(const EMetaHumanImportDNAType InImportDNAType);
};

ENUM_CLASS_FLAGS(FMetaHumanSkeletalMeshUtils::EUpdateFlags);

#undef UE_API
