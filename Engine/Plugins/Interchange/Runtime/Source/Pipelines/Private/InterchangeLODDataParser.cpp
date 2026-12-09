// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeLODDataParser.h"

#include "Mesh/InterchangeMeshHelper.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeUserDefinedAttribute.h"

#include "InterchangeCommonPipelineDataFactoryNode.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeMeshNode.h"
#include "InterchangeMeshLODContainerNode.h"
#include "InterchangePipelineMeshesUtilities.h"
#include "InterchangeSceneComponentNodes.h"
#include "InterchangeSceneNode.h"
#include "InterchangeSkeletonHelper.h"
#include "InterchangeSkeletalMeshFactoryNode.h"
#include "InterchangeSkeletalMeshLodDataNode.h"
#include "Nodes/InterchangeSourceNode.h"
#include "InterchangeStaticMeshFactoryNode.h"
#include "InterchangeStaticMeshLodDataNode.h"

namespace UE::Interchange
{
	namespace Private
	{
		FString GetNodeName(TObjectPtr<UInterchangePipelineMeshesUtilities> PipelineMeshesUtilities, const UInterchangeBaseNodeContainer& NodeContainer, const FString& NodeUid)
		{
			const UInterchangeBaseNode* BaseNode = NodeContainer.GetNode(NodeUid);
			if (BaseNode)
			{
				FString NodeName = BaseNode->GetDisplayLabel();
				if (BaseNode->IsA<UInterchangeMeshLODContainerNode>() || BaseNode->IsA<UInterchangeMeshNode>())
				{
					if (PipelineMeshesUtilities->IsValidMeshGeometryUid(NodeUid))
					{
						//If this mesh is reference by only one scene node that do not have any children, use the scene node display label
						const FInterchangeMeshGeometry& MeshGeometry = PipelineMeshesUtilities->GetMeshGeometryByUid(NodeUid);
						if (MeshGeometry.UidsOfInstancingNodes.Num() == 1
							&& NodeContainer.GetNodeChildrenCount(MeshGeometry.UidsOfInstancingNodes[0]) == 0)
						{
							if (const UInterchangeBaseNode* InstanceMeshNode = NodeContainer.GetNode(MeshGeometry.UidsOfInstancingNodes[0]))
							{
								return InstanceMeshNode->GetDisplayLabel();
							}
						}
						if (MeshGeometry.UidsOfConsumingAssetNodes.Num() == 1)
						{
							if (const UInterchangeBaseNode* InstanceMeshNode = NodeContainer.GetNode(MeshGeometry.UidsOfConsumingAssetNodes[0]))
							{
								return InstanceMeshNode->GetDisplayLabel();
							}
						}
					}
				}

				return NodeName;
			}
			else
			{
				return FString();
			}
		}
	};

	namespace CollisionHelper
	{
		TTuple<EInterchangeMeshCollision, FString> GetCollisionMeshType(
			TObjectPtr<UInterchangePipelineMeshesUtilities> PipelineMeshesUtilities,
			const UInterchangeBaseNodeContainer& NodeContainer,
			const FString& NodeUid,
			const TArray<FString>& AllNodeUids,
			bool bImportCollisionAccordingToMeshName
		)
		{
			EInterchangeMeshCollision CollisionType = EInterchangeMeshCollision::None;

			// Try to find the mesh node we're actually talking about
			const UInterchangeBaseNode* BaseNode = NodeContainer.GetNode(NodeUid);
			const UInterchangeMeshNode* MeshNode = Cast<const UInterchangeMeshNode>(BaseNode);
			if (!MeshNode)
			{
				if (const UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(BaseNode))
				{
					FString MeshDependency;
					if (SceneNode->GetCustomAssetInstanceUid(MeshDependency))
					{
						MeshNode = Cast<const UInterchangeMeshNode>(NodeContainer.GetNode(MeshDependency));
					}
				}
			}

			// If we have an explicit collision type on the mesh, we know the mesh node is a collision mesh itself
			if (MeshNode)
			{
				if (MeshNode->GetCustomCollisionType(CollisionType) && CollisionType != EInterchangeMeshCollision::None)
				{
					return { CollisionType, NodeUid };
				}
			}

			if (bImportCollisionAccordingToMeshName)
			{
				FString MeshName = UE::Interchange::Private::GetNodeName(PipelineMeshesUtilities, NodeContainer, NodeUid);

				// Determine if the mesh name is a potential collision mesh
				CollisionType = UE::Interchange::Private::MeshHelper::GetMeshCollisionFromName(MeshName);

				if (CollisionType == EInterchangeMeshCollision::None)
				{
					return { EInterchangeMeshCollision::None, FString() };
				}

				// We have a mesh name with a collision type suffix.
				// However it should only be treated as a collision mesh if its body name corresponds to one of the other meshes.
				// If we get here, we know there is at least one underscore, so we never expect either of these character searches to fail.

				int32 FirstUnderscore = INDEX_NONE;
				verify(MeshName.FindChar(TEXT('_'), FirstUnderscore));

				int32 LastUnderscore = INDEX_NONE;
				verify(MeshName.FindLastChar(TEXT('_'), LastUnderscore));

				auto MatchPredicate = [&PipelineMeshesUtilities, &NodeContainer](FString Body)
					{
						// Generate a predicate to be used by the below Finds.
						return [Body, &PipelineMeshesUtilities, &NodeContainer](const FString& ToCompare) { return Body == UE::Interchange::Private::GetNodeName(PipelineMeshesUtilities, NodeContainer, ToCompare); };
					};

				auto FindPyPredicate = [&AllNodeUids, &MatchPredicate](const FString& RenderMeshName) -> const FString*
					{
						return AllNodeUids.FindByPredicate(MatchPredicate(RenderMeshName));
					};

				// If we find a mesh named the same as the collision mesh (following the collision prefix), we have a match
				// e.g. this will match 'UBX_House' with a mesh called 'House'
				{
					const FString RenderMeshName = MeshName.RightChop(FirstUnderscore + 1);
					const FString* CorrespondingMeshUid = FindPyPredicate(RenderMeshName);
					if (CorrespondingMeshUid)
					{
						return { CollisionType, *CorrespondingMeshUid };
					}
				}

				// Otherwise strip the final underscore suffix from the collision mesh name and look again
				// e.g. this will match 'UBX_House_01' with a mesh called 'House'
				if (FirstUnderscore != LastUnderscore)
				{
					const FString RenderMeshName = MeshName.Mid(FirstUnderscore + 1, LastUnderscore - FirstUnderscore - 1);
					const FString* CorrespondingMeshUid = FindPyPredicate(RenderMeshName);
					if (CorrespondingMeshUid)
					{
						return { CollisionType, *CorrespondingMeshUid };
					}
				}

				// It is possible our target mesh has been renamed away by a name sanitizing process (see UE-248981 and
				// FFbxParser::EnsureNodeNameAreValid). Since it is unusual to have a prefixed collision mesh and no target, let's 
				// assume we actually have a render mesh somewhere and try stripping any nameclash-looking suffixes from mesh names 
				// to see if we have a match
				{
					// Like above start by just stripping the prefix (e.g. 'UBX_House_01' --> 'House_01')
					FString RenderMeshName = MeshName.RightChop(FirstUnderscore + 1);

					auto NameCollisionSearchPredicate = [&RenderMeshName, &PipelineMeshesUtilities, &NodeContainer](const FString& Other)
						{
							FString NodeUid = Other;
							FString MeshName = UE::Interchange::Private::GetNodeName(PipelineMeshesUtilities, NodeContainer, NodeUid);
							if (!MeshName.StartsWith(RenderMeshName))
							{
								return false;
							}

							FString MeshNameSuffix = MeshName.RightChop(RenderMeshName.Len());

							// Check if everything after the render mesh name is just some combination of "ncl" (nameclash), numbers and/or underscores
							MeshNameSuffix = MeshNameSuffix.Replace(TEXT("ncl"), TEXT(""));

							FString LastChar = MeshNameSuffix.Right(1);
							while ((LastChar.IsNumeric() || LastChar == TEXT("_")) && MeshNameSuffix.Len() > 0)
							{
								MeshNameSuffix.LeftChopInline(1, EAllowShrinking::No);
								LastChar = MeshNameSuffix.Right(1);
							}

							// If there's nothing left, everything after the RenderMeshName was nameclash stuff, so this is likely our mesh
							return MeshNameSuffix.Len() == 0;
						};

					const FString* CorrespondingMeshUid = AllNodeUids.FindByPredicate(NameCollisionSearchPredicate);
					if (CorrespondingMeshUid)
					{
						return { CollisionType, *CorrespondingMeshUid };
					}

					// If we still have nothing, try also stripping numbered suffixes from the render mesh name and repeating the search
					// (e.g. 'UBX_House_01' --> 'House')
					RenderMeshName = MeshName.Mid(FirstUnderscore + 1, LastUnderscore - FirstUnderscore - 1);
					CorrespondingMeshUid = AllNodeUids.FindByPredicate(NameCollisionSearchPredicate);
					if (CorrespondingMeshUid)
					{
						return { CollisionType, *CorrespondingMeshUid };
					}
				}
			}

			return { EInterchangeMeshCollision::None, FString() };
		}
	}
}

template <class TMeshFactoryType>
FInterchangeMeshLODDataParser<TMeshFactoryType>::FInterchangeMeshLODDataParser(UInterchangeBaseNodeContainer& InBaseNodeContainer,
	TMeshFactoryType* InMeshFactoryNode,
	TObjectPtr<UInterchangePipelineMeshesUtilities> InPipelineMeshesUtilities,
	UInterchangeGenericMeshPipeline* InGenericMeshPipeline,
	const FString& InSourceAssetFileName,
	const FString& InSkeletonFactoryNodeUid)
	: MeshFactoryNode(InMeshFactoryNode)
	, MeshFactoryNodeUid(InMeshFactoryNode->GetUniqueID())
	, BaseNodeContainer(InBaseNodeContainer)
	, bBakeMeshes(InGenericMeshPipeline->CommonMeshesProperties->bBakeMeshes)
	, bBakePivotMeshes(InGenericMeshPipeline->CommonMeshesProperties->bBakePivotMeshes)
	, PipelineMeshesUtilities(InPipelineMeshesUtilities)
	, GenericMeshPipeline(InGenericMeshPipeline)
	, SourceAssetFileName(InSourceAssetFileName)
	, SkeletonFactoryNodeUid(InSkeletonFactoryNodeUid)
	, bConvertStaticsInBoneHierarchyToSkeletals(InGenericMeshPipeline->CommonMeshesProperties->bConvertStaticsInBoneHierarchyToSkeletals)
	, ForceMeshType(InGenericMeshPipeline->CommonMeshesProperties->ForceAllMeshAsType)
{

	GlobalOffsetTransform = FTransform::Identity;
	if (UInterchangeCommonPipelineDataFactoryNode* CommonPipelineDataFactoryNode = UInterchangeCommonPipelineDataFactoryNode::GetUniqueInstance(&BaseNodeContainer))
	{
		CommonPipelineDataFactoryNode->GetCustomGlobalOffsetTransform(GlobalOffsetTransform);
	}
}

template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::CreateMeshLodDataNode(const int32 LODIndex)
{
	const FString LODDataPrefix = TEXT("\\LodData") + (LODIndex > 0 ? FString::FromInt(LODIndex) : TEXT(""));
	const FString MeshLODDataUniqueID = LODDataPrefix + MeshFactoryNodeUid;

	if (UInterchangeFactoryBaseNode* FactoryBaseNode = BaseNodeContainer.GetFactoryNode(MeshLODDataUniqueID))
	{
		return;
	}

	TLODDataNodeType* MeshLODDataNode = NewObject<TLODDataNodeType>(&BaseNodeContainer, NAME_None);
	if (!ensure(MeshLODDataNode))
	{
		return;
	}

	const FString MeshLODDataName = TEXT("LodData") + FString::FromInt(LODIndex);
	BaseNodeContainer.SetupNode(MeshLODDataNode, MeshLODDataUniqueID, MeshLODDataName, EInterchangeNodeContainerType::FactoryData, MeshFactoryNode->GetUniqueID());

	if constexpr (std::is_same_v<TMeshFactoryType, UInterchangeStaticMeshFactoryNode>)
	{
		MeshLODDataNode->SetOneConvexHullPerUCX(GenericMeshPipeline->bOneConvexHullPerUCX);
		MeshLODDataNode->SetImportCollision(GenericMeshPipeline->bCollision);
		MeshLODDataNode->SetImportCollisionType(GenericMeshPipeline->Collision);
		MeshLODDataNode->SetForceCollisionPrimitiveGeneration(GenericMeshPipeline->bForceCollisionPrimitiveGeneration);
	}
	else if constexpr (std::is_same_v<TMeshFactoryType, UInterchangeSkeletalMeshFactoryNode>)
	{
		MeshLODDataNode->SetCustomSkeletonUid(SkeletonFactoryNodeUid);
	}
	else
	{
		ensure(false);
	}

	MeshFactoryNode->AddLodDataUniqueId(MeshLODDataUniqueID);

	LODIndexToLodDataNodeMap.Add(LODIndex, MeshLODDataNode);
}

/*
* We query by the MappedLODIndex, not by the original LODIndex.
*/
template <class TMeshFactoryType>
FInterchangeMeshLODDataParser<TMeshFactoryType>::TLODDataNodeType* FInterchangeMeshLODDataParser<TMeshFactoryType>::GetMeshLodDataNode(const int32 MappedLODIndex)
{
	//All required MeshLODDataNodes should have been created in the PreProcess stage, and a mapped index with
	//no node behind it is as much a failure as a missing one.
	TLODDataNodeType* LodDataNode = LODIndexToLodDataNodeMap.FindRef(MappedLODIndex);
	ensure(LodDataNode);

	return LodDataNode;
}

template <class TMeshFactoryType>
TArray<int32> FInterchangeMeshLODDataParser<TMeshFactoryType>::GetDestinationLODIndices(const int32 LODIndex) const
{
	//The one place this is decided. Both the geometry and any slot name rename recorded for it go to exactly these
	//LODs, so the factory looks a rename up under the same index it appends the geometry under.
	TArray<int32> DestinationLODIndices;

	if (LODIndex == INDEX_NONE)
	{
		//Nothing placed it at a LOD index, so it goes to every LOD.
		LODIndexToLodDataNodeMap.GetKeys(DestinationLODIndices);
	}
	else if (const int32* MappedLODIndex = OriginalToCompactLODIndexMap.Find(LODIndex))
	{
		DestinationLODIndices.Add(*MappedLODIndex);
	}
	//Left empty when the LOD index is unmapped: bImportLods==false discards the mesh rather than landing it anywhere.

	return DestinationLODIndices;
}

template <class TMeshFactoryType>
TMap<FString, FString> FInterchangeMeshLODDataParser<TMeshFactoryType>::ResolveSlotMaterialDependencies(const UInterchangeMeshNode& MeshNode, const UInterchangeSceneNode* CurrentSceneNode, const FMeshTransformTracker& MeshTransformTracker) const
{
	TMap<FString, FString> SlotMaterialDependencies;
	MeshNode.GetSlotMaterialDependencies(SlotMaterialDependencies);

	if (!bBakeMeshes)
	{
		return SlotMaterialDependencies;
	}

	auto ApplySceneNodeOverrides = [&SlotMaterialDependencies](const UInterchangeSceneNode* SceneNodeWithOverrides)
		{
			if (!SceneNodeWithOverrides)
			{
				return;
			}
			TMap<FString, FString> InstanceSlotMaterialDependencies;
			SceneNodeWithOverrides->GetSlotMaterialDependencies(InstanceSlotMaterialDependencies);

			for (const TPair<FString, FString>& Override : InstanceSlotMaterialDependencies)
			{
				if (FString* MeshSlotDependency = SlotMaterialDependencies.Find(Override.Key))
				{
					*MeshSlotDependency = Override.Value;
				}
			}
		};

	ApplySceneNodeOverrides(CurrentSceneNode);

	//Only the entry the tracker came from has a LOD scene node of its own to override with; the placing node is not it.
	if (MeshTransformTracker.bAdditionalDataSet)
	{
		ApplySceneNodeOverrides(Cast<UInterchangeSceneNode>(BaseNodeContainer.GetNode(MeshTransformTracker.SceneNodeUid)));
	}

	return SlotMaterialDependencies;
}

template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::LogWarning(const FText& Text)
{
	UInterchangeResultWarning_Generic* Message = GenericMeshPipeline->AddMessage<UInterchangeResultWarning_Generic>();
	Message->SourceAssetName = SourceAssetFileName;
	Message->AssetFriendlyName = MeshFactoryNode->GetAssetName();
	Message->AssetType = MeshFactoryNode->GetObjectClass();
	Message->Text = Text;
}

//we might have to call ProcessCollision on every single node of the ProcessNode
//with the logic being:
//additional input argument: bProcessAsCollision
//bCurrentProcessAsCollision = bProcessAsCollision || ProcessColission(...)
//pass onward the bCurrentProcessAsCollision
//if bCurrentProcessAsCollision is true then do not add as a Mesh..
template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::ProcessCollision(const FString& NodeUid, UInterchangeStaticMeshLodDataNode* LodDataNode, const FTransform& CompleteTransform)
{
	//#interchange_CollisionRefactor_TODO: Validate the need for the special use case for mesh name generation: if there is only 1 SceneNode instantiating the mesh, it should be named after/by the Instantiating node.
	const FString MeshName = UE::Interchange::Private::GetNodeName(PipelineMeshesUtilities, BaseNodeContainer, NodeUid);
	const bool HasPotentialMeshCollisionPrefix = UE::Interchange::Private::MeshHelper::HasPotentialMeshCollisionPrefix(MeshName);

    //#interchange_LODRefactor_Note: using NodeUidTransformsPair (previously NodeUids) is LOD Index based, we are not actually checking against all NodeUids for the CollisionMeshType.
    TTuple<EInterchangeMeshCollision, FString> MeshType = UE::Interchange::CollisionHelper::GetCollisionMeshType(PipelineMeshesUtilities, BaseNodeContainer, NodeUid, AllNodeUids, GenericMeshPipeline->bImportCollisionAccordingToMeshName);
    EInterchangeMeshCollision CollisionType = MeshType.Key;
    const FString& RenderMeshUid = MeshType.Value;
    const FString& ColliderMeshUid = NodeUid;

    FTransform TransformToBake = CompleteTransform;

    if (!bBakeMeshes && 
        RenderMeshUid != ColliderMeshUid && 
        CollisionType != EInterchangeMeshCollision::None)
    {
        // Make the bake transform relative to the render mesh if we're a collider mesh and we're not baking the entire scene together
        // This so that if our collider mesh has any transform with respect to the render mesh, we'll bake it in, and display the
        // collider correctly on the component

        const UInterchangeBaseNode* RenderMeshNode = BaseNodeContainer.GetNode(*RenderMeshUid);
        if (const UInterchangeSceneNode* RenderSceneNode = Cast<const UInterchangeSceneNode>(RenderMeshNode))
        {
			FTransform RenderLocalToGlobal = UE::Interchange::Private::MeshHelper::GetCompleteSceneNodeTransform(&BaseNodeContainer, RenderSceneNode,
				true, true, //Collisions are always baking global transforms
				GlobalOffsetTransform);

            // We want to ultimately produce "TransformToBake = CompleteTransform * RenderLocalToGlobal.Inverse();"
            TransformToBake = CompleteTransform * RenderLocalToGlobal.Inverse();
        }
    }

    switch (CollisionType)
    {
        case EInterchangeMeshCollision::None:
            // If the user is attempting to import a collision mesh using a naming convention but the mesh doesn't match, warn them that it won't be imported as collision.
            if (HasPotentialMeshCollisionPrefix)
            {
                LogWarning(FText::Format(NSLOCTEXT("FInterchangeMeshLODDataParser", "NoMatchingRenderMeshForCustomCollision",
                    "No render mesh found for custom collision '{0}'. The name must follow the pattern 'UCX_[ExactRenderMeshName]', and a matching render mesh with that name must exist in the source file."),
                    FText::FromString(MeshName)));
            }

            break;

        case EInterchangeMeshCollision::Box:
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
            LodDataNode->AddBoxCollisionMeshUids(ColliderMeshUid, RenderMeshUid);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
            LodDataNode->AddBoxCollisionMeshData(FInterchangeLODMeshData(ColliderMeshUid, TransformToBake));
            break;

        case EInterchangeMeshCollision::Sphere:
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
            LodDataNode->AddSphereCollisionMeshUids(ColliderMeshUid, RenderMeshUid);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
            LodDataNode->AddSphereCollisionMeshData(FInterchangeLODMeshData(ColliderMeshUid, TransformToBake));
            break;

        case EInterchangeMeshCollision::Capsule:
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
            LodDataNode->AddCapsuleCollisionMeshUids(ColliderMeshUid, RenderMeshUid);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
            LodDataNode->AddCapsuleCollisionMeshData(FInterchangeLODMeshData(ColliderMeshUid, TransformToBake));
            break;

        case EInterchangeMeshCollision::Convex10DOP_X:
        case EInterchangeMeshCollision::Convex10DOP_Y:
        case EInterchangeMeshCollision::Convex10DOP_Z:
        case EInterchangeMeshCollision::Convex18DOP:
        case EInterchangeMeshCollision::Convex26DOP:
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
            LodDataNode->AddConvexCollisionMeshUids(ColliderMeshUid, RenderMeshUid);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
            LodDataNode->AddConvexCollisionMeshData(FInterchangeLODMeshData(ColliderMeshUid, TransformToBake));
            break;
    }

    
}

//Input argument possibilities for ProcessNode:
//	- InterchangeSceneNode: using AssetInstanceUid, which can be UInterchangeMeshLODContainerNode, UInterchangeMeshNode, UInterchangeGeometryCacheNode(which inherits from UInterchangeMeshNode)
//	- UInterchangeMeshLODContainerNode
//	- UInterchangeMeshNode
//	- UInterchangeGeometryCacheNode(which inherits from UInterchangeMeshNode, so can be handled in the same branch as UInterchangeMeshNode)
//	- UInterchangeInstancedStaticMeshComponentNode
template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::ProcessNode(const UInterchangeBaseNode* BaseNode, FMeshTransformTracker MeshTransformTracker, const UInterchangeSceneNode* CurrentSceneNode, const int32 LODIndex, const bool bProcessAsSubMesh, const bool bProcessAsCollision)
{
	if (!BaseNode)
	{
		return;
	}

	constexpr bool bAddSourceNodeName = true;
	UInterchangeUserDefinedAttributesAPI::DuplicateAllUserDefinedAttribute(BaseNode, MeshFactoryNode, bAddSourceNodeName);

	if (const UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(BaseNode))
	{
		//This has no further recursion, this is where we fill the actual LODDataNode.
		//All iteration and recursion of ProcessNode should end up in here eventually.

		const FString MeshNodeUid = MeshNode->GetUniqueID();

		// The same mesh can be processed many times (e.g. once per instance of an ISM component when baking meshes)
		if (!UniqueMeshUids.Contains(MeshNodeUid))
		{
			MeshFactoryNode->AddTargetNodeUid(MeshNodeUid);
		}

		FTransform CompleteTransform;
		if (MeshTransformTracker.bAdditionalDataSet)
		{
			// LODContainer path: Geo and Pivot are stored per-entry in the tracker; don't include them from CurrentSceneNode.
			// Use GetCustomGlobalTransform to get the hierarchy transform without any SceneNode Geo/Pivot.
			FTransform GlobalTransform;
			if ((bBakeMeshes || bProcessAsCollision) && CurrentSceneNode)
			{
				CurrentSceneNode->GetCustomGlobalTransform(&BaseNodeContainer, GlobalOffsetTransform, GlobalTransform);
			}
			else
			{
				GlobalTransform = GlobalOffsetTransform;
			}

			FTransform EffectivePivot = (bBakePivotMeshes || bProcessAsCollision)
				? MeshTransformTracker.PivotTransform
				: FTransform::Identity;

			CompleteTransform = EffectivePivot * MeshTransformTracker.GeometricTransform * MeshTransformTracker.MeshTransform * GlobalTransform;
		}
		else
		{
			// SceneNode path: unchanged — Geo and Pivot come from CurrentSceneNode via GetCompleteSceneNodeTransform.
			FTransform CompleteTransformOfCurrentTransformNode = UE::Interchange::Private::MeshHelper::GetCompleteSceneNodeTransform(&BaseNodeContainer, CurrentSceneNode,
				bBakeMeshes || bProcessAsCollision, bBakePivotMeshes || bProcessAsCollision, //Collisions are always baking global transforms
				GlobalOffsetTransform);
			CompleteTransform = MeshTransformTracker.MeshTransform * CompleteTransformOfCurrentTransformNode;
		}

		FString SceneNodeName = TEXT("");
		FTransform GeometricTransform = FTransform::Identity;
		if (MeshTransformTracker.bAdditionalDataSet)
		{
			SceneNodeName = MeshTransformTracker.SceneNodeName;
			GeometricTransform = MeshTransformTracker.GeometricTransform;
		}
		else if (CurrentSceneNode)
		{
			CurrentSceneNode->GetCustomGeometricTransform(GeometricTransform);
			SceneNodeName = CurrentSceneNode->GetDisplayLabel();
		}

		//Identifies this contribution among everything reaching the same LOD of the factory node. A container entry
		//answers for itself, the placing node for a mesh it instances directly; the mesh is the last resort, the
		//placing node being no help where it is common to every entry of one container. The discriminator carries
		//whatever the node still cannot separate, which is the baked instances of one ISM component.
		const FString ContributingNodeUid = (MeshTransformTracker.bAdditionalDataSet
			? (MeshTransformTracker.SceneNodeUid.IsEmpty() ? MeshNodeUid : MeshTransformTracker.SceneNodeUid)
			: (CurrentSceneNode ? CurrentSceneNode->GetUniqueID() : MeshNodeUid))
			+ MeshTransformTracker.ContributionDiscriminator;

		//The LODs this contribution lands in. Shared with the slot rename recorded further down, so the two cannot
		//disagree about where it went: a rename keyed on a LOD the geometry never reached is one the factory cannot find.
		const TArray<int32> DestinationLODIndices = GetDestinationLODIndices(LODIndex);

		auto AddLODMeshData = [this, &CompleteTransform, &GeometricTransform, &DestinationLODIndices, &SceneNodeName, &ContributingNodeUid, &MeshNodeUid]()
			{
				const FInterchangeLODMeshData LODMeshData(MeshNodeUid, SceneNodeName, CompleteTransform, GeometricTransform, FTransform::Identity, ContributingNodeUid);

				for (const int32 DestinationLODIndex : DestinationLODIndices)
				{
					if (TLODDataNodeType* LodDataNode = GetMeshLodDataNode(DestinationLODIndex))
					{
						LodDataNode->AddLODMeshData(LODMeshData);
					}
				}
			};

		//For StaticMeshes we handle sockets and collisions:
		if constexpr (std::is_same_v<TMeshFactoryType, UInterchangeStaticMeshFactoryNode>)
		{
			if (PipelineMeshesUtilities->IsValidMeshGeometryUid(MeshNodeUid))
			{
				MeshFactoryNode->AddSocketUids(PipelineMeshesUtilities->GetMeshGeometryByUid(MeshNodeUid).AttachedSocketUids);
			}

            if (bProcessAsCollision)
            {
                const int32 LODIndexZero = 0;
                ProcessCollision(MeshNodeUid, GetMeshLodDataNode(LODIndexZero), CompleteTransform);
            }
            else
			{
                //if it is not a Collision, it should be added as a MeshUid.
                AddLODMeshData();
                UniqueMeshUids.Add(MeshNodeUid);
			}
		}
		else
		{
			AddLODMeshData();
			UniqueMeshUids.Add(MeshNodeUid);
		}

		const TMap<FString, FString> SlotMaterialDependencies = ResolveSlotMaterialDependencies(*MeshNode, CurrentSceneNode, MeshTransformTracker);

		UE::Interchange::MeshesUtilities::ApplySlotMaterialDependencies(*MeshFactoryNode, SlotMaterialDependencies, BaseNodeContainer, &ExistingSlotMaterialDependencies, ContributingNodeUid, &DestinationLODIndices, &ClaimedSlotNamesPerDestinationLOD);

		//update assembly:
		if (!bProcessAsSubMesh)
		{
			GenericMeshPipeline->AddToAssemblyPartMeshUidToFactoryNodeTable(MeshNodeUid, MeshFactoryNode);

			bool bAlreadyTargetsFactoryNode = false;
			NodeUidsTargetingFactoryNode.Add(MeshNodeUid, &bAlreadyTargetsFactoryNode);
			if (!bAlreadyTargetsFactoryNode)
			{
				MeshNode->AddTargetNodeUid(MeshFactoryNodeUid);
			}
		}
	}
	else if (const UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(BaseNode))
	{
		FString AssetInstanceUid;
		if (SceneNode->GetCustomAssetInstanceUid(AssetInstanceUid))
		{
			ProcessNode(BaseNodeContainer.GetNode(AssetInstanceUid), FMeshTransformTracker(), SceneNode, LODIndex, bProcessAsSubMesh, bProcessAsCollision);
		}

		//#interchange_LODRefactor_Note: Technically based on old implementation we should be calling GetSlotMaterialDependencies on the SceneNode if the AssetInstanceUid does not pan out.
	}
	else if (const UInterchangeMeshLODContainerNode* MeshLODContainerNode = Cast<UInterchangeMeshLODContainerNode>(BaseNode))
	{
		TMap<int32, TArray<FInterchangeLODMeshData>> LODMeshesPerLODIndices;
		MeshLODContainerNode->GetLODMeshDataPerLODIndices(LODMeshesPerLODIndices);
		MeshLODContainerNode->ValidateMorphTargets(&BaseNodeContainer, LODMeshesPerLODIndices);

		if constexpr (std::is_same_v<TMeshFactoryType, UInterchangeStaticMeshFactoryNode>)
		{
			if (PipelineMeshesUtilities->IsValidMeshGeometryUid(MeshLODContainerNode->GetUniqueID()))
			{
				MeshFactoryNode->AddSocketUids(PipelineMeshesUtilities->GetMeshGeometryByUid(MeshLODContainerNode->GetUniqueID()).AttachedSocketUids);
			}
		}

		//Process sub LODs:
		ForEachContainerEntry(*MeshLODContainerNode, LODIndex, [&](const FInterchangeLODMeshData& NodeUidTransformsPair, const int32 EntryLODIndex)
			{
				FMeshTransformTracker CurrentMeshTransformTracker(NodeUidTransformsPair.Transform, NodeUidTransformsPair.SceneNodeName, NodeUidTransformsPair.GeometricTransform, NodeUidTransformsPair.PivotTransform, NodeUidTransformsPair.ContributingNodeUid);

				//The entry names a scene node of its own, which identifies this contribution on its own: a container
				//is reached through the single node its uid was derived from, so no two placements of one container
				//exist to be told apart. What does have to come down is the caller's discriminator, which is the only
				//thing separating the baked instances of an ISM component whose asset is this container.
				CurrentMeshTransformTracker.ContributionDiscriminator = MeshTransformTracker.ContributionDiscriminator;

				//To support nested LODContainers with non identity Mesh Transforms:
				if (MeshTransformTracker.bAdditionalDataSet)
				{
					CurrentMeshTransformTracker.MeshTransform = NodeUidTransformsPair.Transform * MeshTransformTracker.MeshTransform;
				}
				
				ProcessNode(BaseNodeContainer.GetNode(NodeUidTransformsPair.MeshUid),
					CurrentMeshTransformTracker,
					CurrentSceneNode, EntryLODIndex, true, bProcessAsCollision);
			});

		GenericMeshPipeline->AddToAssemblyPartMeshUidToFactoryNodeTable(MeshLODContainerNode->GetUniqueID(), MeshFactoryNode);

		bool bAlreadyTargetsFactoryNode = false;
		NodeUidsTargetingFactoryNode.Add(MeshLODContainerNode->GetUniqueID(), &bAlreadyTargetsFactoryNode);
		if (!bAlreadyTargetsFactoryNode)
		{
			MeshLODContainerNode->AddTargetNodeUid(MeshFactoryNodeUid);
		}
	}
	else if (const UInterchangeInstancedStaticMeshComponentNode* ISMComponentNode = Cast<UInterchangeInstancedStaticMeshComponentNode>(BaseNode))
	{
		//We query the parent of ISMComponentNode, because the Interchange ComponentNode system is not part of the UInterchangeSceneNode system, especially for the GlobalTransform calculations.
		//For that reason we grab the ISMComponetNode's parent which is a UInterchangeSceneNode, acquire necessary transforms and then apply the ISComponentNode's relevant transforms.
		if (const UInterchangeSceneNode* ISMSceneNode = Cast<UInterchangeSceneNode>(BaseNodeContainer.GetNode(ISMComponentNode->GetParentUid())))
		{
			FString AssetInstanceUid;
			if (ISMComponentNode->GetCustomInstancedAssetUid(AssetInstanceUid))
			{
				if (const UInterchangeBaseNode* AssetBaseNode = BaseNodeContainer.GetNode(AssetInstanceUid))
				{
					//What a contribution through this component has to be told apart by. The scene node it is processed
					//against is the component's parent, which answers for neither which of that parent's components
					//this is nor which of its instances - two components reaching one factory node, as any two do
					//under Combine, would otherwise record their renames over each other. The component itself cannot
					//be the node it is processed against, the Interchange component nodes being outside the
					//UInterchangeSceneNode system the transforms are computed through.
					const FString ComponentContribution = ISMComponentNode->GetUniqueID();

					if (bBakeMeshes)
					{
						//In this case we want to add all instances to the LODDataNode
						TArray<FTransform> InstanceTransforms;
						ISMComponentNode->GetInstanceTransforms(InstanceTransforms);

						for (int32 InstanceIndex = 0; InstanceIndex < InstanceTransforms.Num(); InstanceIndex++)
						{
							ProcessNode(AssetBaseNode, FMeshTransformTracker(InstanceTransforms[InstanceIndex], ComponentContribution + TEXT("_Instance") + FString::FromInt(InstanceIndex)), ISMSceneNode, LODIndex, bProcessAsSubMesh, bProcessAsCollision);
						}
					}
					else
					{
						//bBakeMeshes := false, we don't bake the instances, we only use the single occurance
						// => Primary use case is Level import, in which case the instances will be appled to the Instanced Static Mesh Component.
						ProcessNode(AssetBaseNode, FMeshTransformTracker(FTransform::Identity, ComponentContribution), ISMSceneNode, LODIndex, bProcessAsSubMesh, bProcessAsCollision);
					}

					BaseNodeContainer.SetAssociatedFactoryNodeUid(ISMComponentNode->GetUniqueID(), MeshFactoryNodeUid);
				}
			}
		}
		else
		{
			//Unexpected, ISMComponentNode should always have a SceneNode parent.
			ensure(false);
		}
	}
	else
	{
		ensure(false);
	}
}

template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::PreProcess(const TArray<FString>& NodeUids)
{
	TSet<int32> AvailableLODIndices;
	for (const FString& NodeUid : NodeUids)
	{
		FindAllAvailableLODIndices(BaseNodeContainer.GetNode(NodeUid), INDEX_NONE, AvailableLODIndices);
	}

	TArray<int32> AvailableLODIndicesArray = AvailableLODIndices.Array();
	AvailableLODIndicesArray.Sort();

	//If we are *not* importing in LODs, then we only use 1 LOD and LOD Index.
	//	In case the LOD Container uses LODIndex > 0, then we use the smallest original LOD Index as LOD 0.
	//	This also inherently means that whenever we end up on a use case where later on a LOD Index is not part of OriginalToCompactLODIndexMap,
	//		that mesh shall be discarded. (see AddLODMeshData in ProcessNode)
	int32 LODLimit = GenericMeshPipeline->CommonMeshesProperties->bImportLods ? AvailableLODIndicesArray.Num() : FMath::Min(AvailableLODIndicesArray.Num(), 1);
	for (int32 CompactLODIndex = 0; CompactLODIndex < LODLimit; CompactLODIndex++)
	{
		OriginalToCompactLODIndexMap.Add(AvailableLODIndicesArray[CompactLODIndex], CompactLODIndex);
		CreateMeshLodDataNode(CompactLODIndex);
	}

	if (OriginalToCompactLODIndexMap.Num() == 0)
	{
		const int32 LODIndexZero = 0;
		//add LOD Index 0 in case no mesh resolved to a LOD index (e.g. no LOD set, or only entries without a LOD index)
		OriginalToCompactLODIndexMap.Add(LODIndexZero, LODIndexZero);
		CreateMeshLodDataNode(LODIndexZero);
	}
}

template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::FindAllAvailableLODIndices(const UInterchangeBaseNode* BaseNode, const int32 LODIndex, TSet<int32>& AvailableLODIndices)
{
	if (!BaseNode)
	{
		return;
	}

	if (const UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(BaseNode))
	{
		//No further recursion. End of the road.
		//INDEX_NONE: nothing placed this mesh at a LOD index, so it goes to every LOD (see GetDestinationLODIndices).
		if (LODIndex != INDEX_NONE)
		{
			AvailableLODIndices.Add(LODIndex);
		}
	}
	else if (const UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(BaseNode))
	{
		FString AssetInstanceUid;
		if (SceneNode->GetCustomAssetInstanceUid(AssetInstanceUid))
		{
			FindAllAvailableLODIndices(BaseNodeContainer.GetNode(AssetInstanceUid), LODIndex, AvailableLODIndices);
		}
	}
	else if (const UInterchangeMeshLODContainerNode* MeshLODContainerNode = Cast<UInterchangeMeshLODContainerNode>(BaseNode))
	{
		//Process sub LODs:
		ForEachContainerEntry(*MeshLODContainerNode, LODIndex, [&](const FInterchangeLODMeshData& NodeUidTransformsPair, const int32 EntryLODIndex)
			{
				FindAllAvailableLODIndices(BaseNodeContainer.GetNode(NodeUidTransformsPair.MeshUid), EntryLODIndex, AvailableLODIndices);
			});
	}
	else if (const UInterchangeInstancedStaticMeshComponentNode* ISMComponentNode = Cast<UInterchangeInstancedStaticMeshComponentNode>(BaseNode))
	{
		//We query the parent of ISMComponentNode, because the Interchange ComponentNode system is not part of the UInterchangeSceneNode system, especially for the GlobalTransform calculations.
		//For that reason we grab the ISMComponetNode's parent which is a UInterchangeSceneNode, acquire necessary transforms and then apply the ISComponentNode's relevant transforms.
		if (const UInterchangeSceneNode* ISMSceneNode = Cast<UInterchangeSceneNode>(BaseNodeContainer.GetNode(ISMComponentNode->GetParentUid())))
		{
			FString AssetInstanceUid;
			if (ISMComponentNode->GetCustomInstancedAssetUid(AssetInstanceUid))
			{
				FindAllAvailableLODIndices(BaseNodeContainer.GetNode(AssetInstanceUid), LODIndex, AvailableLODIndices);
			}
		}
	}
}

template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::ProcessNodeUids(const TArray<FString>& RenderNodeUids, const TArray<FString>& CollisionMeshUids)
{
	TArray<FString> CollisionMeshUidsToProcess = GenericMeshPipeline->bCollision ? CollisionMeshUids : TArray<FString>();

	TSet<FString> AllUniqueNodeUids;
	AllUniqueNodeUids.Append(RenderNodeUids);
	AllUniqueNodeUids.Append(CollisionMeshUidsToProcess);

	//Only add Unique NodeUids to the AllNodeUids list.
	AllNodeUids = AllUniqueNodeUids.Array();

    if (GenericMeshPipeline->bImportCollisionAccordingToMeshName)
    {
        PreProcess(RenderNodeUids);
    }
    else
    {
        PreProcess(AllNodeUids);
    }

	const int32 InitialLODIndex = INDEX_NONE; // this indicates for the processing system that node being processed should be part of all LODs.
	for (const FString& NodeUid : RenderNodeUids)
	{
		ProcessNode(BaseNodeContainer.GetNode(NodeUid),
			FMeshTransformTracker() /*MeshTransformTracker*/, nullptr /*CurrentSceneNode*/,
			InitialLODIndex,
            false /*bProcessAsSubmesh*/, false/*bProcessAsCollision*/);
	}

	if (GenericMeshPipeline->bImportCollisionAccordingToMeshName)
	{
		for (const FString& NodeUid : CollisionMeshUidsToProcess)
		{
			ProcessNode(BaseNodeContainer.GetNode(NodeUid),
				FMeshTransformTracker() /*MeshTransformTracker*/, nullptr /*CurrentSceneNode*/,
				InitialLODIndex,
				false /*bProcessAsSubmesh*/, true/*bProcessAsCollision*/);
		}
	}
	else
	{
		//In this case (where we import Collisision as Render meshes)
		// we need to make sure we are not re-processing nodes that are Render AND Collision nodes at the same time.
		TSet<FString> UniqueRenderNodeUids;
		UniqueRenderNodeUids.Append(RenderNodeUids);

		for (const FString& NodeUid : CollisionMeshUidsToProcess)
		{
			if (UniqueRenderNodeUids.Contains(NodeUid))
			{
				continue;
			}

			ProcessNode(BaseNodeContainer.GetNode(NodeUid),
				FMeshTransformTracker() /*MeshTransformTracker*/, nullptr /*CurrentSceneNode*/,
				InitialLODIndex,
				false /*bProcessAsSubmesh*/, false/*bProcessAsCollision*/);
		}
	}

	UE::Interchange::MeshesUtilities::ReorderSlotMaterialDependencies(*MeshFactoryNode, BaseNodeContainer);
}

template <class TMeshFactoryType>
void FInterchangeMeshLODDataParser<TMeshFactoryType>::ForEachContainerEntry(const UInterchangeMeshLODContainerNode& Container, const int32 LODIndex, TFunctionRef<void(const FInterchangeLODMeshData& Entry, const int32 EntryLODIndex)> Visit) const
{
	TMap<int32, TArray<FInterchangeLODMeshData>> EntriesPerLODIndex;
	Container.GetLODMeshDataPerLODIndices(EntriesPerLODIndex);

	// When this is a skeletal LODContainerNode (produced by FBX ProcessSkeletons), its entries
	// can be a mix of skinned and rigid (non-skinned) meshes. Filter entries by asset type:
	//   - Skeletal parser: include skinned entries always; include rigid entries only when
	//     bConvertStaticsInBoneHierarchyToSkeletals is true (rigid sections in the skeletal mesh).
	//   - Static parser:   include only rigid entries (skinned entries belong to the skeletal mesh).
	// For non-skeletal LODContainerNodes (standard LOD groups), include all entries unchanged.
	if (Container.GetMeshSkinComposition(&BaseNodeContainer) == EInterchangeMeshSkinCompositionType::SkinnedMixed)
	{
		for (TPair<int32, TArray<FInterchangeLODMeshData>>& LODEntries : EntriesPerLODIndex)
		{
			LODEntries.Value.RemoveAll([this](const FInterchangeLODMeshData& Entry)
				{
					const UInterchangeMeshBaseNode* EntryMeshNode = Cast<UInterchangeMeshBaseNode>(BaseNodeContainer.GetNode(Entry.MeshUid));
					const bool bEntryIsSkinned = EntryMeshNode && EntryMeshNode->IsSkinned();
					return !ShouldIncludeLODContainerEntry(bEntryIsSkinned);
				});
		}
	}

	auto VisitEntries = [&Visit](const TArray<FInterchangeLODMeshData>& Entries, const int32 EntryLODIndex)
		{
			for (const FInterchangeLODMeshData& Entry : Entries)
			{
				Visit(Entry, EntryLODIndex);
			}
		};

	//Entries without a LOD index go wherever the container is placed (every LOD when LODIndex is INDEX_NONE).
	TArray<FInterchangeLODMeshData> EntriesWithoutLODIndex;
	if (EntriesPerLODIndex.RemoveAndCopyValue(INDEX_NONE, EntriesWithoutLODIndex))
	{
		VisitEntries(EntriesWithoutLODIndex, LODIndex);
	}

	//LOD indices left with nothing for this parser are dropped on purpose: for its asset they are missing indices, so the closest index below (the higher-detail
	//level) applies, as a mesh asset cannot hold an empty LOD. An index holding only an empty LOD container is an authoring issue: it is kept and contributes nothing.
	for (TMap<int32, TArray<FInterchangeLODMeshData>>::TIterator It = EntriesPerLODIndex.CreateIterator(); It; ++It)
	{
		if (It->Value.IsEmpty())
		{
			It.RemoveCurrent();
		}
	}

	if (EntriesPerLODIndex.IsEmpty())
	{
		return;
	}

	//Nothing placed this LOD set: its own LOD indices are the LODs.
	if (LODIndex == INDEX_NONE)
	{
		for (const TPair<int32, TArray<FInterchangeLODMeshData>>& LODEntries : EntriesPerLODIndex)
		{
			VisitEntries(LODEntries.Value, LODEntries.Key);
		}
		return;
	}

	//A LOD set placed at LODIndex by another LOD set contributes only one of its LOD indices there (see UInterchangeMeshLODContainerNode's LODMeshDataPerLODIndices).
	int32 MatchedLODIndex = INDEX_NONE;
	int32 LowestLODIndex = MAX_int32;
	for (const TPair<int32, TArray<FInterchangeLODMeshData>>& LODEntries : EntriesPerLODIndex)
	{
		if (LODEntries.Key <= LODIndex)
		{
			MatchedLODIndex = FMath::Max(MatchedLODIndex, LODEntries.Key);
		}
		LowestLODIndex = FMath::Min(LowestLODIndex, LODEntries.Key);
	}
	VisitEntries(EntriesPerLODIndex.FindChecked(MatchedLODIndex != INDEX_NONE ? MatchedLODIndex : LowestLODIndex), LODIndex);
}

template <class TMeshFactoryType>
bool FInterchangeMeshLODDataParser<TMeshFactoryType>::ShouldIncludeLODContainerEntry(bool bEntryIsSkinned) const
{
	// When ForceAllMeshAsType is set, IsSkeletalMeshInstance / IsStaticMeshInstance guarantee
	// the suppressed pipeline never reaches this point. The active parser is the only destination
	// so all entries must be included — bConvertStaticsInBoneHierarchyToSkeletals redirect logic only applies
	// in the dual-pipeline IFMT_None case.
	if (ForceMeshType == EInterchangeForceMeshType::IFMT_SkeletalMesh ||
		ForceMeshType == EInterchangeForceMeshType::IFMT_StaticMesh)
	{
		return true;
	}

	// IFMT_None — normal dual-pipeline routing:
	//   Skeletal parser: always include skinned entries; include rigid entries only when
	//                    bConvertStaticsInBoneHierarchyToSkeletals is true (rigid sections in the skeletal mesh).
	//                    When flag is false, rigid entries are redirected to the static parser.
	//   Static parser:   include only rigid entries. Skinned entries belong to the skeletal mesh.
	if (bCreatingSkeletalMesh)
	{
		return bConvertStaticsInBoneHierarchyToSkeletals || bEntryIsSkinned;
	}
	else
	{
		return !bEntryIsSkinned;
	}
}

template struct FInterchangeMeshLODDataParser<UInterchangeStaticMeshFactoryNode>;
template struct FInterchangeMeshLODDataParser<UInterchangeSkeletalMeshFactoryNode>;
