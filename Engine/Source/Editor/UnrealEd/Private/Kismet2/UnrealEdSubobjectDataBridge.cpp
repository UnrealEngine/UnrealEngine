// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// UnrealEd-side implementation of the SubobjectDataInterface-owned ISubobjectDataBridge.

#include "SubobjectDataBridge.h"

#include "ComponentAssetBroker.h"
#include "Editor/IEditorBlueprintUtilsProvider.h"
#include "Editor/IEditorKismetUtilsProvider.h"
#include "Editor/IEditorMiscProvider.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintGraphBridge.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/ComponentEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Logging/MessageLog.h"
#include "SourceCodeNavigation.h"

#define LOCTEXT_NAMESPACE "UnrealEdSubobjectDataBridge"

namespace UE::Editor::Private
{

class FSubobjectDataBridgeImpl final : public ISubobjectDataBridge
{
public:
	virtual FProperty* GetPropertyForEditableNativeComponent(const UActorComponent* NativeComponent) override
	{
		return FComponentEditorUtils::GetPropertyForEditableNativeComponent(NativeComponent);
	}

	virtual bool IsValidVariableNameString(const UActorComponent* InComponent, const FString& InString) override
	{
		return FComponentEditorUtils::IsValidVariableNameString(InComponent, InString);
	}

	virtual bool IsComponentNameAvailable(const FString& InString, UObject* ComponentOwner, const UActorComponent* ComponentToIgnore) override
	{
		return FComponentEditorUtils::IsComponentNameAvailable(InString, ComponentOwner, ComponentToIgnore);
	}

	virtual FString GenerateValidVariableName(TSubclassOf<UActorComponent> InComponentClass, AActor* ComponentOwner) override
	{
		return FComponentEditorUtils::GenerateValidVariableName(InComponentClass, ComponentOwner);
	}

	virtual FString GenerateValidVariableNameFromAsset(UObject* Asset, AActor* ComponentOwner) override
	{
		return FComponentEditorUtils::GenerateValidVariableNameFromAsset(Asset, ComponentOwner);
	}

	virtual bool CanCopyComponent(const UActorComponent* ComponentToCopy) override
	{
		return FComponentEditorUtils::CanCopyComponent(ComponentToCopy);
	}

	virtual bool CanCopyComponents(const TArray<UActorComponent*>& ComponentsToCopy) override
	{
		return FComponentEditorUtils::CanCopyComponents(ComponentsToCopy);
	}

	virtual void CopyComponents(const TArray<UActorComponent*>& ComponentsToCopy) override
	{
		FComponentEditorUtils::CopyComponents(ComponentsToCopy);
	}

	virtual bool CanPasteComponents(const USceneComponent* RootComponent, bool bOverrideCanAttach, bool bPasteAsArchetypes) override
	{
		return FComponentEditorUtils::CanPasteComponents(RootComponent, bOverrideCanAttach, bPasteAsArchetypes);
	}

	virtual void PasteComponents(TArray<UActorComponent*>& OutPastedComponents, AActor* TargetActor, USceneComponent* TargetComponent) override
	{
		FComponentEditorUtils::PasteComponents(OutPastedComponents, TargetActor, TargetComponent);
	}

	virtual void GetComponentsFromClipboard(TMap<FName, FName>& OutParentMap, TMap<FName, UActorComponent*>& OutNewObjectMap, bool bGetComponentsAsArchetypes) override
	{
		FComponentEditorUtils::GetComponentsFromClipboard(OutParentMap, OutNewObjectMap, bGetComponentsAsArchetypes);
	}

	virtual int32 DeleteComponents(const TArray<UActorComponent*>& ComponentsToDelete, UActorComponent*& OutComponentToSelect) override
	{
		return FComponentEditorUtils::DeleteComponents(ComponentsToDelete, OutComponentToSelect);
	}

	virtual UActorComponent* DuplicateComponent(UActorComponent* TemplateComponent) override
	{
		return FComponentEditorUtils::DuplicateComponent(TemplateComponent);
	}

	virtual FName FindVariableNameGivenComponentInstance(const UActorComponent* ComponentInstance) override
	{
		return FComponentEditorUtils::FindVariableNameGivenComponentInstance(ComponentInstance);
	}

	virtual UActorComponent* FindMatchingComponent(const UActorComponent* ComponentInstance, TArrayView<UActorComponent* const> ComponentList) override
	{
		TInlineComponentArray<UActorComponent*> Components;
		Components.Append(ComponentList.GetData(), ComponentList.Num());
		return FComponentEditorUtils::FindMatchingComponent(ComponentInstance, Components);
	}

	virtual FText GetFriendlyClassDisplayName(const UClass* Class) override
	{
		return GetBlueprintGraphBridge().GetFriendlyClassDisplayName(Class);
	}

	virtual void ValidateBlueprintChildVariables(UBlueprint* InBlueprint, FName InVariableName) override
	{
		GetBlueprintGraphBridge().ValidateBlueprintChildVariables(InBlueprint, InVariableName);
	}

	virtual void MarkBlueprintAsStructurallyModified(UBlueprint* Blueprint) override
	{
		GetBlueprintGraphBridge().MarkBlueprintAsStructurallyModified(Blueprint);
	}

	virtual void MarkBlueprintAsModified(UBlueprint* Blueprint) override
	{
		GetBlueprintGraphBridge().MarkBlueprintAsModified(Blueprint);
	}

	virtual void RemoveVariableNodes(UBlueprint* Blueprint, FName VarName) override
	{
		GetBlueprintGraphBridge().RemoveVariableNodes(Blueprint, VarName);
	}

	virtual void RenameComponentMemberVariable(UBlueprint* Blueprint, USCS_Node* Node, FName NewName) override
	{
		GetBlueprintGraphBridge().RenameComponentMemberVariable(Blueprint, Node, NewName);
	}

	virtual void PostEditChangeBlueprintActors(UBlueprint* Blueprint, bool bComponentEditChange) override
	{
		GetBlueprintGraphBridge().PostEditChangeBlueprintActors(Blueprint, bComponentEditChange);
	}

	virtual FName FindUniqueKismetName(const UBlueprint* InBlueprint, const FString& InBaseName) override
	{
		check(GEditorBlueprintUtilsProvider);
		return GEditorBlueprintUtilsProvider->FindUniqueKismetName(InBlueprint, InBaseName);
	}

	virtual FString ReplaceInvalidBlueprintNameCharacters(FString InName) override
	{
		return GetBlueprintGraphBridge().ReplaceInvalidBlueprintNameCharactersInline(MoveTemp(InName));
	}

	virtual bool CanCreateBlueprintOfClass(const UClass* Class) override
	{
		return GetBlueprintGraphBridge().CanCreateBlueprintOfClass(Class);
	}

	virtual UBlueprint* CreateComponentBlueprint(UClass* ComponentClass, UObject* Outer, FName NewBPName) override
	{
		check(GEditorKismetUtilsProvider);
		return GEditorKismetUtilsProvider->CreateBlueprint(ComponentClass, Outer, NewBPName, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	}

	virtual void NotifyComponentBoundEventsRemoved(UBlueprint* Blueprint, FName VariableName) override
	{
		// If there are any Bound Component events for this property then give them compiler errors
		TArray<UEdGraphNode*> EventNodes;
		GetBlueprintGraphBridge().FindAllBoundEventsForComponent(Blueprint, VariableName, EventNodes);
		if (EventNodes.Num() > 0)
		{
			// Find any dynamic delegate nodes and give a compiler error for each that is problematic
			FCompilerResultsLog LogResults;
			FMessageLog MessageLog("BlueprintLog");

			// Add a compiler error for each bound event node
			for (UEdGraphNode* Node : EventNodes)
			{
				LogResults.Error(*LOCTEXT("RemoveBoundEvent_Error", "The component that @@ was bound to has been deleted! This node is no longer valid").ToString(), Node);
			}

			// Notify the user that these nodes are no longer valid
			MessageLog.NewPage(LOCTEXT("RemoveBoundEvent_Error_Label", "Removed Owner of Component Bound Event"));
			MessageLog.AddMessages(LogResults.Messages);
			MessageLog.Notify(LOCTEXT("RemoveBoundEvent_Error_Msg", "Removed Owner of Component Bound Event"));

			// Focus on the first node that we found
			GetBlueprintGraphBridge().BringKismetToFocusAttentionOnObject(EventNodes[0]);
		}
	}

	virtual UObject* GetAssetFromComponent(UActorComponent* InComponent) override
	{
		return FComponentAssetBrokerage::GetAssetFromComponent(InComponent);
	}

	virtual bool SupportsAssets(UActorComponent* InComponent) override
	{
		return FComponentAssetBrokerage::SupportsAssets(InComponent);
	}

	virtual bool AssignAssetToComponent(UActorComponent* InComponent, UObject* InAsset) override
	{
		return FComponentAssetBrokerage::AssignAssetToComponent(InComponent, InAsset);
	}

	virtual TSharedPtr<INameValidatorInterface> CreateKismetNameValidator(const UBlueprint* Blueprint, FName ExistingName) override
	{
		check(GetEditorMiscProvider());
		return GetEditorMiscProvider()->CreateBlueprintNameValidator(Blueprint, ExistingName, nullptr);
	}

	virtual TSharedPtr<INameValidatorInterface> CreateStringSetNameValidator(const FString& ExistingName) override
	{
		return MakeShareable(new FStringSetNameValidator(ExistingName));
	}

	virtual bool ShouldHideConstructionScriptComponentsInDetailsView() override
	{
		return GetBlueprintGraphBridge().GetHideConstructionScriptComponentsInDetailsView();
	}

	virtual const TSet<FString>& GetDisallowedHeaderNames() override
	{
		return FSourceCodeNavigation::GetSourceFileDatabase().GetDisallowedHeaderNames();
	}
};

static FSubobjectDataBridgeImpl GSubobjectDataBridgeImpl;

} // namespace UE::Editor::Private

void RegisterUnrealEdSubobjectDataBridge()
{
	SetSubobjectDataBridge(&UE::Editor::Private::GSubobjectDataBridgeImpl);
}

void UnregisterUnrealEdSubobjectDataBridge()
{
	SetSubobjectDataBridge(nullptr);
}

#undef LOCTEXT_NAMESPACE
