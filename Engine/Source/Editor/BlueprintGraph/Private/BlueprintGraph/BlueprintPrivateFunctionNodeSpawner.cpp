// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BlueprintGraph/BlueprintPrivateFunctionNodeSpawner.h"
#include "BlueprintGraph/BlueprintFunctionNodeSpawnerImpl.h"
#include "BlueprintNodeSpawnerUtils.h"
#include "BlueprintTypePromotion.h"
#include "K2Node_CallFunctionOnMember.h"
#include "ObjectEditorUtils.h"
#include "SNodePanel.h"

UBlueprintPrivateFunctionNodeSpawner::UBlueprintPrivateFunctionNodeSpawner(const FObjectInitializer& ObjectInitializer)
	: UBlueprintFieldNodeSpawner(ObjectInitializer)
{

}

UBlueprintPrivateFunctionNodeSpawner* UBlueprintPrivateFunctionNodeSpawner::Create(const UFunction* Function)
{
	check(Function != nullptr);
	
	bool const bIsPromotableFunction =
		TypePromoDebug::IsTypePromoEnabled() &&
		FTypePromotion::IsFunctionPromotionReady(Function);
	if(bIsPromotableFunction)
	{
		return nullptr;
	}

	// deconstruction of UBlueprintNodeSpawner::PrimeDefaultUiSpec and UBlueprintFunctionNodeSpawner::Create:
	UBlueprintPrivateFunctionNodeSpawner* Result = NewObject<UBlueprintPrivateFunctionNodeSpawner>();
	Result->SetField(const_cast<UFunction*>(Function));
	Result->NodeClass = BlueprintFunctionNodeSpawnerImpl::GetCallFunctionNodeClass(Function);
	FBlueprintActionUiSpec& MenuSignature = Result->DefaultMenuSignature;
	MenuSignature.MenuName = BlueprintFunctionNodeSpawnerImpl::GetNodeTitle(Function, ENodeTitleType::MenuTitle);
	MenuSignature.Category = BlueprintFunctionNodeSpawnerImpl::GetMenuCategory(Function);
	MenuSignature.Tooltip = BlueprintFunctionNodeSpawnerImpl::GetTooltipText(Function);
	MenuSignature.Keywords = UK2Node_CallFunction::GetKeywordsForFunction(Function);
	MenuSignature.Icon = BlueprintFunctionNodeSpawnerImpl::GetIconAndTint(Function, MenuSignature.IconTint);
	MenuSignature.DocLink = BlueprintFunctionNodeSpawnerImpl::GetDocumentationLink(Function);
	MenuSignature.DocExcerptTag = BlueprintFunctionNodeSpawnerImpl::GetDocumentationExcerptName(Function);
	return Result;
}
	
void UBlueprintPrivateFunctionNodeSpawner::Prime()
{
	// intentionally override and nop
}

FBlueprintActionUiSpec UBlueprintPrivateFunctionNodeSpawner::GetUiSpec(FBlueprintActionContext const& Context, FBindingSet const& Bindings) const
{
	FBlueprintActionUiSpec MenuSignature = DefaultMenuSignature;
	if (Bindings.Num() == 1)
	{
		FObjectProperty const* ObjectProperty = Bindings.CreateConstIterator()->Get<FObjectProperty>();
		if (ObjectProperty != nullptr)
		{
			FString BoundFunctionName = FString::Printf(TEXT("%s (%s)"), *MenuSignature.MenuName.ToString(), *ObjectProperty->GetName());
			MenuSignature.MenuName = FText::FromString(BoundFunctionName);
		}
	}
	return MenuSignature;
}

UEdGraphNode* UBlueprintPrivateFunctionNodeSpawner::Invoke(UEdGraph* ParentGraph, FBindingSet const& Bindings, FVector2D const Location) const
{
	auto PostSpawnSetupLambda = [](UEdGraphNode* NewNode, bool bIsTemplateNode, UFunction const* Function, FSetNodeFieldDelegate SetFieldDelegate, FCustomizeNodeDelegate UserDelegate)
	{
		SetFieldDelegate.ExecuteIfBound(NewNode, const_cast<UFunction*>(Function));
		UserDelegate.ExecuteIfBound(NewNode, bIsTemplateNode);
	};
	FCustomizeNodeDelegate PostSpawnSetupDelegate = FCustomizeNodeDelegate::CreateStatic(PostSpawnSetupLambda, GetFunction(), SetNodeFieldDelegate, CustomizeNodeDelegate);

	UClass* SpawnClass = NodeClass;

	const UBlueprintEditorSettings* BPSettings = GetDefault<UBlueprintEditorSettings>();

	bool const bSpawnCallOnMember = (Bindings.Num() == 1) && Bindings.CreateConstIterator()->Get<FObjectProperty>();
	if (bSpawnCallOnMember && (BPSettings->bCompactCallOnMemberNodes))
	{
		SpawnClass = UK2Node_CallFunctionOnMember::StaticClass();
	}

	// if this spawner was set up to spawn a bound node, reset this so the 
	// bound nodes get positioned properly..
	BlueprintFunctionNodeSpawnerImpl::BindingOffset = FVector2D::ZeroVector;

	UEdGraphNode* SpawnedNode = Super::SpawnNode<UEdGraphNode>(SpawnClass, ParentGraph, Bindings, Location, PostSpawnSetupDelegate);
	SpawnedNode->SnapToGrid(SNodePanel::GetSnapGridSize());
	return SpawnedNode;
}

bool UBlueprintPrivateFunctionNodeSpawner::IsTemplateNodeFilteredOut(FBlueprintActionFilter const& Filter) const
{
	return BlueprintFunctionNodeSpawnerImpl::IsActionFilteredOut(GetFunction(), Filter);
}

bool UBlueprintPrivateFunctionNodeSpawner::IsBindingCompatible(FBindingObject BindingCandidate) const
{
	UFunction const* Function = GetFunction();
	checkSlow(Function != nullptr);

	if ( !ensureMsgf(!FBlueprintNodeSpawnerUtils::IsStaleFieldAction(this), 
			TEXT("Invalid BlueprintFunctionNodeSpawner (for %s). Was the action database properly updated when this class was compiled?"), 
			*Function->GetOwnerClass()->GetName()) )
	{
		return false;
	}

	bool const bNodeTypeMatches = (NodeClass == UK2Node_CallFunction::StaticClass());
	bool bClassOwnerMatches = false;

	UClass* BindingClass = FBlueprintNodeSpawnerUtils::GetBindingClass(BindingCandidate)->GetAuthoritativeClass();
	if (UClass const* FuncOwner = Function->GetOwnerClass()->GetAuthoritativeClass())
	{
		bClassOwnerMatches = BindingClass && BindingClass->IsChildOf(FuncOwner);
	}

	return bNodeTypeMatches && bClassOwnerMatches && !FObjectEditorUtils::IsFunctionHiddenFromClass(Function, BindingClass);
}

bool UBlueprintPrivateFunctionNodeSpawner::CanBindMultipleObjects() const
{
	UFunction const* Function = GetFunction();
	check(Function != nullptr);
	return UK2Node_CallFunction::CanFunctionSupportMultipleTargets(Function);
}

bool UBlueprintPrivateFunctionNodeSpawner::BindToNode(UEdGraphNode* Node, FBindingObject Binding) const
{
	return BlueprintFunctionNodeSpawnerImpl::BindFunctionNode(CastChecked<UK2Node_CallFunction>(Node), Binding);
}

UFunction const* UBlueprintPrivateFunctionNodeSpawner::GetFunction() const
{
	return Cast<UFunction>(GetField().ToUObject());
}
