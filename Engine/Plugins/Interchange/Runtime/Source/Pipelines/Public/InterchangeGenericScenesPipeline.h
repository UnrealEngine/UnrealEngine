// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InterchangePipelineBase.h"
#include "InterchangePipelineHelper.h"
#include "InterchangeSourceData.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "InterchangeGenericScenesPipeline.generated.h"

#define UE_API INTERCHANGEPIPELINES_API

class ALevelInstance;
class UInterchangeActorFactoryNode;
class UInterchangeLevelFactoryNode;
class UInterchangeStaticMeshFactoryNode;
class UInterchangeLevelInstanceActorFactoryNode;
class UInterchangeTransformNode;
class UInterchangeSceneNode;
class UInterchangeSceneComponentNode;
class UInterchangeSceneVariantSetsNode;
class UInterchangeSceneImportAssetFactoryNode;
class UWorld;

UENUM(BlueprintType)
enum class EInterchangeSceneHierarchyType : uint8
{
	CreateLevelActors UMETA(DisplayName = "Create level actors", ToolTip = "Create actors in the current editor world for all scene nodes in the source hierarchy."),
	CreateLevelInstanceActor UMETA(DisplayName = "Create a level instance actor", ToolTip = "Create a level instance actor referencing a new/existing world containing all scene nodes in the source hierarchy."),
	CreatePackedActor UMETA(DisplayName = "Create a packed level actor", ToolTip = "Create a packed level actor blueprint which packed all meshes from a new/existing world containing all scene nodes in the source hierarchy.")
};

UCLASS(MinimalAPI, BlueprintType, editinlinenew)
class UInterchangeGenericLevelPipeline : public UInterchangePipelineBase
{
	GENERATED_BODY()

public:
	/** The name of the pipeline that will be display in the import dialog. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (StandAlonePipelineProperty = "True", PipelineInternalEditionData = "True"))
	FString PipelineDisplayName;

	/* Set the reimport strategy when reimporting into the level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (SubCategory = "Actors properties", AdjustPipelineAndRefreshDetailOnChange = "True"))
	EReimportStrategyFlags ReimportPropertyStrategy = EReimportStrategyFlags::ApplyNoProperties;

	/* Choose how you want to import the hierarchy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene")
	EInterchangeSceneHierarchyType SceneHierarchyType = EInterchangeSceneHierarchyType::CreateLevelActors;

	/*
	 * If enabled, creates a scene import asset that keeps track of everything the import created, which is needed to reimport the level.
	 * It stores a copy of all of the data used to create the assets and actors, so for very large scenes it can take a long time to create and use a lot of memory.
	 * Only used when importing, as reimporting a level always updates its scene import asset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (ReimportRestrict = "true"))
	bool bCreateSceneImportAsset = true;

	/* If enabled, deletes actors that were not part of the translation when reimporting into a level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (SubCategory = "Reimport Actors"))
	bool bDeleteMissingActors = false;

	/* If enabled, respawns actors that were deleted in the editor prior to a reimport. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (SubCategory = "Reimport Actors"))
	bool bForceReimportDeletedActors = false;

	/* If enabled, recreates assets that were deleted in the editor prior to reimporting into a level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (SubCategory = "Reimport Assets"))
	bool bForceReimportDeletedAssets = false;

	/* If enabled, deletes assets that were not part of the translation when reimporting into a level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (SubCategory = "Reimport Assets"))
	bool bDeleteMissingAssets = false;

	/* If enabled, HierarchicalInstancedStaticMeshComponents will be generated on import instead of InstancedStaticMeshComponents. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (SubCategory = "Component properties", DisplayName = "Use Hierarchical ISM Components"))
	bool bUseHierarchicalISMComponents = false;

	/*
	 * If enabled, the InstancedStaticMeshComponents generated on import will have collision, otherwise they will have no collision.
	 * Every instance of a component with collision gets its own physics body, which can take a very long time and a lot of memory to create
	 * for components with millions of instances.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (SubCategory = "Component properties", DisplayName = "Enable ISM Component Collision"))
	bool bEnableISMComponentCollision = true;

	/* If enabled, place a Level Sequence actor in the level for each Level Sequence built from the scene's animation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (DisplayName = "Create Level Sequence Actors"))
	bool bCreateLevelSequenceActors = false;

	/* If enabled, Level Sequence actors created during a scene import play and loop indefinitely at runtime. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (EditCondition = "bCreateLevelSequenceActors", DisplayName = "Auto Play Level Sequences"))
	bool bAutoPlayLevelSequences = true;

	/**
	 * If enabled, assign an animation onto each skeletal-mesh actor during a scene import.
	 *
	 * This only fills a gap; it never replaces an animation that was already provided. Precedence is
	 * morph pose -> real animation -> scene pose -> nothing:
	 *
	 * - Anything already on the scene node is final. That is either an animation the translator bound itself, or the
	 *   morph pose UInterchangeGenericAnimationPipeline assigns for a mesh instance with non-zero morph-target curve
	 *   weights.
	 * - Otherwise the lexically-first translator-authored animation targeting the actor's skeleton.
	 * - Otherwise the skeleton's scene pose, if "Import Scene Pose" produced one.
	 *
	 * Only an animation the animation pipeline created an AnimSequence factory node for counts. It creates none for a
	 * clip it rejects, for example one that is not frame-aligned at the import frame rate while Frame Alignment is None,
	 * and such a clip is passed over for the next one in this order. An animation already on the scene node stays final
	 * even if rejected. The choice is made while the pipelines run, before any asset exists, so an AnimSequence whose
	 * asset then fails to import is not replaced.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (DisplayName = "Assign Fallback Animations to Skeletal Mesh Actors", ToolTip = "If enabled, assign an imported animation to each skeletal mesh actor that has no animation set up by the source file. This only fills a gap; it never replaces an animation that was already provided."))
	bool bAssignAnimationsToSkeletalMeshActors = false;

	/* If enabled, animations assigned to skeletal-mesh actors during a scene import start playing at runtime. Whether they loop follows the animation pipeline's Loop option. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene", meta = (EditCondition = "bAssignAnimationsToSkeletalMeshActors", DisplayName = "Auto Play Assigned Animations"))
	bool bAutoPlayAssignedAnimations = true;

	/** BEGIN UInterchangePipelineBase overrides */
	UE_API virtual void AdjustSettingsForContext(const FInterchangePipelineContextParams& ContextParams) override;

protected:

	/** Everything this pipeline creates needs a level to live in, so it only supports a scene import. */
	virtual bool CanExecutePipeline() const override
	{
		return IsSceneImportContext();
	}

	UE_API virtual void ExecutePipeline(UInterchangeBaseNodeContainer* InBaseNodeContainer, const TArray<UInterchangeSourceData*>& InSourceDatas, const FString& ContentBasePath) override;
	UE_API virtual void ExecutePostImportPipeline(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FString& NodeKey, UObject* CreatedAsset, bool bIsAReimport) override;
	UE_API virtual void ExecutePostBroadcastPipeline(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FString& NodeKey, UObject* CreatedAsset, bool bIsAReimport) override;

	virtual bool CanExecuteOnAnyThread(EInterchangePipelineTask PipelineTask) override
	{
		return true;
	}
	/** END UInterchangePipelineBase overrides */

	/**
	 * PreImport step called for each translated SceneNode.
	 */
	UE_API virtual void ExecuteSceneNodePreImport(const FTransform& GlobalOffsetTransform, const UInterchangeSceneNode* SceneNode);

	/**
	 * PreImport step called for each translated SceneVariantSetNode.
	 */
	UE_API virtual void ExecuteSceneVariantSetNodePreImport(const UInterchangeSceneVariantSetsNode& SceneVariantSetNode);

	/**
	 * Return a new Actor Factory Node to be used for the given SceneNode.
	 */
	UE_API virtual UInterchangeActorFactoryNode* CreateActorFactoryNode(const UInterchangeBaseNode* TranslatedAssetNode) const;

	UE_DEPRECATED(5.8, "Use CreateActorFactoryNode(const UInterchangeBaseNode* TranslatedAssetNode) instead")
	virtual UInterchangeActorFactoryNode* CreateActorFactoryNode(const UInterchangeSceneNode* SceneNode, const UInterchangeBaseNode* TranslatedAssetNode) const
	{
		return CreateActorFactoryNode(TranslatedAssetNode);
	}

	/**
	 * Return a new Component Factory Node.
	 */
	UE_API virtual void CreateComponentFactoryNode(const UInterchangeSceneComponentNode* TranslatedAssetNode) const;

	/**
	 * Use to set up the given factory node's attributes after its initialization.
	 */
	UE_API virtual void SetUpActorFactoryNode(UInterchangeActorFactoryNode* ActorFactoryNode, const UInterchangeSceneNode* Scenenode, const UInterchangeBaseNode* TranslatedAssetNode) const;

	UE_DEPRECATED(6.0, "Use SetUpActorFactoryNode instead.")
	UE_API virtual void SetUpFactoryNode(UInterchangeActorFactoryNode* ActorFactoryNode, const UInterchangeSceneNode* SceneNode, const UInterchangeBaseNode* TranslatedAssetNode, bool bIsRootJoint = false) const;

	UE_API virtual void PopulateSceneNodesPreImport(TArray<UInterchangeSceneNode*>& SceneNodes,
		TArray<UInterchangeSceneComponentNode*>& SceneComponentNodes) const;

	/**
	 * Use to set up the given factory node's component's attributes after its initialization.
	 */
	UE_API virtual void SetUpComponents(UInterchangeActorFactoryNode* ActorFactoryNode, const UInterchangeSceneNode* SceneNode) const;

	UE_API virtual void SetUpComponentDependencies(UInterchangeActorFactoryNode* ActorFactoryNode, const TArray<FString>& SceneComponentUids) const;
	
	/** Disable this option to not convert Standard(Perspective) to Physical Cameras*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Common Skeletal Meshes and Animations")
	bool bUsePhysicalInsteadOfStandardPerspectiveCamera = true;

protected:
	UInterchangeBaseNodeContainer* BaseNodeContainer = nullptr;
#if WITH_EDITORONLY_DATA
	/*
	 * Factory node created by the pipeline to later create the SceneImportAsset
	 * This factory node must be unique and depends on all the other factory nodes
	 * and its factory must be called after all factories
	 * Note that this factory node is not created at runtime. Therefore, the reimport
	 * of a level will not work at runtime
	 */
	UInterchangeSceneImportAssetFactoryNode* SceneImportFactoryNode = nullptr;
	UInterchangeLevelFactoryNode* LevelFactoryNode = nullptr;
	UInterchangeLevelInstanceActorFactoryNode* LevelInstanceActorFactoryNode = nullptr;

	struct FPostPipelineImportData
	{
		void AddLevelInstanceActor(ALevelInstance* LevelInstanceActor, UWorld* ReferenceWorld);
	private:

		TSet<UWorld*> Worlds;
		TMap<ALevelInstance*, UWorld*> ReferenceWorldPerLevelInstanceToUpdates;
	};

	FPostPipelineImportData PostPipelineImportData;
#endif

	UE_API void CacheActiveJointUids();
	TSet<FString> Cached_ActiveJointUids;

	/** Left default-constructed - meaning "assign nothing" - unless bAssignAnimationsToSkeletalMeshActors. */
	UE::Interchange::PipelineHelper::FAnimationAssignmentResolver AnimationAssignment;

private:
	void CreateActorFactoryNode(const FTransform& GlobalOffsetTransform, const UInterchangeSceneNode* SceneNode);

	/** Create a Level Sequence actor factory node for each Level Sequence factory node the animation pipeline built. */
	void CreateLevelSequenceActorFactoryNodes();
};


#undef UE_API
