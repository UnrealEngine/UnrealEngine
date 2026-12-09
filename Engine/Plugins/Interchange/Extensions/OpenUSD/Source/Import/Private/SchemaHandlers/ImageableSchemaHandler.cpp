// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if USE_USD_SDK

#include "SchemaHandlers/ImageableSchemaHandler.h"

#include "InterchangeUsdContext.h"
#include "InterchangeUsdTranslator.h"
#include "InterchangeUsdTraversalInfo.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDErrorUtils.h"
#include "USDPrimConversion.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/UsdAttribute.h"
#include "UsdWrappers/UsdEditContext.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdRelationship.h"
#include "UsdWrappers/UsdTyped.h"
#include "UsdWrappers/UsdVariantSets.h"
#include "UsdWrappers/VtValue.h"

#include "InterchangeMeshLODContainerNode.h"
#include "InterchangeSceneComponentNodes.h"
#include "InterchangeSceneNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "Async/ParallelFor.h"

#define LOCTEXT_NAMESPACE "ImageableSchemaHandler"

namespace UE::GeomImageableSchemaHandler::Private
{
	using namespace UE::Interchange::USD;

	void HandleVariantStyleLODs(
		const UE::FUsdPrim& Prim,
		UInterchangeSceneNode* ParentSceneNode,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(HandleVariantStyleLODs)

		if (!ParentSceneNode || !Prim)
		{
			return;
		}

		UInterchangeUSDTranslator* CurrentTranslator = UsdContext.GetTranslator();
		if (!CurrentTranslator)
		{
			return;
		}

		UInterchangeBaseNodeContainer* NodeContainer = UsdContext.GetNodeContainer();
		if (!NodeContainer)
		{
			return;
		}

		UE::FUsdVariantSets VariantSets = Prim.GetVariantSets();
		const UE::FUsdVariantSet LODVariantSet = VariantSets.GetVariantSet(UE::Interchange::USD::LODString);
		if (!LODVariantSet.IsValid())
		{
			return;
		}

		const FString ActiveVariant = LODVariantSet.GetVariantSelection();
		if (!IsValidLODName(ActiveVariant))
		{
			return;
		}

		UE::FUsdStage UsdStage = UsdContext.GetUsdStage();

		FTraversalInfo InfoCopy = TraversalInfo;
		InfoCopy.ParentNode = ParentSceneNode;
		InfoCopy.bInsideLODVariant = true;

		const FString LODContainerUid = UInterchangeMeshLODContainerNode::MakeMeshLODContainerUid(ParentSceneNode->GetUniqueID());
		UInterchangeMeshLODContainerNode* LODContainerNode = GetExistingNode<UInterchangeMeshLODContainerNode>(*NodeContainer, LODContainerUid);
		if (!LODContainerNode)
		{
			LODContainerNode = NewObject<UInterchangeMeshLODContainerNode>(NodeContainer);
			NodeContainer->SetupNode(
				LODContainerNode,
				LODContainerUid,
				ParentSceneNode->GetDisplayLabel(),
				EInterchangeNodeContainerType::TranslatedAsset
			);
		}

		bool bSwitchedFromInitialVariant = false;
		TSet<int32> ProcessedLODIndices;
		for (const FString& VariantName : LODVariantSet.GetVariantNames())
		{
			if (!IsValidLODName(VariantName))
			{
				continue;
			}

			{
				// For creating the scene nodes themselves we'll switch the active variant on the currently opened stage
				// (still using the session layer to minimize impact to the actual layer). This mainly so that we can retrieve
				// and fetch and cache the correct material bindings for the LOD meshes. Later on we'll use separate stages
				// with population masks to read the LODs concurrently, and we won't be able to resolve material bindings
				UE::FUsdEditContext Context{UsdStage, UsdStage.GetSessionLayer()};

				bool bSwitchedVariant = VariantSets.SetSelection(UE::Interchange::USD::LODString, VariantName);
				if (!bSwitchedVariant)
				{
					continue;
				}
				bSwitchedFromInitialVariant = true;
			}

			if (UE::FUsdPrim LODPrim = GetLODPrim(Prim, VariantName))
			{
				int32 LODIndex = GetLODIndexFromName(VariantName);
				if (ProcessedLODIndices.Contains(LODIndex))
				{
					USD_LOG_USERWARNING(FText::Format(
						LOCTEXT("LodSubtreeDuplicateLOD", "Ignoring duplicate LOD Index {0} found in Prim '{1}'."),
						LODIndex,
						FText::FromString(Prim.GetPrimPath().GetString())
					));
					continue;
				}

				FHandlerAccumulatedInfo MeshPrimAccumulatedInfo;

				FString PrimPath = LODPrim.GetPrimPath().GetString();
				const bool bAllowSceneNodeGeneration = false;
				CurrentTranslator->TranslatePrimSubtree(LODPrim, InfoCopy, bAllowSceneNodeGeneration, &MeshPrimAccumulatedInfo);
					
				ProcessedLODIndices.Add(LODIndex);

				for (UInterchangeBaseNode* BaseNode : MeshPrimAccumulatedInfo.PrimAssetNodes)
				{
					if (UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(BaseNode); MeshNode && !MeshNode->IsMorphTarget())
					{
						FString OriginalMeshPrimPath = UE::Interchange::USD::GetMeshPrimPath(*MeshNode);

						FTransform MeshTransform = UE::Interchange::USD::GetCombinedTransform(LODPrim, LODPrim.GetStage().GetPrimAtPath(UE::FSdfPath{ *OriginalMeshPrimPath }));

						LODContainerNode->AddMeshForLODIndex(LODIndex, MeshNode->GetUniqueID(), MeshTransform);
					}
				}
			}
			else
			{
				USD_LOG_USERWARNING(FText::Format(
					LOCTEXT(
						"InvalidLodMeshName",
						"Failed to parse a LOD Mesh from variant '{0}' of prim '{1}'. For automatic parsing of LODs, make sure there is a single prim within the variant, named exactly as the variant itself (e.g. 'LOD0', 'LOD1', etc.)"
					),
					FText::FromString(VariantName),
					FText::FromString(Prim.GetPrimPath().GetString())
				));
			}
		}

		// Put the active variant back to what it originally was
		if (bSwitchedFromInitialVariant)
		{
			{
				UE::FUsdEditContext EditContext{UsdStage, UsdStage.GetSessionLayer()};

				const bool bRestoredSelection = VariantSets.SetSelection(UE::Interchange::USD::LODString, ActiveVariant);
				ensure(bRestoredSelection);
			}

			// Recompute our skel cache here if we have any as ancestor, because switching variants could have
			// invalidated some of its internal state about its descendant prims, which we'll need to be OK
			// when handling the payloads
			TraversalInfo.RepopulateSkelCache(UsdStage);
		}

		const FString LODContainerInstanceUid = ParentSceneNode->GetUniqueID() + LODContainerInstanceSuffix;
		UInterchangeSceneNode* LODContainerInstanceNode = GetExistingNode<UInterchangeSceneNode>(*NodeContainer, LODContainerInstanceUid);
		if (!LODContainerInstanceNode)
		{
			LODContainerInstanceNode = NewObject<UInterchangeSceneNode>(NodeContainer);

			NodeContainer->SetupNode(
				LODContainerInstanceNode,
				LODContainerInstanceUid,
				ParentSceneNode->GetDisplayLabel(),
				EInterchangeNodeContainerType::TranslatedScene,
				ParentSceneNode->GetUniqueID()
			);
		}

		// This node gets an actor of its own, attached to the actor of our prim, and hiding that one doesn't hide it
		SetupSceneNodeVisibilityAndTrack(*LODContainerInstanceNode, TraversalInfo, UsdContext);

		LODContainerNode->SetSkeletonDependencyUidFromContent(NodeContainer);
		//Note: for when the LODContainerNode is skinned, we might want to name it something else (legacy named it after the RootBone)
		SetupMeshNodeAssetInstanceUid(UsdContext, LODContainerInstanceNode, LODContainerNode, TraversalInfo);

		AccumulatedInfo.PrimSceneNodes.Add(LODContainerInstanceNode);
	}

	// What we know about the UsdSkel content of the LOD levels of a LodSubtreeAPI prim, collected in a pass
	// over the level subtrees before we translate any of them.
	//
	// We need this up-front because an USkeletalMesh has a single USkeleton shared by all of its LODs, while
	// nothing stops each LOD level subtree from being an independent SkelRoot with its own Skeleton prim
	struct FLodSubtreeSkelInfo
	{
		// Paths of the Skeleton prims that the skinned meshes of each level are bound to, parallel to the
		// level relationship targets. Usually a single entry (or none at all, for static LOD levels)
		TArray<TArray<FString>> BoundSkeletonPathsPerLevel;

		// Traversal info as of the *parent* of each Skeleton prim that lives within one of the level subtrees,
		// keyed by Skeleton prim path. We need this to be able to translate those Skeleton prims ourselves
		TMap<FString, FTraversalInfo> InfoForSkeletonsInsideLevels;

		// The Skeleton prim path that the resulting skeletal mesh will use for all of its LODs: The one bound
		// by the first (highest detail) level that has any skinned mesh at all. Empty for purely static LODs
		FString SharedSkeletonPath;
	};

	// The joint paths (e.g. "Shoulder/Elbow") of a Skeleton prim, in the order that the joint indices stored
	// on the skinned meshes refer to
	TArray<FName> GetSkeletonJointOrder(const UE::FUsdPrim& SkeletonPrim)
	{
		if (UE::FUsdAttribute JointsAttr = SkeletonPrim.GetAttribute(TEXT("joints")))
		{
			UE::FVtValue Value;
			if (JointsAttr.Get(Value))
			{
				return Value.Get<TArray<FName>>();
			}
		}

		return {};
	}

	// Whether two Skeleton prims describe the exact same joints, in the same order.
	//
	// We can't just compare the FName arrays because FName comparison is case-insensitive, while USD joint
	// paths are tokens and so case-sensitive: The joint mapper USD builds when a skinned mesh declares its
	// own explicit joint order resolves the mesh's joints against the Skeleton's by exact name, and quietly
	// maps every joint it fails to find onto the first one
	bool JointOrdersMatch(const TArray<FName>& LHS, const TArray<FName>& RHS)
	{
		if (LHS.Num() != RHS.Num())
		{
			return false;
		}

		for (int32 JointIndex = 0; JointIndex < LHS.Num(); ++JointIndex)
		{
			if (!LHS[JointIndex].IsEqual(RHS[JointIndex], ENameCase::CaseSensitive))
			{
				return false;
			}
		}

		return true;
	}

	// Recursively collects the UsdSkel information of a single LOD level subtree into OutBoundSkeletonPaths
	// and InOutInfoForSkeletons. Mirrors how UInterchangeUSDTranslator::TranslatePrimSubtree updates the
	// traversal info as it descends, as that's what decides which Skeleton each skinned mesh ends up bound to
	void CollectLevelSkelInfo(
		const UE::FUsdPrim& CurrentPrim,
		const FTraversalInfo& ParentInfo,
		TArray<FString>& OutBoundSkeletonPaths,
		TMap<FString, FTraversalInfo>& InOutInfoForSkeletons
	)
	{
		if (!CurrentPrim)
		{
			return;
		}

		if (CurrentPrim.IsA(TEXT("Skeleton")))
		{
			InOutInfoForSkeletons.Add(CurrentPrim.GetPrimPath().GetString(), ParentInfo);
			return;
		}

		FTraversalInfo Info = ParentInfo;
		Info.UpdateWithCurrentPrim(CurrentPrim);

		// This matches the conditions FGprimSchemaHandler uses to decide that a Mesh prim is skinned
		if (CurrentPrim.IsA(TEXT("Mesh")) && CurrentPrim.HasAPI(TEXT("SkelBindingAPI")) && Info.ClosestParentSkelRootPath
			&& Info.BoundSkeletonPrimPath && !Info.BoundSkeletonPrimPath->IsEmpty())
		{
			OutBoundSkeletonPaths.AddUnique(*Info.BoundSkeletonPrimPath);
		}

		// Gprims are supposed to be leaf prims, and this matches how FGprimSchemaHandler doesn't recurse into
		// them either (their children are things like BlendShapes and GeomSubsets)
		if (CurrentPrim.IsA(TEXT("Gprim")))
		{
			return;
		}

		const bool bTraverseInstanceProxies = true;
		for (const UE::FUsdPrim& ChildPrim : CurrentPrim.GetFilteredChildren(bTraverseInstanceProxies))
		{
			CollectLevelSkelInfo(ChildPrim, Info, OutBoundSkeletonPaths, InOutInfoForSkeletons);
		}
	}

	FLodSubtreeSkelInfo CollectLodSubtreeSkelInfo(const TArray<UE::FUsdPrim>& LevelPrims, const FTraversalInfo& InfoForLevels)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(CollectLodSubtreeSkelInfo)

		FLodSubtreeSkelInfo Result;
		Result.BoundSkeletonPathsPerLevel.SetNum(LevelPrims.Num());

		for (int32 LevelIndex = 0; LevelIndex < LevelPrims.Num(); ++LevelIndex)
		{
			CollectLevelSkelInfo(
				LevelPrims[LevelIndex],
				InfoForLevels,
				Result.BoundSkeletonPathsPerLevel[LevelIndex],
				Result.InfoForSkeletonsInsideLevels
			);

			if (Result.SharedSkeletonPath.IsEmpty() && Result.BoundSkeletonPathsPerLevel[LevelIndex].Num() > 0)
			{
				Result.SharedSkeletonPath = Result.BoundSkeletonPathsPerLevel[LevelIndex][0];
			}
		}

		return Result;
	}

	// Points the skinned mesh nodes translated for a LOD level at a different Skeleton prim.
	//
	// USD is perfectly happy to have each LOD level be its own SkelRoot with its own (usually just duplicated)
	// Skeleton prim, but an USkeletalMesh has a single USkeleton shared by all of its LODs. When that happens
	// we keep the Skeleton bound by the first level and retarget the other levels onto it. Callers must have
	// checked that the joint orders match first, or the joint indices stored on these meshes would end up
	// meaning something else
	void RetargetSkinnedMeshNodesToSkeleton(
		const FHandlerAccumulatedInfo& LevelAccumulatedInfo,
		const FString& TargetSkeletonPath,
		const FTraversalInfo& TargetSkeletonInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		const FString TargetRootBoneUid = MakeRootBoneNodeUid(TargetSkeletonPath);

		for (UInterchangeBaseNode* BaseNode : LevelAccumulatedInfo.PrimAssetNodes)
		{
			UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(BaseNode);
			if (!MeshNode || MeshNode->IsMorphTarget() || !MeshNode->IsSkinned())
			{
				continue;
			}

			FString ExistingSkeletonDependencyUid;
			MeshNode->GetSkeletonDependencyUid(ExistingSkeletonDependencyUid);
			if (ExistingSkeletonDependencyUid == TargetRootBoneUid)
			{
				continue;
			}

			MeshNode->SetSkeletonDependencyUid(TargetRootBoneUid);
			AddSkinnedMeshBindPoseReferences(*UsdContext.GetNodeContainer(), TargetRootBoneUid, MeshNode->GetUniqueID());

			// The skeletal mesh and morph target payloads resolve their skinning query and joint names from
			// the traversal info we cached for the mesh node during translation, so that has to point at the
			// new Skeleton as well
			FWriteScopeLock ScopedInfoWriteLock{UsdContext.NodeUidToCachedTraversalInfoLock};
			if (FTraversalInfo* MeshInfo = UsdContext.NodeUidToCachedTraversalInfo.Find(MeshNode->GetUniqueID()))
			{
				MeshInfo->BoundSkeletonPrimPath = MakeShared<FString>(TargetSkeletonPath);
				MeshInfo->FurthestSkelCache = TargetSkeletonInfo.FurthestSkelCache;
				MeshInfo->FurthestParentSkelRootPath = TargetSkeletonInfo.FurthestParentSkelRootPath;
				MeshInfo->ClosestParentSkelRootPath = TargetSkeletonInfo.ClosestParentSkelRootPath;
			}
		}
	}

	void HandleLodSubtreeSchemaLODs(
		const UE::FUsdPrim& Prim,
		UInterchangeSceneNode* ParentSceneNode,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		if (!ParentSceneNode || !Prim)
		{
			return;
		}

		UInterchangeUSDTranslator* CurrentTranslator = UsdContext.GetTranslator();
		if (!CurrentTranslator)
		{
			return;
		}

		UInterchangeBaseNodeContainer* NodeContainer = UsdContext.GetNodeContainer();
		if (!NodeContainer)
		{
			return;
		}

		UE::FUsdRelationship LevelsRel = Prim.GetRelationship(*UsdToUnreal::ConvertToken(UnrealIdentifiers::UnrealLodSubtreeLevels));
		if (!LevelsRel)
		{
			USD_LOG_USERWARNING(FText::Format(
				LOCTEXT(
					"LodSubtreeMissingRelationship",
					"LOD subtree '{0}' is missing required relationship '{1}'"
				),
				FText::FromString(Prim.GetPrimPath().GetString()),
				FText::FromString(UsdToUnreal::ConvertToken(UnrealIdentifiers::UnrealLodSubtreeLevels))
			));
			return;
		}

		TArray<UE::FSdfPath> Targets;
		if (!LevelsRel.GetTargets(Targets) || Targets.IsEmpty())
		{
			USD_LOG_USERWARNING(FText::Format(
				LOCTEXT("LodSubtreeNoTargets", "LOD subtree '{0}' has no LODs specified by relationship '{1}'"),
				FText::FromString(Prim.GetPrimPath().GetString()),
				FText::FromString(UsdToUnreal::ConvertToken(UnrealIdentifiers::UnrealLodSubtreeLevels))
			));
			return;
		}

		FTraversalInfo InfoCopy = TraversalInfo;
		InfoCopy.ParentNode = ParentSceneNode;

		// Resolve all the level prims before translating any of them: We need to know about the entire set of
		// levels in order to work out which Skeleton prim they should all share, if they're skinned at all
		TArray<UE::FUsdPrim> LevelPrims;
		LevelPrims.Reserve(Targets.Num());
		for (int32 LODIndex = 0; LODIndex < Targets.Num(); LODIndex++)
		{
			const UE::FSdfPath& TargetPath = Targets[LODIndex];

			// We always add an entry, even for the levels we end up ignoring, so that the LOD indices keep
			// matching the order of the relationship targets
			UE::FUsdPrim& LevelPrim = LevelPrims.Emplace_GetRef();

			// Members must be direct children
			if (TargetPath.GetParentPath() != Prim.GetPrimPath())
			{
				USD_LOG_USERWARNING(FText::Format(
					LOCTEXT("LodSubtreeNotDirectChild", "Ignoring LOD '{0}' that is not a direct child of '{1}'"),
					FText::FromString(TargetPath.GetString()),
					FText::FromString(Prim.GetPrimPath().GetString())
				));
				continue;
			}

			FUsdPrim SubtreePrim = Prim.GetStage().GetPrimAtPath(TargetPath);
			if (!SubtreePrim)
			{
				USD_LOG_USERWARNING(FText::Format(
					LOCTEXT("LodSubtreeMissingLod", "Ignoring invalid or missing LOD '{0}' specified by '{1}'"),
					FText::FromString(TargetPath.GetString()),
					FText::FromString(Prim.GetPrimPath().GetString())
				));
				continue;
			}

			LevelPrim = SubtreePrim;
		}

		const FLodSubtreeSkelInfo SkelInfo = CollectLodSubtreeSkelInfo(LevelPrims, InfoCopy);

		// If the Skeleton prim that our levels will share lives within one of the level subtrees, we must
		// translate it here, before we get to the levels themselves.
		//
		// We translate the levels with scene node generation disabled, as we want a single mesh actor
		// instancing the LOD container, and not one actor per level. That would suppress the Skeleton handler
		// entirely though, and the "scene nodes" a Skeleton prim generates are the joints of the reference
		// skeleton: The very things that the skinned meshes point at by UID, and that the LOD container
		// instance is parented to. Without them we'd emit skinned meshes bound to bones that don't exist, and
		// Interchange would just silently drop the entire mesh
		TArray<FName> SharedSkeletonJointOrder;
		if (!SkelInfo.SharedSkeletonPath.IsEmpty())
		{
			UE::FUsdPrim SharedSkeletonPrim = Prim.GetStage().GetPrimAtPath(UE::FSdfPath{*SkelInfo.SharedSkeletonPath});
			SharedSkeletonJointOrder = GetSkeletonJointOrder(SharedSkeletonPrim);

			if (const FTraversalInfo* SkeletonParentInfo = SkelInfo.InfoForSkeletonsInsideLevels.Find(SkelInfo.SharedSkeletonPath))
			{
				const bool bAllowSceneNodeGeneration = true;
				CurrentTranslator->TranslatePrimSubtree(SharedSkeletonPrim, *SkeletonParentInfo, bAllowSceneNodeGeneration);
			}
		}

		TMap<int32, TPair<FUsdPrim, FHandlerAccumulatedInfo>> AccumulatedInfoPerLODIndex;
		AccumulatedInfoPerLODIndex.Reserve(Targets.Num());
		for (int32 LODIndex = 0; LODIndex < LevelPrims.Num(); LODIndex++)
		{
			const FUsdPrim& SubtreePrim = LevelPrims[LODIndex];
			if (!SubtreePrim)
			{
				continue;
			}

			// A level bound to a Skeleton prim other than the shared one needs to be retargeted onto it, since
			// all the LODs of an USkeletalMesh share a single USkeleton. We can only do that when the joint
			// orders match though, as that's what the joint indices stored on the skinned meshes index into
			bool bRetargetToSharedSkeleton = false;
			bool bIncompatibleSkeleton = false;
			for (const FString& LevelSkeletonPath : SkelInfo.BoundSkeletonPathsPerLevel[LODIndex])
			{
				if (LevelSkeletonPath == SkelInfo.SharedSkeletonPath)
				{
					continue;
				}

				UE::FUsdPrim LevelSkeletonPrim = Prim.GetStage().GetPrimAtPath(UE::FSdfPath{*LevelSkeletonPath});
				if (!JointOrdersMatch(GetSkeletonJointOrder(LevelSkeletonPrim), SharedSkeletonJointOrder))
				{
					USD_LOG_USERWARNING(FText::Format(
						LOCTEXT(
							"LodSubtreeIncompatibleSkeleton",
							"Ignoring LOD '{0}' of prim '{1}': Its skinned meshes are bound to Skeleton '{2}', whose joint order differs from that of Skeleton '{3}', used by the previous LODs. All the LODs of a skeletal mesh must share a single skeleton."
						),
						FText::FromString(SubtreePrim.GetPrimPath().GetString()),
						FText::FromString(Prim.GetPrimPath().GetString()),
						FText::FromString(LevelSkeletonPath),
						FText::FromString(SkelInfo.SharedSkeletonPath)
					));

					bIncompatibleSkeleton = true;
					break;
				}

				bRetargetToSharedSkeleton = true;
			}
			if (bIncompatibleSkeleton)
			{
				// Mark the level as handled so that the regular traversal of our children doesn't pick it up
				// later and spawn it into the scene as a separate mesh of its own
				UsdContext.HandledPrimInfo.FindOrAdd(SubtreePrim.GetPrimPath());
				continue;
			}

			FHandlerAccumulatedInfo SubtreeAccumulatedInfo;
			const bool bAllowSceneNodeGeneration = false;
			CurrentTranslator->TranslatePrimSubtree(SubtreePrim, InfoCopy, bAllowSceneNodeGeneration, &SubtreeAccumulatedInfo);

			if (bRetargetToSharedSkeleton)
			{
				// When the shared Skeleton prim is not within any of the levels it is a regular ancestor/sibling
				// prim instead, and the skel cache InfoCopy already carries can resolve it just fine
				const FTraversalInfo* SharedSkeletonInfo = SkelInfo.InfoForSkeletonsInsideLevels.Find(SkelInfo.SharedSkeletonPath);

				RetargetSkinnedMeshNodesToSkeleton(
					SubtreeAccumulatedInfo,
					SkelInfo.SharedSkeletonPath,
					SharedSkeletonInfo ? *SharedSkeletonInfo : InfoCopy,
					UsdContext
				);
			}

			AccumulatedInfoPerLODIndex.Add(LODIndex, TPair<FUsdPrim, FHandlerAccumulatedInfo>(SubtreePrim, SubtreeAccumulatedInfo));
		}

		//Check if at least 1 of the LODIndices contain a mesh.
		bool bParsedLODMeshes = false;
		for (const TPair<int32, TPair<FUsdPrim, FHandlerAccumulatedInfo>>& Entry : AccumulatedInfoPerLODIndex)
		{
			for (UInterchangeBaseNode* BaseNode : Entry.Value.Value.PrimAssetNodes)
			{
				if (UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(BaseNode))
				{
					bParsedLODMeshes = true;
					break;
				}
			}
			if (bParsedLODMeshes)
			{
				break;
			}
		}

		if (bParsedLODMeshes)
		{
			//Also add the LodContainerNode that should be referenced by LODContainerInstanceNode.
			const FString LODContainerUid = UInterchangeMeshLODContainerNode::MakeMeshLODContainerUid(ParentSceneNode->GetUniqueID());
			UInterchangeMeshLODContainerNode* LODContainerNode = GetExistingNode<UInterchangeMeshLODContainerNode>(*NodeContainer, LODContainerUid);
			if (!LODContainerNode)
			{
				LODContainerNode = NewObject<UInterchangeMeshLODContainerNode>(NodeContainer);
				NodeContainer->SetupNode(
					LODContainerNode,
					LODContainerUid,
					ParentSceneNode->GetDisplayLabel(),
					EInterchangeNodeContainerType::TranslatedAsset
				);
			}

			for (const TPair<int32, TPair<FUsdPrim, FHandlerAccumulatedInfo>>& MeshPrimAccumulatedInfoPerLODIndex : AccumulatedInfoPerLODIndex)
			{
				for (UInterchangeBaseNode* BaseNode : MeshPrimAccumulatedInfoPerLODIndex.Value.Value.PrimAssetNodes)
				{
					if (UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(BaseNode); MeshNode && !MeshNode->IsMorphTarget())
					{
						FString OriginalMeshPrimPath = UE::Interchange::USD::GetMeshPrimPath(*MeshNode);

						FTransform MeshTransform = UE::Interchange::USD::GetCombinedTransform(
							MeshPrimAccumulatedInfoPerLODIndex.Value.Key, 
							MeshPrimAccumulatedInfoPerLODIndex.Value.Key.GetStage().GetPrimAtPath(UE::FSdfPath{ *OriginalMeshPrimPath }));

						LODContainerNode->AddMeshForLODIndex(MeshPrimAccumulatedInfoPerLODIndex.Key, MeshNode->GetUniqueID(), MeshTransform);
					}
				}
			}

			const FString LODContainerInstanceUid = ParentSceneNode->GetUniqueID() + LODContainerInstanceSuffix;
			UInterchangeSceneNode* LODContainerInstanceNode = GetExistingNode<UInterchangeSceneNode>(*NodeContainer, LODContainerInstanceUid);
			if (!LODContainerInstanceNode)
			{
				LODContainerInstanceNode = NewObject<UInterchangeSceneNode>(NodeContainer);
				NodeContainer->SetupNode(
					LODContainerInstanceNode,
					LODContainerInstanceUid,
					ParentSceneNode->GetDisplayLabel(),
					EInterchangeNodeContainerType::TranslatedScene,
					ParentSceneNode->GetUniqueID()
				);
			}

			// This node gets an actor of its own, attached to the actor of our prim, and hiding that one doesn't hide it
			SetupSceneNodeVisibilityAndTrack(*LODContainerInstanceNode, TraversalInfo, UsdContext);

			LODContainerNode->SetSkeletonDependencyUidFromContent(NodeContainer);
			//Note: for when the LODContainerNode is skinned, we might want to name it something else (legacy named it after the RootBone)
			SetupMeshNodeAssetInstanceUid(UsdContext, LODContainerInstanceNode, LODContainerNode, TraversalInfo);

			AccumulatedInfo.PrimSceneNodes.Add(LODContainerInstanceNode);
		}
	}

	bool GetPropertyAnimationCurvePayloadData(
		const FString& PayloadKey,
		const UInterchangeUsdContext& UsdContext,
		Interchange::FAnimationPayloadData& OutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GetPropertyAnimationCurvePayloadData)

		FString PrimPath;
		FString UEPropertyNameStr;
		bool bSplit = PayloadKey.Split(TEXT("\\"), &PrimPath, &UEPropertyNameStr, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		if (!bSplit)
		{
			return false;
		}

		UE::FUsdStage UsdStage = UsdContext.GetUsdStage();
		if (!UsdStage)
		{
			return false;
		}

		UE::FUsdPrim Prim = UsdStage.GetPrimAtPath(UE::FSdfPath{*PrimPath});
		FName UEPropertyName = *UEPropertyNameStr;
		if (!Prim || UEPropertyName == NAME_None)
		{
			return false;
		}

		TArray<double> TimeSampleUnion;
		UsdToUnreal::FPropertyTrackReader Reader;

		TArray<UE::FUsdAttribute> Attrs = UsdUtils::GetAttributesForProperty(Prim, UEPropertyName);

		// Visibility is inherited, so ours also changes whenever the animated visibility of an ancestor does. For example, if our
		// parent goes invisible at frame 10 and we only go invisible at frame 15, our track needs a key at frame 10 as well
		if (UEPropertyName == UnrealIdentifiers::HiddenInGamePropertyName)
		{
			for (UE::FUsdPrim Ancestor = Prim.GetParent(); Ancestor && !Ancestor.IsPseudoRoot(); Ancestor = Ancestor.GetParent())
			{
				// Only Imageable prims have visibility: USD ignores a custom "visibility" attribute on any other prim
				if (!Ancestor.IsA(TEXT("Imageable")))
				{
					continue;
				}

				for (const UE::FUsdAttribute& AncestorAttr : UsdUtils::GetAttributesForProperty(Ancestor, UEPropertyName))
				{
					// An invalid attribute makes the union fail
					if (AncestorAttr)
					{
						Attrs.Add(AncestorAttr);
					}
				}
			}
		}

		bool bSuccess = UE::FUsdAttribute::GetUnionedTimeSamples(Attrs, TimeSampleUnion);
		if (!bSuccess)
		{
			return false;
		}

		UsdUtils::DensifyTimeSamplesIfNeeded(Prim, UEPropertyName, TimeSampleUnion);

		const bool bIgnorePrimLocalTransform = false;
		Reader = UsdToUnreal::CreatePropertyTrackReader(Prim, UEPropertyName, bIgnorePrimLocalTransform);

		if (Reader.BoolReader)
		{
			return ReadBools(UsdStage, TimeSampleUnion, Reader.BoolReader, OutPayloadData);
		}
		else if (Reader.ColorReader)
		{
			return ReadColors(UsdStage, TimeSampleUnion, Reader.ColorReader, OutPayloadData);
		}
		else if (Reader.FloatReader)
		{
			return ReadFloats(UsdStage, TimeSampleUnion, Reader.FloatReader, OutPayloadData);
		}
		else if (Reader.TransformReader)
		{
			return ReadTransforms(UsdStage, TimeSampleUnion, Reader.TransformReader, OutPayloadData);
		}

		return false;
	}
}	 // namespace UE::GeomImageableSchemaHandler::Private

namespace UE::Interchange::USD
{
	const FString& FImageableSchemaHandler::GetHandlerName() const
	{
		const static FString HandlerName = TEXT("ImageableHandler");
		return HandlerName;
	}

	const FString& FImageableSchemaHandler::GetTargetSchemaName() const
	{
		const static FString SchemaName = TEXT("Imageable");
		return SchemaName;
	}

	TOptional<bool> FImageableSchemaHandler::CanBeCollapsed(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		// For now let's just block the collapsing of anything we recognize as being a multi-LOD mesh
		if (UsdUtils::DoesPrimContainMeshLODs(Prim))
		{
			return false;
		}
		if (Prim.HasAPI(*UsdToUnreal::ConvertToken(UnrealIdentifiers::LodSubtreeAPI)))
		{
			return false;
		}

		return {};
	}

	TOptional<bool> FImageableSchemaHandler::CollapsesChildren(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		// If we have LOD stuff, let's also prefer to end up as a multi-LOD mesh instead of collapsing our child Mesh prims together
		if (UsdUtils::DoesPrimContainMeshLODs(Prim))
		{
			return false;
		}
		if (Prim.HasAPI(*UsdToUnreal::ConvertToken(UnrealIdentifiers::LodSubtreeAPI)))
		{
			return false;
		}

		// Prevent collapsing of any skinned meshes (our main skel handler is tied to the Skeleton and won't be invoked on the SkelRoot, 
		// so it's good to do this here to try and intercept collapsing all the skinned meshes together)
		if (Prim.IsA(TEXT("SkelRoot")))
		{
			return false;
		}

		return {};
	}

	bool FImageableSchemaHandler::OnTranslate(
		const UE::FUsdPrim& Prim,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FImageableSchemaHandler::OnTranslate)

		using namespace UE::GeomImageableSchemaHandler::Private;

		UInterchangeBaseNode* SceneNodeBase = AccumulatedInfo.GetOrCreateMainSceneNode(Prim, TraversalInfo, UsdContext);

		// Hide our scene node if it is meant to be hidden in USD, and give it a visibility track if its visibility is animated (by our
		// prim or by an ancestor). The payloads of those tracks come from our OnGetAnimationPayloadData
		//
		// We use actor visibility so that it matches how we map visibility timeSamples to actor visibility tracks.
		// We do *that*, because it matches how Interchange always puts transform animations on the actors directly (so
		// "scene component stuff" ends up as actor tracks), and also due to how it behaves better for cameras: Component
		// visibility for camera nodes would hide the camera component itself, which has no effect. Actor visibility for
		// camera actors does hide the entire camera actor however
		if (UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(SceneNodeBase))
		{
			SetupSceneNodeVisibilityAndTrack(*SceneNode, TraversalInfo, UsdContext);
		}
		else if (UInterchangeSceneComponentNode* ComponentNode = Cast<UInterchangeSceneComponentNode>(SceneNodeBase))
		{
			if (!TraversalInfo.bVisible)
			{
				ComponentNode->SetCustomComponentVisibility(TraversalInfo.bVisible);
			}
		}

		// LOD handling
		if (UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(SceneNodeBase))
		{
			// Prefer checking for LodSubtree
			if (Prim.HasAPI(*UsdToUnreal::ConvertToken(UnrealIdentifiers::LodSubtreeAPI)))
			{
				HandleLodSubtreeSchemaLODs(Prim, SceneNode, TraversalInfo, AccumulatedInfo, UsdContext);
			}
			// Variant-style LODs
			else if (TraversalInfo.bIsLODVariantContainer)
			{
				HandleVariantStyleLODs(Prim, SceneNode, TraversalInfo, AccumulatedInfo, UsdContext);
			}
		}

		return true;
	}

	bool FImageableSchemaHandler::OnGetAnimationPayloadData(
		const TArray<UE::Interchange::FAnimationPayloadQuery>& PayloadQueries,
		UInterchangeUsdContext& UsdContext,
		TArray<UE::Interchange::FAnimationPayloadData>& InOutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FImageableSchemaHandler::OnGetAnimationPayloadData)

		using namespace UE::GeomImageableSchemaHandler::Private;

		TArray<int32> CurveQueryIndexes;
		for (int32 PayloadIndex = 0; PayloadIndex < PayloadQueries.Num(); ++PayloadIndex)
		{
			const UE::Interchange::FAnimationPayloadQuery& PayloadQuery = PayloadQueries[PayloadIndex];

			switch (PayloadQuery.PayloadKey.Type)
			{
				case EInterchangeAnimationPayLoadType::CURVE:	 // Intentional fallthrough
				case EInterchangeAnimationPayLoadType::STEPCURVE:
					CurveQueryIndexes.Add(PayloadIndex);
					break;
				default:
					break;
			}
		}

		int32 CurvePayloadCount = CurveQueryIndexes.Num();
		if (CurvePayloadCount == 0)
		{
			return true;
		}

		TArray<TArray<UE::Interchange::FAnimationPayloadData>> CurveAnimationPayloads;
		auto GetAnimPayloadLambda = [this, &PayloadQueries, &CurveAnimationPayloads, &UsdContext](int32 PayloadIndex)
		{
			if (!PayloadQueries.IsValidIndex(PayloadIndex))
			{
				return;
			}

			const UE::Interchange::FAnimationPayloadQuery& PayloadQuery = PayloadQueries[PayloadIndex];

			// We're fine handling these in isolation (currently GetAnimationPayloadData is called with
			// a single query at a time for these): Emit a separate task for each right away
			FAnimationPayloadData AnimationPayLoadData{PayloadQuery.SceneNodeUniqueID, PayloadQuery.PayloadKey};
			if (GetPropertyAnimationCurvePayloadData(PayloadQuery.PayloadKey.UniqueId, UsdContext, AnimationPayLoadData))
			{
				CurveAnimationPayloads[PayloadIndex].Emplace(AnimationPayLoadData);
			}
		};

		CurveAnimationPayloads.AddDefaulted(CurvePayloadCount);
		const int32 BatchSize = 10;
		if (CurvePayloadCount > BatchSize)
		{
			const int32 NumBatches = (CurvePayloadCount / BatchSize) + 1;
			ParallelFor(
				NumBatches,
				[&CurveQueryIndexes, &GetAnimPayloadLambda](int32 BatchIndex)
				{
					int32 PayloadIndexOffset = BatchIndex * BatchSize;
					for (int32 PayloadIndex = PayloadIndexOffset; PayloadIndex < PayloadIndexOffset + BatchSize; ++PayloadIndex)
					{
						// The last batch can be incomplete
						if (!CurveQueryIndexes.IsValidIndex(PayloadIndex))
						{
							break;
						}
						GetAnimPayloadLambda(CurveQueryIndexes[PayloadIndex]);
					}
				},
				EParallelForFlags::BackgroundPriority
			);
		}
		else
		{
			for (int32 PayloadIndex = 0; PayloadIndex < CurvePayloadCount; ++PayloadIndex)
			{
				int32 PayloadQueriesIndex = CurveQueryIndexes[PayloadIndex];
				if (PayloadQueries.IsValidIndex(PayloadQueriesIndex))
				{
					GetAnimPayloadLambda(PayloadQueriesIndex);
				}
			}
		}

		for (TArray<UE::Interchange::FAnimationPayloadData>& AnimationPayload : CurveAnimationPayloads)
		{
			InOutPayloadData.Append(AnimationPayload);
		}

		return true;
	}
}	 // namespace UE::Interchange::USD

#undef LOCTEXT_NAMESPACE

#endif	  // USE_USD_SDK
