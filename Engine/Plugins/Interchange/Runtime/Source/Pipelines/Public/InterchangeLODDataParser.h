// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterchangeMeshDefinitions.h"
#include "Templates/Function.h"

class FString;
class UInterchangeBaseNode;
class UInterchangeBaseNodeContainer;
class UInterchangeGenericMeshPipeline;
class UInterchangeMeshLODContainerNode;
class UInterchangeMeshNode;
class UInterchangePipelineMeshesUtilities;
class UInterchangeTransformNode;
class UInterchangeSceneNode;
class UInterchangeStaticMeshFactoryNode;
class UInterchangeStaticMeshLodDataNode;
class UInterchangeSkeletalMeshLodDataNode;
enum class EInterchangeForceMeshType : uint8;
struct FInterchangeLODMeshData;

namespace UE::Interchange::CollisionHelper
{
	TTuple<EInterchangeMeshCollision, FString> GetCollisionMeshType(
		TObjectPtr<UInterchangePipelineMeshesUtilities> PipelineMeshesUtilities,
		const UInterchangeBaseNodeContainer& NodeContainer,
		const FString& NodeUid,
		const TArray<FString>& AllNodeUids,
		bool bImportCollisionAccordingToMeshName
	);
}

//Helper struct that processes an array of NodeUids into LODContainers.
//Template to handle StaticMesh and SkeletalMeshes in one go.
//Difference between SKM and SM is the Collision and SkeletonUID setting for the LODDataNode.
template <class TMeshFactoryType>
struct FInterchangeMeshLODDataParser
{
private:
	using TLODDataNodeType = std::conditional_t<
		std::is_same_v<TMeshFactoryType, UInterchangeStaticMeshFactoryNode>,
		UInterchangeStaticMeshLodDataNode,
		UInterchangeSkeletalMeshLodDataNode
	>;

	TMeshFactoryType* MeshFactoryNode; //The one we are setting up
	const FString MeshFactoryNodeUid;

	UInterchangeBaseNodeContainer& BaseNodeContainer;
	const bool bBakeMeshes;
	const bool bBakePivotMeshes;
	TObjectPtr<UInterchangePipelineMeshesUtilities> PipelineMeshesUtilities;
	UInterchangeGenericMeshPipeline* GenericMeshPipeline;
	FString SourceAssetFileName; //Used for warnings
	const FString SkeletonFactoryNodeUid; //To Set for UInterchangeSkeletalMeshLodDataNode
	bool bConvertStaticsInBoneHierarchyToSkeletals;
	EInterchangeForceMeshType ForceMeshType;

	//
	FTransform GlobalOffsetTransform;
	TMap<int32, TLODDataNodeType*> LODIndexToLodDataNodeMap;
	/*
	* Every slot application made on the factory node so far, across all of its LODs: two meshes that disagree about a
	* slot name collide wherever they land, a LOD of their own not making them compatible. bKeepSectionsSeparate is the
	* one thing confined to a LOD, through ClaimedSlotNamesPerDestinationLOD.
	*/
	TMap<FString, FString> ExistingSlotMaterialDependencies;
	TMap<int32, TSet<FString>> ClaimedSlotNamesPerDestinationLOD;
	TSet<FString> UniqueMeshUids; /*All MeshUids processed (including all LODs).*/
	TSet<FString> NodeUidsTargetingFactoryNode; /*Nodes that we added MeshFactoryNodeUid to as a target node. Nodes can be processed many times (e.g. once per instance of an ISM component when baking meshes), and AddTargetNodeUid doesn't check for duplicates.*/
	TMap<int32, int32> OriginalToCompactLODIndexMap;

	bool bCreatingSkeletalMesh = !std::is_same_v<TMeshFactoryType, UInterchangeStaticMeshFactoryNode>;

	TArray<FString> AllNodeUids; //Used for collission processing, combination of NodeUids and CollisionNodeUids

public:

	explicit FInterchangeMeshLODDataParser(UInterchangeBaseNodeContainer& InBaseNodeContainer,
		TMeshFactoryType* InStaticMeshFactoryNode,
		TObjectPtr<UInterchangePipelineMeshesUtilities> InPipelineMeshesUtilities,
		UInterchangeGenericMeshPipeline* InGenericMeshPipeline,
		const FString& InSourceAssetFileName,
		const FString& InSkeletonFactoryNodeUid = TEXT(""));

	/*
	* Note Regarding CollisionMeshUids:
	*			-If bImportCollision:=false	=> we ignore the CollisionMeshUids array
	*			-If bImportCollision:=true:
	*					--If bImportCollisionAccordingToMeshName:=true	=> we add the CollisionMeshUids as Collisions
	*					--If bImportCollisionAccordingToMeshName:=false	=> we add the CollisionMeshUids as RenderMeshes
	*/
	void ProcessNodeUids(const TArray<FString>& RenderNodeUids, const TArray<FString>& CollisionMeshUids = {});

	TSet<FString> GetUniqueMeshUids() const { return UniqueMeshUids; }

private:

	void CreateMeshLodDataNode(const int32 LODIndex);
	TLODDataNodeType* GetMeshLodDataNode(const int32 MappedLODIndex); //Mapped via OriginalToCompactLODIndexMap.
	void LogWarning(const FText& Text);

	/*
	* The LODs of the factory node a contribution made against LODIndex ends up in: INDEX_NONE goes to every LOD,
	* anything else to its compacted LOD alone, and to none at all when it was dropped for not being imported.
	* The sole authority on that - the geometry is added to these LODs and a slot name rename is recorded against
	* the same ones, which is what lets the factory find the rename for the geometry it is appending.
	*/
	TArray<int32> GetDestinationLODIndices(const int32 LODIndex) const;

	void ProcessCollision(const FString& NodeUid, UInterchangeStaticMeshLodDataNode* LodDataNode, const FTransform& Transform);

	/*
	* bProcessAsSubMesh:= such as Mesh of a MeshLODContainerNode/MeshBundle/ISMComponentNode
	*						we track these, as the ones flagged as sub mesh do not need to be configured via TargetNodes and the AssemblyParts do not need to be set either.
	*/
	struct FMeshTransformTracker
	{
		FMeshTransformTracker()
		{
		}

		FMeshTransformTracker(const FTransform& InMeshTransform)
			: MeshTransform(InMeshTransform)
		{
		}

		FMeshTransformTracker(const FTransform& InMeshTransform, const FString& InContributionDiscriminator)
			: MeshTransform(InMeshTransform)
			, ContributionDiscriminator(InContributionDiscriminator)
		{
		}

		FMeshTransformTracker(const FTransform& InMeshTransform, const FString& InSceneNodeName,
		                      const FTransform& InGeometricTransform, const FTransform& InPivotTransform,
		                      const FString& InSceneNodeUid)
			: MeshTransform(InMeshTransform)
			, SceneNodeName(InSceneNodeName)
			, GeometricTransform(InGeometricTransform)
			, PivotTransform(InPivotTransform)
			, SceneNodeUid(InSceneNodeUid)
		{
			bAdditionalDataSet = true;
		}

		FTransform MeshTransform;
		bool bAdditionalDataSet = false;

		//Additional Data: (received from LODMeshData instead of SceneNode)
		FString SceneNodeName;
		FTransform GeometricTransform;
		FTransform PivotTransform;
		/*
		* The scene node of this one LOD, which is not the node placing it: a LOD container is placed by the single node
		* instancing it, so that is the CurrentSceneNode every entry is processed against. Carries the entry's own
		* material overrides, which are otherwise unreachable, and tells one entry from another where several land in
		* the same LOD; empty where the container was built without one. Deliberately not carried for any transform -
		* this node's local transform is already folded into MeshTransform.
		*/
		FString SceneNodeUid;
		/*
		* Appended to the uid identifying this contribution, for contributions the scene node they are processed
		* against cannot tell apart. That node is the parent of an ISM component, so it answers for neither which of
		* its components a contribution came through nor which instance of that component it is; without both here
		* their slot renames are recorded under one key and overwrite each other, leaving every contribution renamed
		* to the last one's name and merged into its section. Empty wherever the node is enough, which is everywhere
		* else - node uids are unique, so nothing here ever chains two scene nodes.
		*
		* Carried down into the entries of a LOD container, whose own nodes identify them within the container but
		* say nothing about which instance reached it.
		*/
		FString ContributionDiscriminator;
	};
	/*
	* The slot materials one contribution should be applied with: the mesh node's own set, overridden by the set on
	* the node placing it, overridden in turn by the set on the LOD entry's own scene node - least specific first.
	* Only under bBakeMeshes, an unbaked import keeping the mesh node's set as it was translated.
	* An override replaces the material of a slot the mesh has and never introduces one: a translator recording a
	* placing node's whole material list rather than its differences would otherwise contribute slots no section
	* can reference.
	* A mesh node shared by several instances carries the materials of whichever of them the translator made the
	* group's source, so an instance that disagrees records only the slots it differs on against its own scene node.
	* This is where those come back, and the result is the one thing applied - nothing downstream re-reads the nodes.
	*/
	TMap<FString, FString> ResolveSlotMaterialDependencies(const UInterchangeMeshNode& MeshNode, const UInterchangeSceneNode* CurrentSceneNode, const FMeshTransformTracker& MeshTransformTracker) const;

	void ProcessNode(const UInterchangeBaseNode* BaseNode, FMeshTransformTracker MeshTransformTracker, const UInterchangeSceneNode* CurrentSceneNode, const int32 LODIndex, const bool bProcessAsSubMesh, const bool bProcessAsCollision);

	/*
	* Visits the entries of Container this parser processes, each with the LOD index it resolves to when Container is
	* reached with LODIndex (INDEX_NONE: nothing placed it). The one place a container's entries get their LOD index:
	* ProcessNode and FindAllAvailableLODIndices both go through it.
	*/
	void ForEachContainerEntry(const UInterchangeMeshLODContainerNode& Container, const int32 LODIndex, TFunctionRef<void(const FInterchangeLODMeshData& Entry, const int32 EntryLODIndex)> Visit) const;

	//Parses All nodes to identify used LODIndices, sets up OriginalToCompactLODIndexMap, and creates all MeshLodDataNodes.
	void PreProcess(const TArray<FString>& NodeUids);
	//Records the LOD index each mesh resolves to, following the same paths as ProcessNode, so that only LODs receiving a mesh are created.
	void FindAllAvailableLODIndices(const UInterchangeBaseNode* BaseNode, const int32 LODIndex, TSet<int32>& AvailableLODIndices);

	/*
	* Determines whether a single FInterchangeLODMeshData entry from a skeletal LODContainerNode
	* should be processed by this parser instance.
	*
	* When ForceAllMeshAsType suppresses the other pipeline, ALL entries must go to the active
	* parser (there is no redirect target). In the normal case (IFMT_None), skinned entries
	* are routed to the skeletal parser and rigid entries are routed according to bConvertStaticsInBoneHierarchyToSkeletals.
	*
	* Only meaningful for skeletal LODContainerNodes (IsSkinned()==true on the container).
	* For plain LOD groups all entries are always included.
	*/
	bool ShouldIncludeLODContainerEntry(bool bEntryIsSkinned) const;
};