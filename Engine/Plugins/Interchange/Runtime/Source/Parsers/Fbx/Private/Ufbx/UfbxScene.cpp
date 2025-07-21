// Copyright Epic Games, Inc. All Rights Reserved.

#include "UfbxScene.h"
#include "UfbxConvert.h"
#include "UfbxParser.h"

#include "InterchangeMeshNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#define LOCTEXT_NAMESPACE "InterchangeFbxParser"

namespace UE::Interchange::Private
{
	namespace SceneUtils
	{
		// UE::Interchange::Private::CreateTrackNodeUid
		FString CreateTrackNodeUid(const FString& JointUid, const int32 AnimationIndex)
		{
			FString TrackNodeUid = TEXT("\\SkeletalAnimation\\") + JointUid + TEXT("\\") + FString::FromInt(AnimationIndex);
			return TrackNodeUid;
		}

		UInterchangeSceneNode* CreateTransformNode(FUfbxParser& Parser, UInterchangeBaseNodeContainer& NodeContainer, const FString& NodeName, const FString& NodeUID, const FTransform& LocalTransform, const FString& ParentNodeUID)
		{
			UInterchangeSceneNode* TransformNode = NewObject<UInterchangeSceneNode>(&NodeContainer, NAME_None);
			if (!ensure(TransformNode))
			{
				UInterchangeResultError_Generic* Message = Parser.AddMessage<UInterchangeResultError_Generic>();
				Message->Text = LOCTEXT("TransformNodeAllocationError", "Unable to allocate a node when importing FBX.");
				return nullptr;
			}
			NodeContainer.SetupNode(TransformNode, NodeUID, NodeName, EInterchangeNodeContainerType::TranslatedScene, ParentNodeUID);
			constexpr bool bResetCache = false;
			TransformNode->SetCustomLocalTransform(&NodeContainer, LocalTransform, bResetCache);


			return TransformNode;
		}

		void InitHierarchyRecursively(FUfbxParser& Parser, UInterchangeBaseNodeContainer& NodeContainer, ufbx_node& Node, UInterchangeSceneNode* ParentSceneNode)
		{
			Convert::FNodeNameAndUid NodeNameAndUid(Parser, ParentSceneNode, Node);
			UInterchangeSceneNode* SceneNode = CreateTransformNode(Parser,
				NodeContainer, NodeNameAndUid.Name, NodeNameAndUid.UniqueID, Convert::ConvertTransform(Node.local_transform), ParentSceneNode ? ParentSceneNode->GetUniqueID() : TEXT(""));

			Parser.ElementIdToSceneNode.Add(Node.element_id, SceneNode);

			for (ufbx_node* Child : Node.children)
			{
				InitHierarchyRecursively(Parser, NodeContainer, *Child, SceneNode);
			}
		};

		// Inspired by UE::Interchange::Private::FFbxScene::FindCommonJointRootNode, to match how FbxParser creates skeleton
		// This function makes root of the skeleton to be a node just above topmost bone(node participating in skinning)
		// Not sure why this is done like this in FBX SDK 
		ufbx_node* FindSkeletonRoot(ufbx_node* Bone)
		{
			while (Bone && Bone->parent)
			{
				ufbx_node* ParentNode = Bone->parent;
				if (ParentNode->parent &&
					(ParentNode->attrib_type == UFBX_ELEMENT_EMPTY
						|| ParentNode->attrib_type == UFBX_ELEMENT_MESH
						|| ParentNode->attrib_type == UFBX_ELEMENT_BONE))
				{
					if (ParentNode->mesh && ParentNode->mesh->skin_deformers.count > 0)
					{
						break;
					}
					Bone = ParentNode;
				}
				else
				{
					break;
				}
			}
			return Bone;
		}

	}

	void FUfbxScene::ProcessNode(UInterchangeBaseNodeContainer& NodeContainer, const ufbx_node& InNode)
	{
		UInterchangeSceneNode** SceneNodeFound = Parser.ElementIdToSceneNode.Find(InNode.element_id);
		if (!ensureMsgf(SceneNodeFound, TEXT("Expected to have node already created when processing")))
		{
			return;
		}

		UInterchangeSceneNode* SceneNode = *SceneNodeFound;

		// todo: Node->geometry_transform
		// todo: possible to set SetCustomGeometricTransform, SetCustomPivotNodeTransform?

		if (InNode.mesh)
		{
			FString MeshUniqueID = Parser.GetMeshUid(InNode.mesh->element);
			
			if (const UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(NodeContainer.GetNode(MeshUniqueID)))
			{
				SceneNode->SetCustomAssetInstanceUid(MeshNode->GetUniqueID());
			}
		}

		auto IsInSkeleton = [this](const ufbx_node& Node)
		{
			if (CommonJointRootNodes.IsEmpty())
			{
				return false;
			}

			for (const ufbx_node* Parent = &Node;Parent;Parent = Parent->parent)
			{
				if (CommonJointRootNodes.Contains(Parent->element_id))
				{
					return true;
				}
			}
			return false;
			
		};
		
		if (InNode.bone || IsInSkeleton(InNode))
		{
			UInterchangeSceneNode* UnrealNode = SceneNode;

			// To recognize Node as a Joint, see e.g. UInterchangePipelineMeshesUtilities::CreateInterchangePipelineMeshesUtilities
			UnrealNode->AddSpecializedType(FSceneNodeStaticData::GetJointSpecializeTypeString());

			FString JointNodeName = Parser.GetElementName(InNode.element, true);
			UnrealNode->SetDisplayLabel(JointNodeName);

			if (InNode.bind_pose)
			{
				ufbx_bone_pose* BonePose = ufbx_get_bone_pose(InNode.bind_pose, &InNode);
				FTransform LocalBindTransform = Convert::ConvertTransform(ufbx_matrix_to_transform(&BonePose->bone_to_parent));
				constexpr bool bResetCache = false;
				UnrealNode->SetCustomBindPoseLocalTransform(&NodeContainer, LocalBindTransform, bResetCache);
			}
		}
	}

	void FUfbxScene::ProcessNodes(UInterchangeBaseNodeContainer& NodeContainer)
	{
		for (ufbx_node* Node : Parser.Scene->nodes)
		{
			ProcessNode(NodeContainer, *Node);
		}
	}

	void FUfbxScene::InitHierarchy(UInterchangeBaseNodeContainer& NodeContainer)
	{
		ufbx_node* RootNode = Parser.Scene->root_node;
		Parser.ElementIdToSceneNode.Reserve(Parser.Scene->nodes.count);

		SceneUtils::InitHierarchyRecursively(Parser, NodeContainer, *RootNode, nullptr);

		for (ufbx_node* Node : Parser.Scene->nodes)
		{
			if (!ensureMsgf(Node, TEXT("Not expected ufbx scene nodes to contain a nullptr")))
			{
				continue;
			}
			
			if (Node->bone)
			{
				if (uint32 SkeletonRoot = SceneUtils::FindSkeletonRoot(Node)->element_id)
				{
					CommonJointRootNodes.FindOrAdd(SkeletonRoot);
				}
			}

			if (!Node->parent && (Node->element_id != RootNode->element_id)) 
			{
				SceneUtils::InitHierarchyRecursively(Parser, NodeContainer, *Node, nullptr);
			}
		}
	}

	void FUfbxScene::AddAnimation(UInterchangeBaseNodeContainer& NodeContainer)
	{
		double FrameRate = Parser.Scene->settings.frames_per_second;

		int32 AnimStackCount = Parser.Scene->anim_stacks.count;
		for (int32 AnimStackIndex = 0; AnimStackIndex < AnimStackCount; ++AnimStackIndex)
		{
			ufbx_anim_stack* Stack = Parser.Scene->anim_stacks[AnimStackIndex];

			ufbx_bake_opts BakeOptions = {};
			BakeOptions.maximum_sample_rate = FrameRate;
			BakeOptions.minimum_sample_rate = FrameRate;
			BakeOptions.resample_rate = FrameRate;

			ufbx_error ErrorResult;

			ufbx_shared_ptr<ufbx_baked_anim> BakedAnim(ufbx_bake_anim(Parser.Scene, Stack->anim, &BakeOptions, &ErrorResult));
			if (!BakedAnim)
			{
				UInterchangeResultError_Generic* Message = Parser.AddMessage<UInterchangeResultError_Generic>();

				TArray<char> ErrorBuf;
				ErrorBuf.SetNum(ErrorResult.info_length+64);
				ufbx_format_error(ErrorBuf.GetData(), ErrorBuf.Num(), &ErrorResult);

				Message->Text = FText::Format(LOCTEXT("AnimBakeError", "UFBX couldn't bake animation: '{0}'."), FText::FromString(UTF8_TO_TCHAR(ErrorBuf.GetData())));
				continue;
			}

			TConstArrayView<ufbx_baked_node> BakedNodes(BakedAnim->nodes.data, BakedAnim->nodes.count);
			if (BakedNodes.IsEmpty())
			{
				continue;
			}

			TConstArrayView<ufbx_node*> FbxNodes(Parser.Scene->nodes.data, Parser.Scene->nodes.count);

			uint32_t NodeTypeId = BakedNodes[0].typed_id;
			if (!ensure(FbxNodes.IsValidIndex(NodeTypeId)))
			{
				continue;
			}

			FString DisplayString = Convert::ToUnrealString(Stack->name);
			FString SkeletonRootNodeUid = Parser.GetNodeUid(*SceneUtils::FindSkeletonRoot(FbxNodes[NodeTypeId]));
			FString TrackNodeUid = SceneUtils::CreateTrackNodeUid(SkeletonRootNodeUid, AnimStackIndex);

			UInterchangeSkeletalAnimationTrackNode* SkeletalAnimationTrackNode = NewObject< UInterchangeSkeletalAnimationTrackNode >(&NodeContainer);
			SkeletalAnimationTrackNode->InitializeNode(TrackNodeUid, DisplayString, EInterchangeNodeContainerType::TranslatedAsset);
			SkeletalAnimationTrackNode->AddBooleanAttribute(TEXT("RenameLikeLegacyFbx"), true);
			SkeletalAnimationTrackNode->SetCustomAnimationSampleRate(Parser.Scene->settings.frames_per_second);

			SkeletalAnimationTrackNode->SetCustomSkeletonNodeUid(SkeletonRootNodeUid);
			
			SkeletalAnimationTrackNode->SetCustomAnimationStartTime(Stack->anim->time_begin);
			SkeletalAnimationTrackNode->SetCustomAnimationStopTime(Stack->anim->time_end);

			SkeletalAnimationTrackNode->SetCustomSourceTimelineAnimationStartTime(Stack->time_begin);
			SkeletalAnimationTrackNode->SetCustomSourceTimelineAnimationStopTime(Stack->time_end);

			for (int32 BakedNodeIndex = 0; BakedNodeIndex < BakedAnim->nodes.count; ++BakedNodeIndex)
			{
				const ufbx_baked_node& BakedNode = BakedAnim->nodes[BakedNodeIndex];

				if (!ensureMsgf(FbxNodes.IsValidIndex(BakedNode.typed_id), TEXT("Unexpected type_id encountered in ufbx baked anim nodes")))
				{
					continue;
				}

				ufbx_node* Node = FbxNodes[BakedNode.typed_id];
				FString NodeUid = Parser.GetNodeUid(*Node);

				// todo: Need check animated parents - whole subtree has to be animated too?
				// see UE::Interchange::Private::FFbxAnimation::AddSkeletalTransformAnimation
				// or maybe there's an option in ufbx baking that already does that?

				FString PayLoadKey = NodeUid + TEXT("_") + FString::FromInt(AnimStackIndex) + TEXT("_SkeletalAnimationPayloadKey");

				Parser.PayloadContexts.Add(PayLoadKey, FSkeletalAnimationPayloadContext{NodeUid, AnimStackIndex, BakedNodeIndex, BakedAnim});

				SkeletalAnimationTrackNode->SetAnimationPayloadKeyForSceneNodeUid(NodeUid, PayLoadKey, EInterchangeAnimationPayLoadType::BAKED);

				NodeContainer.AddNode(SkeletalAnimationTrackNode);
			}
		}

	}

}

#undef LOCTEXT_NAMESPACE
