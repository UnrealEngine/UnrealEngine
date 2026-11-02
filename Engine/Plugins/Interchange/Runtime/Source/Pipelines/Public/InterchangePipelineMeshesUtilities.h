// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "InterchangeMeshBaseNode.h"
#include "InterchangeMaterialFactoryNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "InterchangeGenericAssetsPipelineSharedSettings.h"

#include "InterchangePipelineMeshesUtilities.generated.h"

#define UE_API INTERCHANGEPIPELINES_API

DECLARE_LOG_CATEGORY_EXTERN(LogInterchangePipelineMeshesUtilities, Log, All);

class UInterchangeMeshBaseNode;
class UInterchangeMeshNode;

/*
* A mesh instance is a description of a translated scene node that points to a translated mesh asset.
* A mesh instance that points to a mesh node will have only LOD 0 and will point to one scene mesh node.
*/
USTRUCT(BlueprintType)
struct FInterchangeMeshInstance
{
	GENERATED_BODY()

	FInterchangeMeshInstance()
		: ReferenceMeshSkinComposition(EInterchangeMeshSkinCompositionType::NotSkinned)
		, bReferenceMorphTarget(false)
		, bHasMorphTargets(false)
		, bIsGeometryCache(false)
		, bHasTransformAnimationTrack(false)
		, bIsVisible(false)
		, InstancingNode(nullptr)
	{
	}

	//FInterchangeMeshGeometry's cached values:
	//Given that a MeshInstance can instantiate a single FInterchangeGeometry only,
	//	these values are effective caches (so that we don't have to parse the FInterchangeMeshGeometry list with ReferencingMeshGeometryUID)

	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	EInterchangeMeshSkinCompositionType ReferenceMeshSkinComposition; //FInterchangeMeshGeometry::MeshSkinComposition

	bool IsSkinned() const { return ReferenceMeshSkinComposition != EInterchangeMeshSkinCompositionType::NotSkinned; }

	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	bool bReferenceMorphTarget; //FInterchangeMeshGeometry::IsMorphTarget

	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	bool bHasMorphTargets;		//FInterchangeMeshGeometry::HasMoprhTargetDependencies

	//

	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	bool bIsGeometryCache;

	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	bool bHasTransformAnimationTrack;

	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	bool bIsVisible;

	//It is the node that is instantiating a Mesh, for which the FInterchangeMeshInstance 'instance' is created.
	//Instancing node can be:
	//	- UInterchangeSceneNode
	//	- UInterchangeGeometryCacheNode
	//	- UInterchangeInstancedStaticMeshComponentNode
	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	TObjectPtr<const UInterchangeBaseNode> InstancingNode; 

	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesInstance")
	FString ReferencingMeshGeometryUID;

	//Returns true if the associated SceneNode is flagged as DoNotInstantiateInLevel.
	bool DoNotInstantiateInLevel() const;
};

/*
* A mesh geometry is a description of a translated mesh asset node that defines a geometry.
*/
USTRUCT(BlueprintType)
struct FInterchangeMeshGeometry
{
	GENERATED_BODY()

	FInterchangeMeshGeometry()
		: MeshBaseNode(nullptr)
		, bHasTransformAnimationTrack(false)
		, bIsMorphTarget(false)
		, MeshSkinComposition(EInterchangeMeshSkinCompositionType::NotSkinned)
		, bHasMorphTargetDependencies(false)
		, bHasAssemblyPartDependencies(false)
		, AssemblyPartDependenciesArray()
		, AllUnderlyingMeshNodeUidsArray()
		, SkeletonRootBoneUid()
	{
	}

	/**
	 * The UInterchangeMeshNode or UInterchangeMeshLODContainerNode pointer represented by this structure.
	 */
	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesGeometry")
	TObjectPtr<const UInterchangeMeshBaseNode> MeshBaseNode = nullptr;

	/**
	 * All instancing Node Uids.
	 */
	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesGeometry")
	TArray<FString> UidsOfInstancingNodes; //That also identified the FInterchangeMeshInstance.

	/**
	 * A list of all scene nodes that represent sockets attached to this mesh.
	 */
	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesGeometry")
	TArray<FString> AttachedSocketUids;

	/*
	* Indicates that at least 1 of the Instancing Node Uids has a transform animation.
	*/
	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesGeometry")
	bool bHasTransformAnimationTrack;

	/*
	* List of Node Uids that consume this given Geometry (MeshNode).
	*/
	UPROPERTY(EditAnywhere, Category = "Interchange | Pipeline | MeshesGeometry")
	TArray<FString> UidsOfConsumingAssetNodes;


	void SetupMeshGeometry(const UInterchangeBaseNodeContainer& BaseNodeContainer, const UInterchangeMeshBaseNode* InMeshBaseNode);

	bool IsMorphTarget() const { return bIsMorphTarget; }
	bool IsSkinned() const { return MeshSkinComposition != EInterchangeMeshSkinCompositionType::NotSkinned; }
	EInterchangeMeshSkinCompositionType GetMeshSkinCompositionType() const { return MeshSkinComposition; }
	bool HasMorphTargetDependencies() const { return bHasMorphTargetDependencies; };
	bool HasAssemblyPartDependencies() const { return bHasAssemblyPartDependencies; };
	void GetAssemblyPartDependencies(TArray<FString>& AssemblyPartDependencies) const { AssemblyPartDependencies = AssemblyPartDependenciesArray; }
	FString GetSkeletonRootBoneUid() const { return SkeletonRootBoneUid; }

private:

	//Values:
	bool bIsMorphTarget;
	EInterchangeMeshSkinCompositionType MeshSkinComposition;
	bool bHasMorphTargetDependencies;
	bool bHasAssemblyPartDependencies;
	TArray<FString> AssemblyPartDependenciesArray;
	TArray<FString> AllUnderlyingMeshNodeUidsArray;
	FString SkeletonRootBoneUid;
};

/*
* Represents the context UInterchangePipelineMeshesUtilities will use when the client queries data.
*/
USTRUCT(BlueprintType)
struct FInterchangePipelineMeshesUtilitiesContext
{
	GENERATED_BODY()

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FInterchangePipelineMeshesUtilitiesContext() = default;
	FInterchangePipelineMeshesUtilitiesContext(const FInterchangePipelineMeshesUtilitiesContext&) = default;
	FInterchangePipelineMeshesUtilitiesContext(FInterchangePipelineMeshesUtilitiesContext&&) = default;
	FInterchangePipelineMeshesUtilitiesContext& operator=(const FInterchangePipelineMeshesUtilitiesContext&) = default;
	FInterchangePipelineMeshesUtilitiesContext& operator=(FInterchangePipelineMeshesUtilitiesContext&&) = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/**
	 * Whether to force import all meshes as Static Meshes or Skeletal Meshes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Pipeline | MeshesContext")
	EInterchangeForceMeshType ForceMeshType = EInterchangeForceMeshType::IFMT_None;

	/**
	 * If enabled, all static meshes that have a transform animation will be imported as skeletal meshes instead.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Pipeline | MeshesContext")
	bool bConvertStaticsWithAnimatedTransformToSkeletals = false;

	/**
	 * If enabled, all static meshes that have morph targets will be imported as skeletal meshes instead.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Pipeline | MeshesContext", meta = (DisplayName = "Convert Static Meshes with Morph Targets to Skeletal Meshes"))
	bool bConvertStaticsWithMorphTargetsToSkeletals = false;

	/**
	* If enabled, all static meshes nested in bone hierarchies will be imported as skeletal meshes instead.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Pipeline | MeshesContext")
	bool bConvertStaticsInBoneHierarchyToSkeletals = true;

	/**
	 * When querying geometry, this flag will not add MeshGeometry if there is a scene node that points to a geometry.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Pipeline | MeshesContext")
	bool bQueryGeometryOnlyIfNoInstance = true;

	/**
	 * If enabled, all geometry caches will be ignored. The mesh utility will not return any geometry caches.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Pipeline | MeshesContext")
	bool bIgnoreGeometryCaches = false;

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Use bConvertStaticsInBoneHierarchyToSkeletals instead.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use bConvertStaticsInBoneHierarchyToSkeletals instead."))
	bool bImportMeshesInBoneHierarchy_DEPRECATED = true;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Use ForceMeshType instead.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use ForceMeshType instead."))
	bool bConvertStaticMeshToSkeletalMesh_DEPRECATED = false;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Use ForceMeshType instead.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use ForceMeshType instead."))
	bool bConvertSkeletalMeshToStaticMesh_DEPRECATED = false;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Use ForceMeshType instead.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use ForceMeshType instead."))
	bool bIgnoreStaticMeshes_DEPRECATED = false;
#endif // WITH_EDITORONLY_DATA

	bool IsStaticMeshInstance(const FInterchangeMeshInstance& MeshInstance, UInterchangeBaseNodeContainer* BaseNodeContainer);
	bool IsSkeletalMeshInstance(const FInterchangeMeshInstance& MeshInstance, UInterchangeBaseNodeContainer* BaseNodeContainer);
	bool IsGeometryCacheInstance(const FInterchangeMeshInstance& MeshInstance);
	bool IsStaticMeshGeometry(const FInterchangeMeshGeometry& MeshGeometry);
	bool IsSkeletalMeshGeometry(const FInterchangeMeshGeometry& MeshGeometry);
	bool IsGeometryCacheGeometry(const FInterchangeMeshGeometry& MeshGeometry);

	UE_DEPRECATED(5.8, "Use IsSkeletalMeshInstance(const FInterchangeMeshInstance& MeshInstance, UInterchangeBaseNodeContainer* BaseNodeContainer) instead.")
	inline bool IsSkeletalMeshInstance(const FInterchangeMeshInstance& MeshInstance, UInterchangeBaseNodeContainer* BaseNodeContainer, bool& bOutIsStaticMeshNestedInSkeleton)
	{
		bOutIsStaticMeshNestedInSkeleton = false;
		return IsSkeletalMeshInstance(MeshInstance, BaseNodeContainer);
	}
};

/**/
UCLASS(MinimalAPI, BlueprintType)
class UInterchangePipelineMeshesUtilities : public UObject
{
	GENERATED_BODY()
public:
	/**
	* Create an instance of UInterchangePipelineMeshesUtilities.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	static UE_API UInterchangePipelineMeshesUtilities* CreateInterchangePipelineMeshesUtilities(UInterchangeBaseNodeContainer* BaseNodeContainer);

	/**
	* Get the unique IDs of all mesh instances.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllMeshInstanceUids(TArray<FString>& MeshInstanceUids) const;

	/**
	* Iterate over all mesh instances.
	*/
	UE_API void IterateAllMeshInstance(TFunctionRef<void(const FInterchangeMeshInstance&)> IterationLambda) const;

	/**
	* Get the unique IDs of all skinned mesh instances.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllSkinnedMeshInstance(TArray<FString>& MeshInstanceUids) const;

	/**
	* Iterate over all skinned mesh instances.
	*/
	UE_API void IterateAllSkinnedMeshInstance(TFunctionRef<void(const FInterchangeMeshInstance&)> IterationLambda) const;

	/**
	* Get the unique IDs of all static mesh instances.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllStaticMeshInstance(TArray<FString>& MeshInstanceUids, const bool bAllowNotVisibles = true) const;

	/**
	* Iterate over all static mesh instances.
	*/
	UE_API void IterateAllStaticMeshInstance(TFunctionRef<void(const FInterchangeMeshInstance&)> IterationLambda) const;

	/**
	* Get the unique IDs of all geometry cache instances.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllGeometryCacheInstance(TArray<FString>& MeshInstanceUids) const;

	/**
	* Iterate over all geometry cache instances.
	*/
	UE_API void IterateAllGeometryCacheInstance(TFunctionRef<void(const FInterchangeMeshInstance&)> IterationLambda) const;

	/**
	* Get the unique IDs of all mesh geometry.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllMeshGeometry(TArray<FString>& MeshGeometryUids) const;
		
	/**
	* Iterate over all mesh geometry.
	*/
	UE_API void IterateAllMeshGeometry(TFunctionRef<void(const FInterchangeMeshGeometry&)> IterationLambda) const;

	/**
	* Get the unique IDs of all skinned mesh geometry.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllSkinnedMeshGeometry(TArray<FString>& MeshGeometryUids) const;

	/**
	* Iterate over all skinned mesh geometry.
	*/
	UE_API void IterateAllSkinnedMeshGeometry(TFunctionRef<void(const FInterchangeMeshGeometry&)> IterationLambda) const;

	/**
	* Get the unique IDs of all static mesh geometry.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllStaticMeshGeometry(TArray<FString>& MeshGeometryUids) const;

	/**
	* Iterate over all static mesh geometry.
	*/
	UE_API void IterateAllStaticMeshGeometry(TFunctionRef<void(const FInterchangeMeshGeometry&)> IterationLambda) const;

	/**
	* Get the unique IDs of all geometry cache geometry.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllGeometryCacheGeometry(TArray<FString>& MeshGeometryUids) const;

	/**
	* Iterate over all geometry cache geometry.
	*/
	UE_API void IterateAllGeometryCacheGeometry(TFunctionRef<void(const FInterchangeMeshGeometry&)> IterationLambda) const;

	/**
	* Get the unique IDs of all non-instanced mesh geometry.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllMeshGeometryNotInstanced(TArray<FString>& MeshGeometryUids) const;

	/**
	* Iterate over all non-instanced mesh geometry.
	*/
	UE_API void IterateAllMeshGeometryNotIntanced(TFunctionRef<void(const FInterchangeMeshGeometry&)> IterationLambda) const;

	/**
	* Return true if there is an existing FInterchangeMeshInstance that matches the MeshInstanceUid key.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API bool IsValidMeshInstanceUid(const FString& MeshInstanceUid) const;

	/**
	* Get the instanced mesh from the unique ID.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API const FInterchangeMeshInstance& GetMeshInstanceByUid(const FString& MeshInstanceUid) const;

	/**
	* Return true if there is an existing FInterchangeMeshGeometry that matches the MeshInstanceUid key.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API bool IsValidMeshGeometryUid(const FString& MeshGeometryUid) const;

	/**
	* Get the geometry mesh from the unique ID.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API const FInterchangeMeshGeometry& GetMeshGeometryByUid(const FString& MeshGeometryUid) const;

	/**
	* Get all instanced mesh UIDs that use the mesh geometry unique ID.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API void GetAllMeshInstanceUidsUsingMeshGeometryUid(const FString& MeshGeometryUid, TArray<FString>& MeshInstanceUids) const;

	/**
	* Iterate over all instanced mesh UIDs that use the mesh geometry unique ID.
	*/
	UE_API void IterateAllMeshInstanceUsingMeshGeometry(const FString& MeshGeometryUid, TFunctionRef<void(const FInterchangeMeshInstance&)> IterationLambda) const;

	/**
	* Return a list of skinned FInterchangeMeshInstance UIDs that can be combined together.
	* We cannot create a skinned mesh that has multiple skeleton root nodes. This function returns a combined MeshInstance per skeleton roots.
	* 
	* @Param bUseSingleBoneForConvertedMeshes - If true, the skeleton roots assigned to non-skinned meshes will be using a single bone. Otherwise, the skeleton will follow the hierarchy scene node hierarchy.
	* @Param bVisibleOnly - If true, invisible meshes will be ignored
	*/
	UE_API void GetCombinedSkinnedMeshInstances(TMap<FString, TArray<FString>>& OutMeshInstanceUidsPerSkeletonRootUid,
		bool bUseSingleBoneForConvertedMeshes = false, bool bVisibleOnly = false) const;
	
	/**
	* Return the skeleton root node UID. This is the UID for a UInterchangeSceneNode that has a "Joint" specialized type.
	* Return an empty string if the MeshInstanceUid parameter points to nothing.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API FString GetMeshInstanceSkeletonRootUid(const FString& MeshInstanceUid) const;

	UE_API FString GetMeshInstanceSkeletonRootUid(const FInterchangeMeshInstance& MeshInstance) const;

	/**
	* Return the skeleton root node UID. This is the UID for a UInterchangeSceneNode that has a "Joint" specialized type.
	* Return an empty string if the MeshGeometryUid parameter points to nothing.
	*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	UE_API FString GetMeshGeometrySkeletonRootUid(const FString& MeshGeometryUid) const;

	UE_API FString GetMeshGeometrySkeletonRootUid(const FInterchangeMeshGeometry& MeshGeometry) const;

	/**
    * Returns true if there are nanite assembly mesh-to-mesh dependencies specified by the input meshes.
    */
	UE_API bool HasAssemblyMeshDependencies() const;

	/**
	* Returns true if the given mesh uid is the base or part mesh of a nanite assembly.
	*/
	UE_API bool IsAssemblyMeshUid(const FString& MeshUid) const;


	UFUNCTION(BlueprintCallable, Category = "Interchange | Pipeline | Meshes")
	void SetContext(const FInterchangePipelineMeshesUtilitiesContext& Context) const
	{
		CurrentDataContext = Context;
	}

protected:
	TMap<FString, FInterchangeMeshGeometry> MeshGeometriesPerMeshUid;
	TMap<FString, FInterchangeMeshInstance> MeshInstancesPerMeshInstanceUid;
	TMap<FString, FString> SkeletonRootUidPerMeshUid;
	TSet<FString> AssemblyMeshUids;

	UInterchangeBaseNodeContainer* BaseNodeContainer;

	mutable FInterchangePipelineMeshesUtilitiesContext CurrentDataContext;
};

namespace UE::Interchange::MeshesUtilities
{

	/**
	 * Applies material slot dependencies stored in SlotMaterialDependencies to FactoryNode.
	 * A caller applying several sets of dependencies to one FactoryNode must provide a valid ExistingSlotMaterialDependenciesPtr,
	 * without which a slot name applied twice is silently last-write-wins. It carries the slots applied so far, and is what
	 * lets a colliding slot be given a section of its own, either because bKeepSectionSeparate is set or because the two
	 * applications resolve that slot to different materials. Every name in it keeps the material of the application that
	 * first claimed it, so that a later application agreeing with that one merges into it instead of opening a section.
	 *
	 * ContributingNodeUid identifies the contribution these dependencies came from:
	 * the caller picks whatever tells its contributions apart, and two that can land in the same LOD must not share
	 * one. Every slot renamed here is recorded on the factory node against it, because the geometry backing that slot
	 * still carries the original name and the factory has no other way to tell one contribution from another. It is
	 * only meaningful alongside a valid ExistingSlotMaterialDependenciesPtr, since nothing is ever renamed without one.
	 *
	 * A caller whose applications land in LODs passes the destination LODs of this one. They key the renames it
	 * records, since one contribution can land in more than one LOD, and they pair with a
	 * ClaimedSlotNamesPerDestinationLODPtr the caller owns for the whole factory node, which confines
	 * bKeepSectionsSeparate to the LOD boundary: a LOD chain
	 * reusing one slot name for its own LODs is not a collision, and splitting it would give every LOD a material
	 * array of its own. An empty array is a caller saying this application lands in no LOD at all, so nothing is
	 * applied for it - it carries no geometry, and a slot it opened would be one no section uses. Leaving the
	 * parameter unset is a different thing entirely: renames and claims are then keyed
	 * on INDEX_NONE alone, the one index every LOD falls back to, which is what a caller with no LOD dimension of
	 * its own wants.
	 */
	template<class T>
	void ApplySlotMaterialDependencies(T& FactoryNode
		, const TMap<FString, FString>& SlotMaterialDependencies
		, const UInterchangeBaseNodeContainer& NodeContainer
		, TMap<FString, FString> *ExistingSlotMaterialDependenciesPtr
		, const FString& ContributingNodeUid = FString()
		, const TArray<int32>* DestinationLODIndicesPtr = nullptr
		, TMap<int32, TSet<FString>>* ClaimedSlotNamesPerDestinationLODPtr = nullptr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Interchange::MeshesUtilities::ApplySlotMaterialDependencies);

		if (DestinationLODIndicesPtr && DestinationLODIndicesPtr->IsEmpty())
		{
			//The caller saying this application lands in no LOD. It brings no geometry with it, so it leaves no trace
			//either: no slot on the factory node nothing uses, and no name held in the collision map that a kept
			//application would then be renamed around.
			return;
		}

		bool bKeepSectionsSeparate = false;
		int32 IndexCounter = 0; //Only used to make a new section name unique, so gaps in it are expected
		if (ExistingSlotMaterialDependenciesPtr)
		{
			FactoryNode.GetCustomKeepSectionsSeparate(bKeepSectionsSeparate);
			IndexCounter = ExistingSlotMaterialDependenciesPtr->Num();
		}

		//The LOD indices this application is keyed on, for both the renames it records and the claims it reads and
		//makes. A caller with no LOD dimension is the single INDEX_NONE key every LOD falls back to, so that the
		//distinction is drawn once here rather than at each of the three places downstream that would branch on it.
		const TArray<int32> RecordLODIndices = DestinationLODIndicesPtr ? *DestinationLODIndicesPtr : TArray<int32>{ INDEX_NONE };

		for (const TPair<FString, FString>& SlotMaterialDependency : SlotMaterialDependencies)
		{
			FString NewSlotName = SlotMaterialDependency.Key;
			if (ExistingSlotMaterialDependenciesPtr)
			{
				//A slot already applied under this name needs a section of its own when the caller asked for separate
				//sections, and also when this instance resolves it to a different material: several instances of one
				//shared mesh land on the same slot name, and merging them drops all but one material.
				const FString* AppliedMaterialUid = ExistingSlotMaterialDependenciesPtr->Find(NewSlotName);

				//Without a claim set every name counts as claimed, which is the behaviour a caller that has no LOD
				//dimension to confine the flag to wants.
				auto IsClaimedInDestinationLOD = [ClaimedSlotNamesPerDestinationLODPtr, &RecordLODIndices](const FString& SlotName)
					{
						if (!ClaimedSlotNamesPerDestinationLODPtr)
						{
							return true;
						}
						for (const int32 RecordLODIndex : RecordLODIndices)
						{
							const TSet<FString>* ClaimedSlotNames = ClaimedSlotNamesPerDestinationLODPtr->Find(RecordLODIndex);
							if (ClaimedSlotNames && ClaimedSlotNames->Contains(SlotName))
							{
								return true;
							}
						}
						return false;
					};

				//Splitting because the caller asked for separate sections, as opposed to because the two applications
				//disagree about the material. Only the former rules out joining a section already opened for this
				//material, the flag having no say over a slot it is not confining within a LOD.
				const bool bSplitForSeparateSections = bKeepSectionsSeparate && IsClaimedInDestinationLOD(NewSlotName);

				//Several instances of one shared mesh alternate between a handful of materials, so join a section
				//already opened for this material rather than opening another: a section per instance
				//leaves most of them with no entry in the asset's material array, which
				//UInterchangeMeshFactoryNode::GetSlotMaterialDependencies() collapses by material.
				const FString SectionPrefix = SlotMaterialDependency.Key + TEXT("_Section");

				//The slot already holding this material under some other name, looked for whether or not the name
				//this application came with is free - a coarse instance of a shared mesh resolves two of the slots
				//it inherited to one material, and neither of those names collides with anything. Only where
				//sections may be combined, that collapse leaving one slot per material: a second name for one
				//material is dropped from the dependencies, and the geometry under it then matches no slot and is
				//given the default material. A section opened for this same slot is preferred, so nothing that
				//already resolved moves to a different name.
				FString MatchingSlotName;
				if (!bSplitForSeparateSections)
				{
					FString FallbackSlotName;
					for (const TPair<FString, FString>& ExistingSlot : *ExistingSlotMaterialDependenciesPtr)
					{
						if (ExistingSlot.Value != SlotMaterialDependency.Value || ExistingSlot.Key == SlotMaterialDependency.Key)
						{
							//Its own name already holding this material is the merge-by-name case, which needs no
							//rename and must not record one.
							continue;
						}

						//A section already used in this LOD is one the flag keeps this application out of even though
						//the material agrees - that is what separate sections means inside a LOD. A renamed
						//application only ever claims the name it was given, so the original name going unclaimed is
						//no evidence that the section opened under it is free.
						if (bKeepSectionsSeparate && IsClaimedInDestinationLOD(ExistingSlot.Key))
						{
							continue;
						}

						if (ExistingSlot.Key.StartsWith(SectionPrefix))
						{
							MatchingSlotName = ExistingSlot.Key;
							break;
						}

						if (!bKeepSectionsSeparate && FallbackSlotName.IsEmpty())
						{
							FallbackSlotName = ExistingSlot.Key;
						}
					}

					if (MatchingSlotName.IsEmpty())
					{
						MatchingSlotName = FallbackSlotName;
					}
				}

				//Two reasons an application cannot keep the name it came with: another material holds that name,
				//or its own material already has a slot under a different one. The first opens a section of its
				//own, minted where nothing holds this material yet; the second joins the slot that already holds
				//it, a duplicate being exactly the entry the factory node's collapse would drop.
				const bool bNameHeldByAnotherMaterial = AppliedMaterialUid && (bSplitForSeparateSections || *AppliedMaterialUid != SlotMaterialDependency.Value);
				if (bNameHeldByAnotherMaterial || (!AppliedMaterialUid && !MatchingSlotName.IsEmpty()))
				{
					if (MatchingSlotName.IsEmpty())
					{
						//The counter is reseeded from the map's size on every call and advances for slots that overwrite
						//rather than grow it, so an index it reaches can already be taken. A name already in the map
						//belongs to an earlier application that recorded a rename to it, which minting it again would
						//send to this material.
						while (ExistingSlotMaterialDependenciesPtr->Contains(SectionPrefix + FString::FromInt(IndexCounter)))
						{
							IndexCounter++;
						}
					}

					NewSlotName = MatchingSlotName.IsEmpty() ? SectionPrefix + FString::FromInt(IndexCounter) : MatchingSlotName;
					//The factories merge polygon groups that share a name, so record the name this instance was given
					//against it: this is the only record of it, the geometry still carries SlotMaterialDependency.Key.
					//One record per destination LOD, since the factory looks the rename up with the LOD it is appending into.
					for (const int32 RecordLODIndex : RecordLODIndices)
					{
						FactoryNode.SetMaterialSlotNameRemap(RecordLODIndex, ContributingNodeUid, SlotMaterialDependency.Key, NewSlotName);
					}
				}
				ExistingSlotMaterialDependenciesPtr->Add(NewSlotName, SlotMaterialDependency.Value);
				if (ClaimedSlotNamesPerDestinationLODPtr)
				{
					for (const int32 RecordLODIndex : RecordLODIndices)
					{
						ClaimedSlotNamesPerDestinationLODPtr->FindOrAdd(RecordLODIndex).Add(NewSlotName);
					}
				}
				IndexCounter++;
			}

			// If the dependency value corresponds to a translated node, convert it to the matching factory node UID.
			// Otherwise pass it through as-is (it may be a content path to an existing material)
			if (NodeContainer.GetNode(SlotMaterialDependency.Value))
			{
				const FString MaterialFactoryNodeUid = UInterchangeBaseMaterialFactoryNode::GetMaterialFactoryNodeUidFromMaterialNodeUid(SlotMaterialDependency.Value);
				FactoryNode.SetSlotMaterialDependencyUid(NewSlotName, MaterialFactoryNodeUid);
				if (UInterchangeBaseMaterialFactoryNode* MaterialFactoryNode = Cast<UInterchangeBaseMaterialFactoryNode>(NodeContainer.GetFactoryNode(MaterialFactoryNodeUid)))
				{
					bool IsMaterialImportEnabled = true;
					MaterialFactoryNode->GetCustomIsMaterialImportEnabled(IsMaterialImportEnabled);
					MaterialFactoryNode->SetEnabled(IsMaterialImportEnabled);

					// Create a factory dependency so Material asset are imported before the static mesh asset
					FactoryNode.AddFactoryDependencyUid(MaterialFactoryNodeUid);
				}
			}
			else
			{
				// Content path to an existing material.
				// Preload it so that it can be found via ResolveObject from background threads later
				if (IsInGameThread())
				{
					FSoftObjectPath ContentPath{SlotMaterialDependency.Value};
					if (ContentPath.IsValid())
					{
						ContentPath.TryLoad();
					}
				}
				FactoryNode.SetSlotMaterialDependencyUid(NewSlotName, SlotMaterialDependency.Value);
			}
		}
	}

	template<class T>
	void ReorderSlotMaterialDependencies(T& FactoryNode, const UInterchangeBaseNodeContainer& NodeContainer)
	{
		TMap<FString, FString> SlotMaterialDependencies;
		FactoryNode.GetSlotMaterialDependencies(SlotMaterialDependencies);

		//Empty all slot dependencies, they will be added backin the correct order
		FactoryNode.ResetSlotMaterialDependencies();

		struct FOrderHelper
		{
			int32 Index;
			FString Name;
			FOrderHelper(int32 InIndex, const FString& InName)
				: Index(InIndex)
				, Name(InName)
			{

			}
		};

		TArray<FOrderHelper> KeyReorder;
		KeyReorder.Reserve(SlotMaterialDependencies.Num());

		TArray<FString> MissingSuffixMaterialNames;
		MissingSuffixMaterialNames.Reserve(SlotMaterialDependencies.Num());
		//Reorder material using the skinXX workflow
		for (const TPair<FString, FString>& SlotMaterialDependency : SlotMaterialDependencies)
		{
			const FString& MaterialName = SlotMaterialDependency.Key;
			if (MaterialName.Len() > 6)
			{
				int32 Offset = MaterialName.Find(TEXT("_SKIN"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
				if (Offset != INDEX_NONE)
				{
					// Chop off the material name so we are left with the number in _SKINXX
					FString SkinXXNumber = MaterialName.Right(MaterialName.Len() - (Offset + 1)).RightChop(4);
					if (SkinXXNumber.IsNumeric())
					{
						int32 TmpIndex = FPlatformString::Atoi(*SkinXXNumber);
						if (TmpIndex >= 0)
						{
							KeyReorder.Add(FOrderHelper(TmpIndex, MaterialName));
							continue;
						}
					}
				}
			}
			
			MissingSuffixMaterialNames.Add(MaterialName);
		}

		KeyReorder.Sort([](const FOrderHelper& A, const FOrderHelper& B)
			{
				if (A.Index == B.Index)
				{
					return A.Name < B.Name;
				}
				else
				{
					return A.Index < B.Index;
				}
			});

		//The map is MaterialName, MaterialUid
		TMap<FString, FString> ReorderedSlotMaterialDependencies;
		ReorderedSlotMaterialDependencies.Reserve(SlotMaterialDependencies.Num());

		for (const FOrderHelper& Element : KeyReorder)
		{
			const FString& SlotMaterialUid = SlotMaterialDependencies.FindChecked(Element.Name);
			ReorderedSlotMaterialDependencies.Add(Element.Name, SlotMaterialUid);
		}

		//Add the missing suffix material
		for (const FString& MaterialName : MissingSuffixMaterialNames)
		{
			const FString& SlotMaterialUid = SlotMaterialDependencies.FindChecked(MaterialName); 
			ReorderedSlotMaterialDependencies.Add(MaterialName, SlotMaterialUid);
		}

		check(ReorderedSlotMaterialDependencies.Num() == SlotMaterialDependencies.Num());

		for (const TPair<FString, FString>& SlotMaterialDependency : ReorderedSlotMaterialDependencies)
		{
			FactoryNode.SetSlotMaterialDependencyUid(SlotMaterialDependency.Key, SlotMaterialDependency.Value);
		}
	}
}

#undef UE_API
