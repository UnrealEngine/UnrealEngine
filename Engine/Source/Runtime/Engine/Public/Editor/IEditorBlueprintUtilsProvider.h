// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Containers/ContainersFwd.h"
#include "UObject/NameTypes.h"

#if WITH_EDITOR

class AActor;
class ALevelScriptActor;
class UActorComponent;
class UBlueprint;
class UClass;
class UEdGraph;
class ULevelScriptBlueprint;
class UObject;
class UProperty;
class USimpleConstructionScript;
class UStruct;
class FProperty;
struct FBlueprintCookedComponentInstancingData;
struct FBPVariableDescription;
struct FComponentKey;
struct FGuid;

// Editor-side blueprint-editor-utils operations callable from the runtime Engine module.
// Every member mirrors the corresponding FBlueprintEditorUtils static method (same
// signature/defaults).
class IEditorBlueprintUtilsProvider
{
public:
	virtual ~IEditorBlueprintUtilsProvider() = default;

	virtual void BuildComponentInstancingData(UActorComponent* ComponentTemplate, FBlueprintCookedComponentInstancingData& OutData, bool bUseTemplateArchetype = false) = 0;
	virtual void ConformAllowDeletionFlag(UBlueprint* Blueprint) = 0;
	virtual void ConformCallsToParentFunctions(UBlueprint* Blueprint) = 0;
	virtual void ConformImplementedEvents(UBlueprint* Blueprint) = 0;
	virtual void ConformImplementedInterfaces(UBlueprint* Blueprint) = 0;
	virtual UBlueprint* FindBlueprintForGraph(const UEdGraph* Graph) = 0;
	virtual UClass* FindFirstNativeClass(UClass* Class) = 0;
	virtual FName FindLocalVariableNameByGuid(const UBlueprint* InBlueprint, const FGuid& InVariableGuid) = 0;
	virtual UActorComponent* FindUCSComponentTemplate(const FComponentKey& ComponentKey, const FName& TemplateName) = 0;
	virtual FName FindUniqueKismetName(const UBlueprint* InBlueprint, const FString& InBaseName, UStruct* InScope = nullptr) = 0;
	virtual UEdGraph* FindUserConstructionScript(const UBlueprint* Blueprint) = 0;
	virtual void FixLevelScriptActorBindings(ALevelScriptActor* LevelScriptActor, const ULevelScriptBlueprint* ScriptBlueprint) = 0;
	virtual void FixupVariableDescription(UBlueprint* Blueprint, FBPVariableDescription& VarDesc) = 0;
	virtual void GetClassVariableList(const UBlueprint* Blueprint, TSet<FName>& VisibleVariables, bool bIncludePrivateVars = false) = 0;
	virtual bool GetFunctionGuidFromClassByFieldName(const UClass* InClass, const FName FunctionName, FGuid& FunctionGuid) = 0;
	virtual FName GetFunctionNameFromClassByGuid(const UClass* InClass, const FGuid FunctionGuid) = 0;
	virtual void GetFunctionNameList(const UBlueprint* Blueprint, TSet<FName>& FunctionNames) = 0;
	virtual UClass* GetMostUpToDateClass(UClass* FromClass) = 0;
	virtual bool IsActorBased(const UBlueprint* Blueprint) = 0;
	virtual bool IsDataOnlyBlueprint(const UBlueprint* Blueprint) = 0;
	virtual void LinkExternalDependencies(UBlueprint* Blueprint) = 0;
	virtual void PostDuplicateBlueprint(UBlueprint* Blueprint, bool bDuplicateForPIE) = 0;
	virtual void PreloadBlueprintSpecificData(UBlueprint* Blueprint) = 0;
	virtual void PreloadConstructionScript(UBlueprint* Blueprint) = 0;
	virtual void PreloadConstructionScript(USimpleConstructionScript* SimpleConstructionScript) = 0;
	virtual bool PropertyValueFromString(const FProperty* Property, const FString& StrValue, uint8* Container, UObject* OwningObject = nullptr, int32 PortFlags = 0) = 0;
	virtual void PurgeNullGraphs(UBlueprint* Blueprint) = 0;
	virtual void RecompileBeforeSaveIfNeeded(UBlueprint* Blueprint) = 0;
	virtual void RefreshVariables(UBlueprint* Blueprint) = 0;
	virtual void RemoveAllLocalBookmarks(const UBlueprint* ForBlueprint) = 0;
	virtual void RemoveGeneratedClasses(UBlueprint* Blueprint) = 0;
	virtual void RenameMemberVariable(UBlueprint* Blueprint, const FName OldName, const FName NewName) = 0;
	virtual void ReplaceVariableReferences(UBlueprint* Blueprint, const FName OldName, const FName NewName) = 0;
	virtual bool SupportsConstructionScript(const UBlueprint* Blueprint) = 0;
	virtual void UpdateComponentTemplates(UBlueprint* Blueprint) = 0;
	virtual void UpdateOutOfDateAnimBlueprints(UBlueprint* Blueprint) = 0;
	virtual void UpdateRootComponentReference(UBlueprint* Blueprint) = 0;
	virtual void UpdateStalePinWatches(UBlueprint* Blueprint) = 0;

	// UBlueprintEditorSettings reads (the settings class lives in BlueprintGraph).
	virtual bool GetShowShortTooltips() = 0;
	virtual bool GetHideConstructionScriptComponentsInDetailsView() = 0;
};

extern ENGINE_API IEditorBlueprintUtilsProvider* GEditorBlueprintUtilsProvider;

#endif // WITH_EDITOR
