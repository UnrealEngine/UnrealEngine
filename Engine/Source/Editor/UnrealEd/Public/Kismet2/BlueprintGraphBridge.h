// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplatesFwd.h"

class AActor;
class FCompilerResultsLog;
class FOutputDevice;
class INameValidatorInterface;
class UActorComponent;
class UBlueprint;
class UBlueprintGeneratedClass;
class UClass;
class UEdGraph;
class UEdGraphNode;
class UEnum;
class ULevelScriptBlueprint;
class UObject;
class USCS_Node;
class UStruct;
class UUserDefinedStruct;
class UWorld;
struct FBlueprintContextTracker;
struct FBlueprintExceptionInfo;
struct FFrame;
struct FReplaceInstancesOfClassParameters;

/**
 * Bridge into the BlueprintGraph module for the pieces of it UnrealEd links against, so the
 * UnrealEd->BlueprintGraph link dependency can later be removed. Each member mirrors the
 * corresponding BlueprintGraph static (same signature/defaults) unless noted. Implemented and
 * bound via a self-registering static in BlueprintGraph (Editor/BlueprintGraphEditorProviders.cpp).
 */
class IBlueprintGraphBridge
{
public:
	virtual ~IBlueprintGraphBridge() = default;

	// --- FBlueprintEditorUtils ---
	virtual void EnsureCachedDependenciesUpToDate(UBlueprint* Blueprint) = 0;
	virtual void FindAndSetDebuggableBlueprintInstances() = 0;
	virtual TNotNull<UBlueprint*> FindBlueprintForGraphChecked(const UEdGraph* Graph) = 0;
	virtual void FindDependentBlueprints(UBlueprint* Blueprint, TArray<UBlueprint*>& DependentBlueprints) = 0;
	/** The UK2Node* results are returned as their UEdGraphNode base. */
	virtual bool FindReferencesToActorFromLevelScript(ULevelScriptBlueprint* LevelScriptBlueprint, AActor* InActor, TArray<UEdGraphNode*>& ReferencedToActors) = 0;
	/**
	 * Composite helper: searches the blueprint's user construction script for the AddComponent node
	 * whose component template matches, returning that node's guid (invalid guid when not found).
	 */
	virtual FGuid FindUCSAddComponentNodeGuidForTemplate(const UBlueprint* Blueprint, const UActorComponent* ComponentTemplate) = 0;
	/** Fills the sets without reading or writing the blueprint's CachedDependencies. */
	virtual void GatherDependencies(const UBlueprint* InBlueprint, TSet<TWeakObjectPtr<UBlueprint>>& Dependencies, TSet<TWeakObjectPtr<UStruct>>& OutUDSDependencies) = 0;
	virtual void GetActorReferenceMap(UWorld* InWorld, TArray<UClass*>& InClassesToIgnore, TMap<AActor*, TArray<AActor*>>& OutReferencingActors) = 0;
	virtual FString GetClassNameWithoutSuffix(const UClass* Class) = 0;
	virtual FText GetFriendlyClassDisplayName(const UClass* Class) = 0;
	virtual void HandleDisableEditableWhenInherited(UObject* ModifiedObject, TArray<UObject*>& ArchetypeInstances) = 0;
	virtual bool ImplementNewInterface(UBlueprint* Blueprint, FTopLevelAssetPath InterfaceClassPathName) = 0;
	virtual bool IsAnonymousBlueprintClass(const UClass* Class) = 0;
	virtual bool IsEditorUtilityBlueprint(const UBlueprint* Blueprint) = 0;
	virtual bool IsLevelScriptBlueprint(const UBlueprint* Blueprint) = 0;
	virtual bool KismetDiagnosticExec(const TCHAR* Stream, FOutputDevice& Ar) = 0;
	/** Mirrors the common 1-arg form; the FPropertyChangedEvent parameter is not bridged. */
	virtual void MarkBlueprintAsModified(UBlueprint* Blueprint) = 0;
	virtual void MarkBlueprintAsStructurallyModified(UBlueprint* Blueprint) = 0;
	virtual void ModifyActorReferencedGraphNodes(ULevelScriptBlueprint* LevelScriptBlueprint, const AActor* InActor) = 0;
	virtual void PostEditChangeBlueprintActors(UBlueprint* Blueprint, bool bComponentEditChange = false) = 0;
	virtual void RefreshAllNodes(UBlueprint* Blueprint) = 0;
	virtual void RemoveVariableNodes(UBlueprint* Blueprint, const FName VarName, bool const bForSelfOnly = true, UEdGraph* LocalGraphScope = nullptr) = 0;
	virtual void RenameComponentMemberVariable(UBlueprint* Blueprint, USCS_Node* Node, const FName NewName) = 0;
	/** [sic] mirrors the FBlueprintEditorUtils spelling. */
	virtual void ReplaceAllActorRefrences(ULevelScriptBlueprint* InLevelScriptBlueprint, AActor* InOldActor, AActor* InNewActor) = 0;
	virtual FString ReplaceInvalidBlueprintNameCharactersInline(FString InBaseName) = 0;
	/** Mirrors the 2-arg form; the PostValidationCallback parameter is not bridged. */
	virtual void ValidateBlueprintChildVariables(UBlueprint* InBlueprint, const FName InVariableName) = 0;

	// --- UBlueprintEditorSettings reads (the settings class lives in BlueprintGraph) ---
	virtual bool GetShowShortTooltips() = 0;
	virtual bool GetHideConstructionScriptComponentsInDetailsView() = 0;

	// --- FKismetEditorUtilities ---
	virtual void BringKismetToFocusAttentionOnObject(const UObject* ObjectToFocusOn, bool bRequestRename = false) = 0;
	virtual bool CanBlueprintImplementInterface(UBlueprint const* Blueprint, UClass const* Class) = 0;
	virtual bool CanCreateBlueprintOfClass(const UClass* Class) = 0;
	/** FKismetEditorUtilities::CompileBlueprint; CompileOptions is an EBlueprintCompileOptions bitmask. */
	virtual void CompileBlueprint(UBlueprint* BlueprintObj, int32 CompileOptions, FCompilerResultsLog* pResults = nullptr) = 0;
	/**
	 * FKismetEditorUtilities::CreateBlueprintFromActor; bReplaceActor/bKeepMobility are the
	 * FCreateBlueprintFromActorParams fields used by the bridged callers.
	 */
	virtual UBlueprint* CreateBlueprintFromActor(const FString& Path, AActor* Actor, bool bReplaceActor, bool bKeepMobility) = 0;
	virtual UBlueprint* CreateBlueprintFromClass(FText InWindowTitle, UClass* InParentClass, FString NewNameSuggestion = TEXT("")) = 0;
	/** The UK2Node_ComponentBoundEvent* results are returned as their UEdGraphNode base. */
	virtual void FindAllBoundEventsForComponent(const UBlueprint* Blueprint, FName PropertyName, TArray<UEdGraphNode*>& OutNodes) = 0;
	virtual bool IsClassABlueprintSkeleton(const UClass* Class) = 0;
	virtual bool IsClassABlueprintSpawnableComponent(const UClass* Class) = 0;
	virtual void ShowActorReferencesInLevelScript(const AActor* Actor) = 0;
	/** FKismetEditorUtilities::OnBlueprintUnloaded (FOnBlueprintUnloaded). */
	virtual TMulticastDelegate<void(UBlueprint*)>& OnBlueprintUnloaded() = 0;
	/** FKismetEditorUtilities::OnBlueprintGeneratedClassUnloaded (FOnBlueprintGeneratedClassUnloaded). */
	virtual TMulticastDelegate<void(UBlueprintGeneratedClass*)>& OnBlueprintGeneratedClassUnloaded() = 0;

	// --- FKismetDebugUtilities ---
	virtual void EndOfScriptExecution(const FBlueprintContextTracker& BlueprintContext) = 0;
	virtual UWorld* GetCurrentDebuggingWorld() = 0;
	virtual UEdGraphNode* GetCurrentInstruction() = 0;
	virtual bool IsSingleStepping() = 0;
	virtual void NotifyDebuggerOfStartOfGameFrame(UWorld* CurrentWorld) = 0;
	virtual void NotifyDebuggerOfEndOfGameFrame(UWorld* CurrentWorld) = 0;
	virtual void OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info) = 0;
	virtual void RequestAbortingExecution() = 0;
	virtual void RequestSingleStepIn() = 0;
	virtual void RequestStepOver() = 0;
	virtual void RequestStepOut() = 0;

	// --- FEnumEditorUtils ---
	virtual UEnum* CreateUserDefinedEnum(UObject* InParent, FName EnumName, EObjectFlags Flags) = 0;

	// --- FStructureEditorUtils ---
	virtual bool UserDefinedStructEnabled() = 0;
	virtual UUserDefinedStruct* CreateUserDefinedStruct(UObject* InParent, FName Name, EObjectFlags Flags) = 0;
	/**
	 * Visits each of the struct's member variable descriptions whose pin category is text
	 * (UEdGraphSchema_K2::PC_Text), passing the serialized default value for in-place editing.
	 */
	virtual void VisitUserDefinedStructTextDefaultValues(UUserDefinedStruct* Struct, TFunctionRef<void(FString& InOutDefaultValue)> Visitor) = 0;
	virtual void RemoveInvalidStructureMemberVariableFromBlueprint(UBlueprint* Blueprint) = 0;

	// --- FBlueprintCompileReinstancer ---
	virtual void ReplaceInstancesOfClass(UClass* OldClass, UClass* NewClass, const FReplaceInstancesOfClassParameters& Params) = 0;
	virtual void BatchReplaceInstancesOfClass(const TMap<UClass*, UClass*>& InOldToNewClassMap, const FReplaceInstancesOfClassParameters& Params) = 0;

	// --- FKismetNameValidator ---
	/** MakeShareable(new FKismetNameValidator(InBlueprint, InOriginalName, InValidationScope)) (the validator interface is UnrealEd-owned; the concrete validator lives in BlueprintGraph). */
	virtual TSharedPtr<INameValidatorInterface> CreateBlueprintNameValidator(const UBlueprint* InBlueprint, const FName& InOriginalName, const UStruct* InValidationScope) = 0;
};

UNREALED_API void SetBlueprintGraphBridge(IBlueprintGraphBridge* InBridge);

/** Returns the bound bridge; check()s that it is bound (it always is while the editor runs). */
UNREALED_API IBlueprintGraphBridge& GetBlueprintGraphBridge();
