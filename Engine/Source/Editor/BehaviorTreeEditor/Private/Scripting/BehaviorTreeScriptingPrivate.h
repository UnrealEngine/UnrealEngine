// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Kismet/KismetSystemLibrary.h"

class FBehaviorTreeEditor;
class UBehaviorTree;
class UBehaviorTreeGraph;
class UEdGraphNode;

namespace UE::BehaviorTreeScripting::Private
{
	/** Raises a script error, the way every Behavior Tree scripting function reports a failure. */
	inline void Raise(const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(Message);
	}
}

// defined in BehaviorTreeEditingSubsystem.cpp, shared with the other Behavior Tree scripting files
namespace UE::BehaviorTreeEditing::Private
{
	/** The open Behavior Tree editor of a non-null tree; raises and returns null when there is none. */
	FBehaviorTreeEditor* GetOpenEditor(UBehaviorTree* Tree);

	/** Whether Node is listed by Graph or held as a subnode by a node Graph lists; a removed node keeps its outer, so the outer is not enough. */
	bool IsLiveMainGraphNode(const UBehaviorTreeGraph& Graph, const UEdGraphNode& Node);
}
