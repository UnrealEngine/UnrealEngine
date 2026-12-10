// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"

class AActor;
class FProperty;
class INameValidatorInterface;
class UActorComponent;
class UBlueprint;
class UClass;
class UObject;
class USceneComponent;
class USCS_Node;

/**
 * Editor-side operations SubobjectDataInterface needs but that live above it in the module graph
 * (component/blueprint editing utilities). Implemented and registered by UnrealEd.
 */
class ISubobjectDataBridge
{
public:
	virtual ~ISubobjectDataBridge() = default;

	// FComponentEditorUtils
	virtual FProperty* GetPropertyForEditableNativeComponent(const UActorComponent* NativeComponent) = 0;
	virtual bool IsValidVariableNameString(const UActorComponent* InComponent, const FString& InString) = 0;
	virtual bool IsComponentNameAvailable(const FString& InString, UObject* ComponentOwner, const UActorComponent* ComponentToIgnore) = 0;
	virtual FString GenerateValidVariableName(TSubclassOf<UActorComponent> InComponentClass, AActor* ComponentOwner) = 0;
	virtual FString GenerateValidVariableNameFromAsset(UObject* Asset, AActor* ComponentOwner) = 0;
	virtual bool CanCopyComponent(const UActorComponent* ComponentToCopy) = 0;
	virtual bool CanCopyComponents(const TArray<UActorComponent*>& ComponentsToCopy) = 0;
	virtual void CopyComponents(const TArray<UActorComponent*>& ComponentsToCopy) = 0;
	virtual bool CanPasteComponents(const USceneComponent* RootComponent, bool bOverrideCanAttach, bool bPasteAsArchetypes) = 0;
	virtual void PasteComponents(TArray<UActorComponent*>& OutPastedComponents, AActor* TargetActor, USceneComponent* TargetComponent) = 0;
	virtual void GetComponentsFromClipboard(TMap<FName, FName>& OutParentMap, TMap<FName, UActorComponent*>& OutNewObjectMap, bool bGetComponentsAsArchetypes) = 0;
	virtual int32 DeleteComponents(const TArray<UActorComponent*>& ComponentsToDelete, UActorComponent*& OutComponentToSelect) = 0;
	virtual UActorComponent* DuplicateComponent(UActorComponent* TemplateComponent) = 0;
	virtual FName FindVariableNameGivenComponentInstance(const UActorComponent* ComponentInstance) = 0;
	virtual UActorComponent* FindMatchingComponent(const UActorComponent* ComponentInstance, TArrayView<UActorComponent* const> ComponentList) = 0;

	// FBlueprintEditorUtils
	virtual FText GetFriendlyClassDisplayName(const UClass* Class) = 0;
	virtual void ValidateBlueprintChildVariables(UBlueprint* InBlueprint, FName InVariableName) = 0;
	virtual void MarkBlueprintAsStructurallyModified(UBlueprint* Blueprint) = 0;
	virtual void MarkBlueprintAsModified(UBlueprint* Blueprint) = 0;
	virtual void RemoveVariableNodes(UBlueprint* Blueprint, FName VarName) = 0;
	virtual void RenameComponentMemberVariable(UBlueprint* Blueprint, USCS_Node* Node, FName NewName) = 0;
	virtual void PostEditChangeBlueprintActors(UBlueprint* Blueprint, bool bComponentEditChange) = 0;
	virtual FName FindUniqueKismetName(const UBlueprint* InBlueprint, const FString& InBaseName) = 0;
	virtual FString ReplaceInvalidBlueprintNameCharacters(FString InName) = 0;

	// FKismetEditorUtilities
	virtual bool CanCreateBlueprintOfClass(const UClass* Class) = 0;
	/** Creates a normal blueprint (UBlueprint/UBlueprintGeneratedClass) with the given component class as parent. */
	virtual UBlueprint* CreateComponentBlueprint(UClass* ComponentClass, UObject* Outer, FName NewBPName) = 0;
	/** Puts a compiler error on every component-bound event node for the given (deleted) component variable, notifies the user and focuses the first node. */
	virtual void NotifyComponentBoundEventsRemoved(UBlueprint* Blueprint, FName VariableName) = 0;

	// FComponentAssetBrokerage
	virtual UObject* GetAssetFromComponent(UActorComponent* InComponent) = 0;
	virtual bool SupportsAssets(UActorComponent* InComponent) = 0;
	virtual bool AssignAssetToComponent(UActorComponent* InComponent, UObject* InAsset) = 0;

	// Kismet2 name validators
	virtual TSharedPtr<INameValidatorInterface> CreateKismetNameValidator(const UBlueprint* Blueprint, FName ExistingName) = 0;
	virtual TSharedPtr<INameValidatorInterface> CreateStringSetNameValidator(const FString& ExistingName) = 0;

	virtual bool ShouldHideConstructionScriptComponentsInDetailsView() = 0;
	virtual const TSet<FString>& GetDisallowedHeaderNames() = 0;
};

SUBOBJECTDATAINTERFACE_API void SetSubobjectDataBridge(ISubobjectDataBridge* InBridge);

/** Returns the registered bridge (registered by UnrealEd). Can be null only during engine shutdown. */
SUBOBJECTDATAINTERFACE_API ISubobjectDataBridge* GetSubobjectDataBridge();
