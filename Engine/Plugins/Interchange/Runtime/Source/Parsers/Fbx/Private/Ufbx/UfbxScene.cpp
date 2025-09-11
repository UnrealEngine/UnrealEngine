// Copyright Epic Games, Inc. All Rights Reserved.

#include "UfbxScene.h"
#include "UfbxConvert.h"
#include "UfbxParser.h"

#include "InterchangeMeshNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeUserDefinedAttribute.h"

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

		// #ufbx_todo: Node->geometry_transform
		// #ufbx_todo: possible to set SetCustomGeometricTransform, SetCustomPivotNodeTransform?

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

		if (InNode.attrib_type == UFBX_ELEMENT_LOD_GROUP)
		{
			SceneNode->AddSpecializedType(FSceneNodeStaticData::GetLodGroupSpecializeTypeString());
		}

		for (const ufbx_prop& Prop : InNode.props.props)
		{
			if (Prop.flags & UFBX_PROP_FLAG_USER_DEFINED)
			{
				FString PropertyName = Convert::ToUnrealString(Prop.name);
				TOptional<FString> PayloadKey;
				// #ufbx_todo: animated prop; PayloadKey will be added then  

				switch (Prop.type)
				{
				case UFBX_PROP_UNKNOWN:
					break;
				case UFBX_PROP_BOOLEAN:
					{
						const bool PropertyValue = Prop.value_int != 0;
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				case UFBX_PROP_INTEGER:
					{
						const int32 PropertyValue = Prop.value_int;
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				case UFBX_PROP_NUMBER:
					{
						const float PropertyValue = Prop.value_real;
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				case UFBX_PROP_VECTOR:
					{
						const FVector4d PropertyValue = Convert::ConvertVec4(Prop.value_vec4);
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				case UFBX_PROP_COLOR:
					{
						const FVector PropertyValue = FVector(Convert::ConvertColor(Prop.value_vec4));
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				case UFBX_PROP_COLOR_WITH_ALPHA:
					{
						const FLinearColor PropertyValue = Convert::ConvertColor(Prop.value_vec4);
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				case UFBX_PROP_STRING:
					{
						const FString PropertyValue = Convert::ToUnrealString(Prop.value_str);
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				case UFBX_PROP_DATE_TIME:
					{
						const FDateTime PropertyValue(Prop.value_int);
						UInterchangeUserDefinedAttributesAPI::CreateUserDefinedAttribute(SceneNode, PropertyName, PropertyValue, PayloadKey);
					}
					break;
				// #ufbx_todo: support other useful custom attributes among these types
				case UFBX_PROP_TRANSLATION:
					break;
				case UFBX_PROP_ROTATION:
					break;
				case UFBX_PROP_SCALING:
					break;
				case UFBX_PROP_DISTANCE:
					break;
				case UFBX_PROP_COMPOUND:
					break;
				case UFBX_PROP_BLOB:
					break;
				case UFBX_PROP_REFERENCE:
					break;
				case UFBX_PROP_TYPE_FORCE_32BIT:
					break;
				}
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

	FString FUfbxScene::GetSkeletonRoot(ufbx_node* Node)
	{
		FString* SkeletonRootFound = SkeletonRootPerBone.Find(Node);
		return SkeletonRootFound ? *SkeletonRootFound : Parser.GetNodeUid(*SceneUtils::FindSkeletonRoot(Node));
	}
}

#undef LOCTEXT_NAMESPACE
