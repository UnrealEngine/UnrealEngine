// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

enum class EBehaviorTreeSearchType : uint8;
class UEdGraphNode;
class UObject;

// Copied from the Find in Behavior Tree panel (SFindInBT, Private/FindInBT.cpp) for UBehaviorTreeEditingSubsystem::FindGraphNodes; keep both in step.
namespace UE::BehaviorTreeScripting::Private
{
	/** Whether ComparisonString contains every token, ignoring case. */
	bool StringMatchesSearchTokens(const TArray<FString>& Tokens, const FString& ComparisonString);

	/**
	 * The text a graph node is matched by: its list view title, graph node class name and comment, with spaces removed.
	 * @param NodeTitle Node's GetNodeTitle(ENodeTitleType::ListView), passed in because callers already hold it.
	 */
	FString GetNodeSearchString(const UEdGraphNode& Node, const FString& NodeTitle);

	/**
	 * The text a decorator, service or composite decorator condition is matched by: GetNodeSearchString followed by the class name
	 * of Instance, its node instance, or "None" when it has none.
	 */
	FString GetSubnodeSearchString(const UEdGraphNode& Node, const FString& NodeTitle, const UObject* Instance);

	/**
	 * Whether one property of Instance that SearchType searches (blackboard key selectors and names, or gameplay tags, through
	 * nested structs and arrays) contains every token; always false for Node.
	 */
	bool InstancePropertyMatchesSearchTokens(const TArray<FString>& Tokens, EBehaviorTreeSearchType SearchType, const UObject* Instance);
}
