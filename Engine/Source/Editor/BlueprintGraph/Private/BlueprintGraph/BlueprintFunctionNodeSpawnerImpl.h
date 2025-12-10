// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BlueprintNodeBinder.h"
#include "BlueprintNodeSignature.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Textures/SlateIcon.h"

namespace ENodeTitleType { enum Type : int; }
struct FLinearColor;
class FBlueprintActionFilter;
class UBlueprintNodeSpawner;
class UFunction;
class UK2Node_CallFunction;

/*******************************************************************************
 * Static UBlueprintFunctionNodeSpawner Helpers
 ******************************************************************************/

//------------------------------------------------------------------------------
namespace BlueprintFunctionNodeSpawnerImpl
{
	extern FVector2D BindingOffset;
	extern const FText FallbackCategory;

	bool BindFunctionNode(UK2Node_CallFunction* NewNode, FBindingObject BoundObject);
	template <class NodeType>
	bool BindFunctionNode(UK2Node_CallFunction* NewNode, UBlueprintNodeSpawner* BindingSpawner);

	FVector2D CalculateBindingPosition(UEdGraphNode* const InputNode);
	bool IsStructOperatorFunc(const UScriptStruct* Struct, const UFunction* Function, FName const OperatorMetaTag);

	FText GetNodeTitle(const UFunction* Function, ENodeTitleType::Type TitleType);
	FText GetMenuCategory(const UFunction* Function);
	bool IsActionFilteredOut(const UFunction* Function, FBlueprintActionFilter const& Filter);
	FText GetTooltipText(const UFunction* Function);
	FSlateIcon GetIconAndTint(const UFunction* Function, FLinearColor& OutColor);
	FString GetDocumentationLink(const UFunction* Function);
	FString GetDocumentationExcerptName(const UFunction* Function);
	FBlueprintNodeSignature GetSignature(const UFunction* Function);
	FText GetFunctionContextString(const UFunction* Function);
	TSubclassOf<UK2Node_CallFunction> GetCallFunctionNodeClass(const UFunction* Function);
}