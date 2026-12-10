// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimGraphNodeConversion.h"

#include "AnimGraphNode_AimOffsetLookAt.h"
#include "AnimGraphNode_BlendSpaceEvaluator.h"
#include "AnimGraphNode_BlendSpaceGraph.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_PoseBlendNode.h"
#include "AnimGraphNode_PoseByName.h"
#include "AnimGraphNode_RotationOffsetBlendSpace.h"
#include "AnimGraphNode_RotationOffsetBlendSpaceGraph.h"
#include "AnimGraphNode_SequenceEvaluator.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/BlendSpace.h"
#include "Animation/PoseAsset.h"
#include "AssetRegistry/AssetData.h"
#include "Containers/ArrayView.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "Misc/AssertionMacros.h"

namespace UE::AnimGraph
{
	namespace Private
	{
		void CopyPinData(UEdGraphNode& OldNode, UEdGraphNode& NewNode, const TCHAR* PinName)
		{
			UEdGraphPin* OldPin = OldNode.FindPin(PinName);
			UEdGraphPin* NewPin = NewNode.FindPin(PinName);

			if (ensure(OldPin && NewPin))
			{
				NewPin->MovePersistentDataFromOldPin(*OldPin);
			}
		}

		template<typename NewNodeType, typename SetupType>
		NewNodeType* ReplaceNode(UEdGraphNode& OldNode, SetupType&& Setup, TConstArrayView<const TCHAR*> PinNames)
		{
			UEdGraph* TargetGraph = OldNode.GetGraph();
			TargetGraph->Modify();
			OldNode.Modify();

			FGraphNodeCreator<NewNodeType> NodeCreator(*TargetGraph);
			NewNodeType* NewNode = NodeCreator.CreateNode();
			Setup(*NewNode);
			NodeCreator.Finalize();

			FEdGraphUtilities::CopyCommonState(&OldNode, NewNode);

			for (const TCHAR* PinName : PinNames)
			{
				CopyPinData(OldNode, *NewNode, PinName);
			}

			TargetGraph->RemoveNode(&OldNode);

			return NewNode;
		}
	}

	UAnimGraphNode_SequenceEvaluator* ConvertToSequenceEvaluator(UAnimGraphNode_SequencePlayer& OldNode)
	{
		UAnimSequenceBase* Sequence = OldNode.Node.GetSequence();
		if (Sequence)
		{
			return Private::ReplaceNode<UAnimGraphNode_SequenceEvaluator>(OldNode, [Sequence](UAnimGraphNode_SequenceEvaluator& NewNode)
			{
				NewNode.Node.SetSequence(Sequence);
			}, { TEXT("Pose") });
		}

		return nullptr;
	}

	UAnimGraphNode_SequencePlayer* ConvertToSequencePlayer(UAnimGraphNode_SequenceEvaluator& OldNode)
	{
		UAnimSequenceBase* Sequence = OldNode.Node.GetSequence();
		if (Sequence)
		{
			return Private::ReplaceNode<UAnimGraphNode_SequencePlayer>(OldNode, [Sequence](UAnimGraphNode_SequencePlayer& NewNode)
			{
				NewNode.Node.SetSequence(Sequence);
			}, { TEXT("Pose") });
		}

		return nullptr;
	}

	UAnimGraphNode_BlendSpaceEvaluator* ConvertToBlendSpaceEvaluator(UAnimGraphNode_BlendSpacePlayer& OldNode)
	{
		UBlendSpace* BlendSpace = OldNode.Node.GetBlendSpace();
		if (BlendSpace)
		{
			return Private::ReplaceNode<UAnimGraphNode_BlendSpaceEvaluator>(OldNode, [BlendSpace](UAnimGraphNode_BlendSpaceEvaluator& NewNode)
			{
				NewNode.Node.SetBlendSpace(BlendSpace);
			}, { TEXT("X"), TEXT("Y"), TEXT("Pose") });
		}

		return nullptr;
	}

	UAnimGraphNode_BlendSpacePlayer* ConvertToBlendSpacePlayer(UAnimGraphNode_BlendSpaceEvaluator& OldNode)
	{
		UBlendSpace* BlendSpace = OldNode.Node.GetBlendSpace();
		if (BlendSpace)
		{
			return Private::ReplaceNode<UAnimGraphNode_BlendSpacePlayer>(OldNode, [BlendSpace](UAnimGraphNode_BlendSpacePlayer& NewNode)
			{
				NewNode.Node.SetBlendSpace(BlendSpace);
			}, { TEXT("X"), TEXT("Y"), TEXT("Pose") });
		}

		return nullptr;
	}

	UAnimGraphNode_BlendSpaceGraph* ConvertToBlendSpaceGraph(UAnimGraphNode_BlendSpacePlayer& OldNode)
	{
		UBlendSpace* BlendSpace = OldNode.Node.GetBlendSpace();
		if (BlendSpace)
		{
			const FName GroupName = OldNode.Node.GetGroupName();
			const bool bSyncGroup = GroupName != NAME_None && OldNode.Node.GetGroupMethod() == EAnimSyncMethod::SyncGroup;
			return Private::ReplaceNode<UAnimGraphNode_BlendSpaceGraph>(OldNode, [BlendSpace, GroupName, bSyncGroup](UAnimGraphNode_BlendSpaceGraph& NewNode)
			{
				if (bSyncGroup)
				{
					NewNode.SetSyncGroupName(GroupName);
				}
				NewNode.SetupFromAsset(FAssetData(BlendSpace), false);
			}, { TEXT("X"), TEXT("Y"), TEXT("Pose") });
		}

		return nullptr;
	}

	UAnimGraphNode_PoseBlendNode* ConvertToPoseBlender(UAnimGraphNode_PoseByName& OldNode)
	{
		UPoseAsset* PoseAsset = OldNode.Node.PoseAsset;
		if (PoseAsset)
		{
			return Private::ReplaceNode<UAnimGraphNode_PoseBlendNode>(OldNode, [PoseAsset](UAnimGraphNode_PoseBlendNode& NewNode)
			{
				NewNode.Node.PoseAsset = PoseAsset;
			}, { TEXT("Pose") });
		}

		return nullptr;
	}

	UAnimGraphNode_PoseByName* ConvertToPoseByName(UAnimGraphNode_PoseBlendNode& OldNode)
	{
		UPoseAsset* PoseAsset = OldNode.Node.PoseAsset;
		if (PoseAsset)
		{
			return Private::ReplaceNode<UAnimGraphNode_PoseByName>(OldNode, [PoseAsset](UAnimGraphNode_PoseByName& NewNode)
			{
				NewNode.Node.PoseAsset = PoseAsset;
			}, { TEXT("Pose") });
		}

		return nullptr;
	}

	UAnimGraphNode_AimOffsetLookAt* ConvertToAimOffsetLookAt(UAnimGraphNode_RotationOffsetBlendSpace& OldNode)
	{
		UBlendSpace* BlendSpace = OldNode.Node.GetBlendSpace();
		if (BlendSpace)
		{
			return Private::ReplaceNode<UAnimGraphNode_AimOffsetLookAt>(OldNode, [BlendSpace](UAnimGraphNode_AimOffsetLookAt& NewNode)
			{
				NewNode.Node.SetBlendSpace(BlendSpace);
			}, { TEXT("X"), TEXT("Y"), TEXT("Alpha"), TEXT("Pose"), TEXT("BasePose") });
		}

		return nullptr;
	}

	UAnimGraphNode_RotationOffsetBlendSpace* ConvertToAimOffsetSimple(UAnimGraphNode_AimOffsetLookAt& OldNode)
	{
		UBlendSpace* BlendSpace = OldNode.Node.GetBlendSpace();
		if (BlendSpace)
		{
			return Private::ReplaceNode<UAnimGraphNode_RotationOffsetBlendSpace>(OldNode, [BlendSpace](UAnimGraphNode_RotationOffsetBlendSpace& NewNode)
			{
				NewNode.Node.SetBlendSpace(BlendSpace);
			}, { TEXT("X"), TEXT("Y"), TEXT("Alpha"), TEXT("Pose"), TEXT("BasePose") });
		}

		return nullptr;
	}

	UAnimGraphNode_RotationOffsetBlendSpaceGraph* ConvertToAimOffsetGraph(UAnimGraphNode_RotationOffsetBlendSpace& OldNode)
	{
		UBlendSpace* BlendSpace = OldNode.Node.GetBlendSpace();
		if (BlendSpace)
		{
			const FName GroupName = OldNode.Node.GetGroupName();
			const bool bSyncGroup = GroupName != NAME_None && OldNode.Node.GetGroupMethod() == EAnimSyncMethod::SyncGroup;
			return Private::ReplaceNode<UAnimGraphNode_RotationOffsetBlendSpaceGraph>(OldNode, [BlendSpace, GroupName, bSyncGroup](UAnimGraphNode_RotationOffsetBlendSpaceGraph& NewNode)
			{
				if (bSyncGroup)
				{
					NewNode.SetSyncGroupName(GroupName);
				}
				NewNode.SetupFromAsset(FAssetData(BlendSpace), false);
			}, { TEXT("X"), TEXT("Y"), TEXT("Alpha"), TEXT("Pose"), TEXT("BasePose") });
		}

		return nullptr;
	}
}
