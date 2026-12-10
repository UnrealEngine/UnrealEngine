// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AnimGraphNode_Base.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_Root.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Engine/Blueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Templates/Casts.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RL5Developer::Tests
{
	inline UEdGraphPin* FindPosePin(UEdGraphNode* Node, EEdGraphPinDirection Direction)
	{
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin->Direction == Direction)
			{
				return Pin;
			}
		}
		return nullptr;
	}

	// A transient anim blueprint on Skeleton whose anim graph is input pose -> a node of RigNodeClass ->
	// output pose, or input pose -> output pose for no class, compiled; null, with the error added, when
	// it does not compile.
	inline UAnimBlueprint* MakeBlueprint(FAutomationTestBase& Test, USkeleton* Skeleton, UClass* RigNodeClass)
	{
		UAnimBlueprint* Blueprint = CastChecked<UAnimBlueprint>(FKismetEditorUtilities::CreateBlueprint(UAnimInstance::StaticClass(), GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAnimBlueprint::StaticClass(), TEXT("RL5AnimGraphNodeTest")), BPTYPE_Normal, UAnimBlueprint::StaticClass(), UAnimBlueprintGeneratedClass::StaticClass()));
		Blueprint->TargetSkeleton = Skeleton;

		UEdGraph* AnimGraph = nullptr;
		UAnimGraphNode_Root* Root = nullptr;
		for (UEdGraph* Graph : Blueprint->FunctionGraphs)
		{
			TArray<UAnimGraphNode_Root*> Roots;
			Graph->GetNodesOfClass(Roots);
			if (Roots.Num() == 1)
			{
				AnimGraph = Graph;
				Root = Roots[0];
			}
		}
		if (AnimGraph == nullptr)
		{
			Test.AddError(TEXT("the anim blueprint has no anim graph with an output pose"));
			return nullptr;
		}

		FGraphNodeCreator<UAnimGraphNode_LinkedInputPose> InputCreator(*AnimGraph);
		UAnimGraphNode_LinkedInputPose* Input = InputCreator.CreateNode();
		InputCreator.Finalize();
		UEdGraphPin* Pose = FindPosePin(Input, EGPD_Output);
		const UEdGraphSchema* Schema = AnimGraph->GetSchema();
		bool bLinked = true;
		if (RigNodeClass != nullptr)
		{
			UAnimGraphNode_Base* Rig = NewObject<UAnimGraphNode_Base>(AnimGraph, RigNodeClass);
			AnimGraph->AddNode(Rig, false, false);
			Rig->CreateNewGuid();
			Rig->PostPlacedNewNode();
			Rig->AllocateDefaultPins();
			bLinked = Schema->TryCreateConnection(Pose, FindPosePin(Rig, EGPD_Input));
			Pose = FindPosePin(Rig, EGPD_Output);
		}
		bLinked = bLinked && Schema->TryCreateConnection(Pose, FindPosePin(Root, EGPD_Input));
		if (!bLinked)
		{
			Test.AddError(TEXT("the anim graph's nodes do not link between the input pose and the output pose"));
			return nullptr;
		}

		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		if (Blueprint->Status == BS_Error || Blueprint->GeneratedClass == nullptr)
		{
			Test.AddError(TEXT("the anim blueprint does not compile"));
			return nullptr;
		}
		return Blueprint;
	}
}
