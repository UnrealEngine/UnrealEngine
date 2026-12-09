// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshDescription.h"
#include "StaticMeshOperations.h"

#include "InterchangeFactoryBase.h"

class UBodySetup;
class UInterchangeBaseNodeContainer;
class UInterchangeSceneNode;
class UInterchangeTransformNode;
class UInterchangeMeshFactoryNode;
class UInterchangeStaticMeshFactoryNode;
class UInterchangeStaticMeshLodDataNode;
class UMaterialInterface;
class USkeletalMesh;
class UStaticMesh;
struct FKAggregateGeom;
struct FSkeletalMaterial;
struct FStaticMaterial;
struct FInterchangeMeshPayLoadKey;
enum class EInterchangeMeshCollision : uint8;

namespace UE::Interchange
{
	struct FMeshPayloadData;
	struct FMeshPayload;
	struct FNaniteAssemblyDescription;
}

namespace UE::Interchange::Private::MeshHelper
{
	/** These are largely copied from StaticMeshImportUtils.h */

	INTERCHANGEIMPORT_API bool AddConvexGeomFromVertices(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const FMeshDescription& MeshDescription,
		FKAggregateGeom& AggGeom
	);

	INTERCHANGEIMPORT_API bool DecomposeConvexMesh(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const FMeshDescription& MeshDescription,
		UBodySetup* BodySetup
	);

	INTERCHANGEIMPORT_API bool AddBoxGeomFromTris(
		const FMeshDescription& MeshDescription, 
		FKAggregateGeom& AggGeom,
		bool bForcePrimitiveGeneration = true
	);

	INTERCHANGEIMPORT_API bool AddSphereGeomFromVertices(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const FMeshDescription& MeshDescription,
		FKAggregateGeom& AggGeom,
		bool bForcePrimitiveGeneration = true
	);

	INTERCHANGEIMPORT_API bool AddCapsuleGeomFromVertices(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const FMeshDescription& MeshDescription,
		FKAggregateGeom& AggGeom
	);

	INTERCHANGEIMPORT_API bool ImportBoxCollision(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const TMap<FInterchangeMeshPayLoadKey, FMeshPayload>& BoxCollisionPayloads,
		UStaticMesh* StaticMesh,
		bool bForcePrimitiveGeneration = true
	);

	INTERCHANGEIMPORT_API bool ImportCapsuleCollision(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const TMap<FInterchangeMeshPayLoadKey, FMeshPayload>& CapsuleCollisionPayloads,
		UStaticMesh* StaticMesh
	);

	INTERCHANGEIMPORT_API bool ImportSphereCollision(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const TMap<FInterchangeMeshPayLoadKey, FMeshPayload>& SphereCollisionPayloads, 
		UStaticMesh* StaticMesh,
		bool bForcePrimitiveGeneration = true
	);

	INTERCHANGEIMPORT_API bool ImportConvexCollision(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		const TMap<FInterchangeMeshPayLoadKey, FMeshPayload>& ConvexCollisionPayloads,
		UStaticMesh* StaticMesh,
		const UInterchangeStaticMeshLodDataNode* LodDataNode
	);

	INTERCHANGEIMPORT_API bool ImportSockets(
		const UInterchangeFactoryBase::FImportAssetObjectParams& Arguments,
		UStaticMesh* StaticMesh,
		const UInterchangeStaticMeshFactoryNode* FactoryNode
	);

	/**
	 * Append SourceMesh's polygon groups to TargetMesh, giving each the material slot name the pipeline assigned it.
	 *
	 * Groups are matched to existing target groups by imported material slot name, which is what makes several
	 * instances of one shared mesh collapse onto a single section. SlotNameRemaps holds every rename the pipeline
	 * made so that does not happen where two instances disagree about a material, keyed by
	 * UInterchangeMeshFactoryNode::MakeMaterialSlotNameRemapKey() against LODIndex and ContributingNodeUid, the LOD and the
	 * contribution SourceMesh belongs to. A group with no entry keeps its name and merges as it always has.
	 *
	 * LODIndex must be the one the caller is appending into, matching what the pipeline recorded; a writer with no
	 * LOD dimension records against INDEX_NONE, which is consulted when the caller's own LOD has no entry.
	 */
	INTERCHANGEIMPORT_API void RemapPolygonGroups(
		const FMeshDescription& SourceMesh,
		FMeshDescription& TargetMesh,
		PolygonGroupMap& RemapPolygonGroup,
		const TMap<FString, FString>& SlotNameRemaps,
		const int32 LODIndex,
		const FString& ContributingNodeUid
	);

	/**
	 * Whether RemapPolygonGroups would give any of SourceMesh's groups a name of its own. Same arguments and same
	 * lookup, so a caller with a shortcut that bypasses the remap can ask whether taking it would lose a rename.
	 */
	INTERCHANGEIMPORT_API bool HasMaterialSlotNameRemap(
		const FMeshDescription& SourceMesh,
		const TMap<FString, FString>& SlotNameRemaps,
		const int32 LODIndex,
		const FString& ContributingNodeUid
	);

	/** Attempts to polygonize a triangulated mesh, based on the existence of the "PolygonAssociation" int32 attribute.
	 *  If the attribute exists and is of the correct type, then SourceMesh is copied into TargetMesh and polygonized.
	 *  If not, TargetMesh remains as-is and this function returns bool.
	 *  This function also tries to retain any existing polygon attributes, that existed before polygonizing, since
	 *  FMeshDescription::PolygonizeMesh obliterates any existing polygon attributes.
	 */
	INTERCHANGEIMPORT_API bool PolygonizeMesh(
		const FMeshDescription& SourceMesh,
		FMeshDescription& TargetMesh
		);

	/* return the result of the global transform with the geometric and pivot transform of the scene node. */
	INTERCHANGEIMPORT_API void AddSceneNodeGeometricAndPivotToGlobalTransform(FTransform& GlobalTransform, const UInterchangeSceneNode* SceneNode, const bool bBakeMeshes, const bool bBakePivotMeshes);

	/** Returns the global transform of SceneNode combined with its geometric and pivot offsets (depending on bBakeMeshes and bBakePivotMeshes). */
	INTERCHANGEIMPORT_API FTransform GetCompleteSceneNodeTransform(
		UInterchangeBaseNodeContainer* BaseNodeContainer, const UInterchangeSceneNode* SceneNode,
		const bool bBakeMeshes, const bool bBakePivotMeshes,
		const FTransform& GlobalOffsetTransform);

	UE_DEPRECATED(5.9, "Use GetCompleteSceneNodeTransform(...) function instead")
	INTERCHANGEIMPORT_API FTransform CalculateCompleteSceneNodeTransform(
		UInterchangeBaseNodeContainer* BaseNodeContainer, const UInterchangeSceneNode* SceneNode,
		const bool bBakeMeshes, const bool bBakePivotMeshes,
		const FTransform& GlobalOffsetTransform,
		const bool bUseTimeZeroAsBindPose = false,
		const TOptional<TPair<FString, FMatrix>>& RootJointParentUidAndGlobalInverseMatrixOptional = TOptional<TPair<FString, FMatrix>>(),
		const bool bProcessingSkeletalMesh = false,
		const bool bAlignSkeletalMeshInScene = false);

	/**
	 * The two names a mesh factory can give the material slot a dependency key asks for. A slot material
	 * dependency key is the raw name the translator produced and is stored verbatim in
	 * FStaticMaterial/FSkeletalMaterial::ImportedMaterialSlotName; the sibling MaterialSlotName that every
	 * by-name lookup in UE matches is one of these two.
	 */
	struct FMaterialSlotNameCandidates
	{
		/** The key sanitized. What the slot is called unless a sibling key of the same mesh sanitized to the same thing. */
		FName SanitizedName;

		/** SanitizedName followed by a hash of the key. What the slot is called when it lost that race. */
		FName DisambiguatedName;
	};
	INTERCHANGEIMPORT_API FMaterialSlotNameCandidates GetMaterialSlotNameCandidates(const FString& ImportedSlotName);

	INTERCHANGEIMPORT_API void SkeletalMeshFactorySetupAssetMaterialArray(TArray<FSkeletalMaterial>& ExistMaterials
		, TMap<FString, FString> ImportedSlotMaterialDependencies
		, const UInterchangeBaseNodeContainer* NodeContainer
		, const bool bIsReimport);

	INTERCHANGEIMPORT_API void StaticMeshFactorySetupAssetMaterialArray(TArray<FStaticMaterial>& ExistMaterials
		, TMap<FString, FString> ImportedSlotMaterialDependencies
		, const UInterchangeBaseNodeContainer* NodeContainer
		, const bool bIsReimport);

	INTERCHANGEIMPORT_API void GeometryCacheFactorySetupAssetMaterialArray(TArray<TObjectPtr<UMaterialInterface>>& ExistMaterials
		, TArray<FName>& MaterialSlotNames
		, TMap<FString, FString> ImportedSlotMaterialDependencies
		, const UInterchangeBaseNodeContainer* NodeContainer
		, const bool bIsReimport);

	INTERCHANGEIMPORT_API void CopyMorphTargetsMeshDescriptionToSkeletalMeshDescription(TArray<FString>& SkeletonMorphCurveMetadataNames
		, const TMap<FString, TOptional<UE::Interchange::FMeshPayloadData>>& LodMorphTargetMeshDescriptions
		, FMeshDescription& DestinationMeshDescription
		, const bool bMergeMorphTargetWithSameName);

#if WITH_EDITOR
	INTERCHANGEIMPORT_API void RemapSkeletalMeshVertexColorToMeshDescription(const USkeletalMesh* SkeletalMesh, const int32 LODIndex, FMeshDescription& MeshDescription);
#endif

	/* Checks name for UBX_, UCX_, MCDCX_, USP_, UCP_ prefixes.*/
	INTERCHANGEIMPORT_API EInterchangeMeshCollision GetMeshCollisionFromName(const FString& Name);

	/* Checks if Name has any of the prefixes mentioned in GetMeshCollisionFromName, without the '_', this primarily used for checking for typos. */
	INTERCHANGEIMPORT_API bool HasPotentialMeshCollisionPrefix(const FString& Name);

#if WITH_EDITOR
	/** Nanite assembly builder helper for static and skeletal meshes. */
	class FInterchangeNaniteAssemblyBuilder
	{
	public:
		~FInterchangeNaniteAssemblyBuilder();

		/**
		 * Create a builder for the given skeletal mesh. The given mesh factory node must hold the mesh part dependency information. 
		 */
		static FInterchangeNaniteAssemblyBuilder Create(USkeletalMesh* SkeletalMesh, const UInterchangeMeshFactoryNode* MeshFactoryNode, const UInterchangeBaseNodeContainer* NodeContainer);

		/**
		 * Create a builder for the given static mesh. The given mesh factory node must hold the mesh part dependency information. 
		 */
		static FInterchangeNaniteAssemblyBuilder Create(UStaticMesh* StaticMesh, const UInterchangeMeshFactoryNode* MeshFactoryNode, const UInterchangeBaseNodeContainer* NodeContainer);

		/**
		 * Add the given FNaniteAssemblyDescription data to the builder. This can be called more than
		 * once in order to merge multiple descriptions into a single skeletal/static mesh assembly.
		 */
		INTERCHANGEIMPORT_API void AddDescription(const TOptional<UE::Interchange::FNaniteAssemblyDescription>& Description);

		class ImplBase;

	private:

		TUniquePtr<ImplBase> Impl;
		explicit FInterchangeNaniteAssemblyBuilder(TUniquePtr<ImplBase> Impl);
	};
#endif
} //ns UE::Interchange::Private::MeshHelper
