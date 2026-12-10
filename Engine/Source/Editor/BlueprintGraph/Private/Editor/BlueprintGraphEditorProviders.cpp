// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// BlueprintGraph-side implementations of the Engine-owned editor Kismet2-utils provider interfaces
// and of the UnrealEd-owned IBlueprintGraphBridge. Each impl is a stateless forward to the real
// BlueprintGraph static. All of them bind via self-registering statics at BlueprintGraph DLL
// static-init; FUnrealEdModule::StartupModule loads this module before any Blueprint asset can load.

#include "Kismet2/BlueprintGraphBridge.h"

#include "BlueprintEditorSettings.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Editor/IEditorBlueprintUtilsProvider.h"
#include "Editor/IEditorEnumUtilsProvider.h"
#include "Editor/IEditorKismetDebugProvider.h"
#include "Editor/IEditorKismetUtilsProvider.h"
#include "K2Node_AddComponent.h"
#include "K2Node_ComponentBoundEvent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Kismet2/KismetDebugUtilities.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/KismetNameValidators.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "Kismet2/StructureEditorUtils.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Templates/SharedPointer.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

namespace UE::BlueprintGraph::Private
{

// ---------------------------------------------------------------------------
// Blueprint utils (FBlueprintEditorUtils)
// ---------------------------------------------------------------------------
class FEditorBlueprintUtilsProviderImpl final : public IEditorBlueprintUtilsProvider
{
public:
	virtual void BuildComponentInstancingData(UActorComponent* ComponentTemplate, FBlueprintCookedComponentInstancingData& OutData, bool bUseTemplateArchetype) override
	{
		FBlueprintEditorUtils::BuildComponentInstancingData(ComponentTemplate, OutData, bUseTemplateArchetype);
	}
	virtual void ConformAllowDeletionFlag(UBlueprint* Blueprint) override { FBlueprintEditorUtils::ConformAllowDeletionFlag(Blueprint); }
	virtual void ConformCallsToParentFunctions(UBlueprint* Blueprint) override { FBlueprintEditorUtils::ConformCallsToParentFunctions(Blueprint); }
	virtual void ConformImplementedEvents(UBlueprint* Blueprint) override { FBlueprintEditorUtils::ConformImplementedEvents(Blueprint); }
	virtual void ConformImplementedInterfaces(UBlueprint* Blueprint) override { FBlueprintEditorUtils::ConformImplementedInterfaces(Blueprint); }
	virtual UBlueprint* FindBlueprintForGraph(const UEdGraph* Graph) override { return FBlueprintEditorUtils::FindBlueprintForGraph(Graph); }
	virtual UClass* FindFirstNativeClass(UClass* Class) override { return FBlueprintEditorUtils::FindFirstNativeClass(Class); }
	virtual FName FindLocalVariableNameByGuid(const UBlueprint* InBlueprint, const FGuid& InVariableGuid) override { return FBlueprintEditorUtils::FindLocalVariableNameByGuid(InBlueprint, InVariableGuid); }
	virtual UActorComponent* FindUCSComponentTemplate(const FComponentKey& ComponentKey, const FName& TemplateName) override { return FBlueprintEditorUtils::FindUCSComponentTemplate(ComponentKey, TemplateName); }
	virtual FName FindUniqueKismetName(const UBlueprint* InBlueprint, const FString& InBaseName, UStruct* InScope) override { return FBlueprintEditorUtils::FindUniqueKismetName(InBlueprint, InBaseName, InScope); }
	virtual UEdGraph* FindUserConstructionScript(const UBlueprint* Blueprint) override { return FBlueprintEditorUtils::FindUserConstructionScript(Blueprint); }
	virtual void FixLevelScriptActorBindings(ALevelScriptActor* LevelScriptActor, const ULevelScriptBlueprint* ScriptBlueprint) override { FBlueprintEditorUtils::FixLevelScriptActorBindings(LevelScriptActor, ScriptBlueprint); }
	virtual void FixupVariableDescription(UBlueprint* Blueprint, FBPVariableDescription& VarDesc) override { FBlueprintEditorUtils::FixupVariableDescription(Blueprint, VarDesc); }
	virtual void GetClassVariableList(const UBlueprint* Blueprint, TSet<FName>& VisibleVariables, bool bIncludePrivateVars) override { FBlueprintEditorUtils::GetClassVariableList(Blueprint, VisibleVariables, bIncludePrivateVars); }
	virtual bool GetFunctionGuidFromClassByFieldName(const UClass* InClass, const FName FunctionName, FGuid& FunctionGuid) override { return FBlueprintEditorUtils::GetFunctionGuidFromClassByFieldName(InClass, FunctionName, FunctionGuid); }
	virtual FName GetFunctionNameFromClassByGuid(const UClass* InClass, const FGuid FunctionGuid) override { return FBlueprintEditorUtils::GetFunctionNameFromClassByGuid(InClass, FunctionGuid); }
	virtual void GetFunctionNameList(const UBlueprint* Blueprint, TSet<FName>& FunctionNames) override { FBlueprintEditorUtils::GetFunctionNameList(Blueprint, FunctionNames); }
	virtual UClass* GetMostUpToDateClass(UClass* FromClass) override { return FBlueprintEditorUtils::GetMostUpToDateClass(FromClass); }
	virtual bool IsActorBased(const UBlueprint* Blueprint) override { return FBlueprintEditorUtils::IsActorBased(Blueprint); }
	virtual bool IsDataOnlyBlueprint(const UBlueprint* Blueprint) override { return FBlueprintEditorUtils::IsDataOnlyBlueprint(Blueprint); }
	virtual void LinkExternalDependencies(UBlueprint* Blueprint) override { FBlueprintEditorUtils::LinkExternalDependencies(Blueprint); }
	virtual void PostDuplicateBlueprint(UBlueprint* Blueprint, bool bDuplicateForPIE) override { FBlueprintEditorUtils::PostDuplicateBlueprint(Blueprint, bDuplicateForPIE); }
	virtual void PreloadBlueprintSpecificData(UBlueprint* Blueprint) override { FBlueprintEditorUtils::PreloadBlueprintSpecificData(Blueprint); }
	virtual void PreloadConstructionScript(UBlueprint* Blueprint) override { FBlueprintEditorUtils::PreloadConstructionScript(Blueprint); }
	virtual void PreloadConstructionScript(USimpleConstructionScript* SimpleConstructionScript) override { FBlueprintEditorUtils::PreloadConstructionScript(SimpleConstructionScript); }
	virtual bool PropertyValueFromString(const FProperty* Property, const FString& StrValue, uint8* Container, UObject* OwningObject, int32 PortFlags) override { return FBlueprintEditorUtils::PropertyValueFromString(Property, StrValue, Container, OwningObject, PortFlags); }
	virtual void PurgeNullGraphs(UBlueprint* Blueprint) override { FBlueprintEditorUtils::PurgeNullGraphs(Blueprint); }
	virtual void RecompileBeforeSaveIfNeeded(UBlueprint* Blueprint) override { FBlueprintEditorUtils::RecompileBeforeSaveIfNeeded(Blueprint); }
	virtual void RefreshVariables(UBlueprint* Blueprint) override { FBlueprintEditorUtils::RefreshVariables(Blueprint); }
	virtual void RemoveAllLocalBookmarks(const UBlueprint* ForBlueprint) override { FBlueprintEditorUtils::RemoveAllLocalBookmarks(ForBlueprint); }
	virtual void RemoveGeneratedClasses(UBlueprint* Blueprint) override { FBlueprintEditorUtils::RemoveGeneratedClasses(Blueprint); }
	virtual void RenameMemberVariable(UBlueprint* Blueprint, const FName OldName, const FName NewName) override { FBlueprintEditorUtils::RenameMemberVariable(Blueprint, OldName, NewName); }
	virtual void ReplaceVariableReferences(UBlueprint* Blueprint, const FName OldName, const FName NewName) override { FBlueprintEditorUtils::ReplaceVariableReferences(Blueprint, OldName, NewName); }
	virtual bool SupportsConstructionScript(const UBlueprint* Blueprint) override { return FBlueprintEditorUtils::SupportsConstructionScript(Blueprint); }
	virtual void UpdateComponentTemplates(UBlueprint* Blueprint) override { FBlueprintEditorUtils::UpdateComponentTemplates(Blueprint); }
	virtual void UpdateOutOfDateAnimBlueprints(UBlueprint* Blueprint) override { FBlueprintEditorUtils::UpdateOutOfDateAnimBlueprints(Blueprint); }
	virtual void UpdateRootComponentReference(UBlueprint* Blueprint) override { FBlueprintEditorUtils::UpdateRootComponentReference(Blueprint); }
	virtual void UpdateStalePinWatches(UBlueprint* Blueprint) override { FBlueprintEditorUtils::UpdateStalePinWatches(Blueprint); }
};

// ---------------------------------------------------------------------------
// Enum utils (FEnumEditorUtils)
// ---------------------------------------------------------------------------
class FEditorEnumUtilsProviderImpl final : public IEditorEnumUtilsProvider
{
public:
	virtual void EnsureAllDisplayNamesExist(UUserDefinedEnum* Enum) override { FEnumEditorUtils::EnsureAllDisplayNamesExist(Enum); }
	virtual bool IsNameAvailebleForUserDefinedEnum(FName Name) override { return FEnumEditorUtils::IsNameAvailebleForUserDefinedEnum(Name); }
	virtual bool IsProperNameForUserDefinedEnumerator(const UEnum* Enum, FString NewName) override { return FEnumEditorUtils::IsProperNameForUserDefinedEnumerator(Enum, NewName); }
	virtual void PostEditUndo(UUserDefinedEnum* Enum) override { FEnumEditorUtils::PostEditUndo(Enum); }
	virtual int64 ResolveEnumerator(const UEnum* Enum, FArchive& Ar, int64 EnumeratorValue) override { return FEnumEditorUtils::ResolveEnumerator(Enum, Ar, EnumeratorValue); }
	virtual void UpdateAfterPathChanged(UEnum* Enum) override { FEnumEditorUtils::UpdateAfterPathChanged(Enum); }
	virtual void UpgradeDisplayNamesFromMetaData(UUserDefinedEnum* Enum) override { FEnumEditorUtils::UpgradeDisplayNamesFromMetaData(Enum); }
};

// ---------------------------------------------------------------------------
// Kismet create/skeleton utils (FKismetEditorUtilities)
// ---------------------------------------------------------------------------
class FEditorKismetUtilsProviderImpl final : public IEditorKismetUtilsProvider
{
public:
	virtual UBlueprint* CreateBlueprint(UClass* ParentClass, UObject* Outer, const FName NewBPName, EBlueprintType BlueprintType, TSubclassOf<UBlueprint> BlueprintClassType, TSubclassOf<UBlueprintGeneratedClass> BlueprintGeneratedClassType, FName CallingContext) override
	{
		return FKismetEditorUtilities::CreateBlueprint(ParentClass, Outer, NewBPName, BlueprintType, BlueprintClassType, BlueprintGeneratedClassType, CallingContext);
	}
	virtual bool GenerateBlueprintSkeleton(UBlueprint* BlueprintObj, bool bForceRegeneration) override { return FKismetEditorUtilities::GenerateBlueprintSkeleton(BlueprintObj, bForceRegeneration); }
	virtual void BroadcastBlueprintUnloaded(UBlueprint* BP) override { FKismetEditorUtilities::OnBlueprintUnloaded.Broadcast(BP); }
	virtual void BroadcastBlueprintGeneratedClassUnloaded(UBlueprintGeneratedClass* BPGC) override { FKismetEditorUtilities::OnBlueprintGeneratedClassUnloaded.Broadcast(BPGC); }
	virtual void CompileBlueprint(UBlueprint* BP, int32 CompileOptions) override { FKismetEditorUtilities::CompileBlueprint(BP, static_cast<EBlueprintCompileOptions>(CompileOptions)); }
	virtual void AddComponentsToBlueprint(UBlueprint* BP, const TArray<UActorComponent*>& Components, int32 HarvestMode, bool bKeepMobility, USCS_Node* OptionalNewRootNode, TArray<USCS_Node*>* OutNodes) override
	{
		FKismetEditorUtilities::FAddComponentsToBlueprintParams Params;
		Params.HarvestMode = static_cast<FKismetEditorUtilities::EAddComponentToBPHarvestMode>(HarvestMode);
		Params.bKeepMobility = bKeepMobility;
		Params.OptionalNewRootNode = OptionalNewRootNode;
		Params.OutNodes = OutNodes;
		FKismetEditorUtilities::AddComponentsToBlueprint(BP, Components, Params);
	}
};

// ---------------------------------------------------------------------------
// Kismet debug utils (FKismetDebugUtilities)
// ---------------------------------------------------------------------------
class FEditorKismetDebugProviderImpl final : public IEditorKismetDebugProvider
{
public:
	virtual bool BlueprintHasBreakpoints(const UBlueprint* Blueprint) override { return FKismetDebugUtilities::BlueprintHasBreakpoints(Blueprint); }
	virtual void RestoreBreakpointsOnLoad(const UBlueprint* Blueprint) override { FKismetDebugUtilities::RestoreBreakpointsOnLoad(Blueprint); }
};

// ---------------------------------------------------------------------------
// BlueprintGraph bridge (UnrealEd-owned IBlueprintGraphBridge)
// ---------------------------------------------------------------------------
class FBlueprintGraphBridgeImpl final : public IBlueprintGraphBridge
{
public:
	// --- FBlueprintEditorUtils ---
	virtual void EnsureCachedDependenciesUpToDate(UBlueprint* Blueprint) override { FBlueprintEditorUtils::EnsureCachedDependenciesUpToDate(Blueprint); }
	virtual void FindAndSetDebuggableBlueprintInstances() override { FBlueprintEditorUtils::FindAndSetDebuggableBlueprintInstances(); }
	virtual TNotNull<UBlueprint*> FindBlueprintForGraphChecked(const UEdGraph* Graph) override { return FBlueprintEditorUtils::FindBlueprintForGraphChecked(Graph); }
	virtual void FindDependentBlueprints(UBlueprint* Blueprint, TArray<UBlueprint*>& DependentBlueprints) override { FBlueprintEditorUtils::FindDependentBlueprints(Blueprint, DependentBlueprints); }
	virtual bool FindReferencesToActorFromLevelScript(ULevelScriptBlueprint* LevelScriptBlueprint, AActor* InActor, TArray<UEdGraphNode*>& ReferencedToActors) override
	{
		TArray<UK2Node*> Nodes;
		const bool bResult = FBlueprintEditorUtils::FindReferencesToActorFromLevelScript(LevelScriptBlueprint, InActor, Nodes);
		ReferencedToActors.Append(Nodes);
		return bResult;
	}
	virtual FGuid FindUCSAddComponentNodeGuidForTemplate(const UBlueprint* Blueprint, const UActorComponent* ComponentTemplate) override
	{
		if (UEdGraph* UCSGraph = FBlueprintEditorUtils::FindUserConstructionScript(Blueprint))
		{
			TArray<UK2Node_AddComponent*> ComponentNodes;
			UCSGraph->GetNodesOfClass<UK2Node_AddComponent>(ComponentNodes);
			for (UK2Node_AddComponent* UCSNode : ComponentNodes)
			{
				if (ComponentTemplate == UCSNode->GetTemplateFromNode())
				{
					return UCSNode->NodeGuid;
				}
			}
		}
		return FGuid();
	}
	virtual void GatherDependencies(const UBlueprint* InBlueprint, TSet<TWeakObjectPtr<UBlueprint>>& Dependencies, TSet<TWeakObjectPtr<UStruct>>& OutUDSDependencies) override { FBlueprintEditorUtils::GatherDependencies(InBlueprint, Dependencies, OutUDSDependencies); }
	virtual void GetActorReferenceMap(UWorld* InWorld, TArray<UClass*>& InClassesToIgnore, TMap<AActor*, TArray<AActor*>>& OutReferencingActors) override { FBlueprintEditorUtils::GetActorReferenceMap(InWorld, InClassesToIgnore, OutReferencingActors); }
	virtual FString GetClassNameWithoutSuffix(const UClass* Class) override { return FBlueprintEditorUtils::GetClassNameWithoutSuffix(Class); }
	virtual FText GetFriendlyClassDisplayName(const UClass* Class) override { return FBlueprintEditorUtils::GetFriendlyClassDisplayName(Class); }
	virtual void HandleDisableEditableWhenInherited(UObject* ModifiedObject, TArray<UObject*>& ArchetypeInstances) override { FBlueprintEditorUtils::HandleDisableEditableWhenInherited(ModifiedObject, ArchetypeInstances); }
	virtual bool ImplementNewInterface(UBlueprint* Blueprint, FTopLevelAssetPath InterfaceClassPathName) override { return FBlueprintEditorUtils::ImplementNewInterface(Blueprint, InterfaceClassPathName); }
	virtual bool IsAnonymousBlueprintClass(const UClass* Class) override { return FBlueprintEditorUtils::IsAnonymousBlueprintClass(Class); }
	virtual bool IsEditorUtilityBlueprint(const UBlueprint* Blueprint) override { return FBlueprintEditorUtils::IsEditorUtilityBlueprint(Blueprint); }
	virtual bool IsLevelScriptBlueprint(const UBlueprint* Blueprint) override { return FBlueprintEditorUtils::IsLevelScriptBlueprint(Blueprint); }
	virtual bool KismetDiagnosticExec(const TCHAR* Stream, FOutputDevice& Ar) override { return FBlueprintEditorUtils::KismetDiagnosticExec(Stream, Ar); }
	virtual void MarkBlueprintAsModified(UBlueprint* Blueprint) override { FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint); }
	virtual void MarkBlueprintAsStructurallyModified(UBlueprint* Blueprint) override { FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint); }
	virtual void ModifyActorReferencedGraphNodes(ULevelScriptBlueprint* LevelScriptBlueprint, const AActor* InActor) override { FBlueprintEditorUtils::ModifyActorReferencedGraphNodes(LevelScriptBlueprint, InActor); }
	virtual void PostEditChangeBlueprintActors(UBlueprint* Blueprint, bool bComponentEditChange) override { FBlueprintEditorUtils::PostEditChangeBlueprintActors(Blueprint, bComponentEditChange); }
	virtual void RefreshAllNodes(UBlueprint* Blueprint) override { FBlueprintEditorUtils::RefreshAllNodes(Blueprint); }
	virtual void RemoveVariableNodes(UBlueprint* Blueprint, const FName VarName, bool const bForSelfOnly, UEdGraph* LocalGraphScope) override { FBlueprintEditorUtils::RemoveVariableNodes(Blueprint, VarName, bForSelfOnly, LocalGraphScope); }
	virtual void RenameComponentMemberVariable(UBlueprint* Blueprint, USCS_Node* Node, const FName NewName) override { FBlueprintEditorUtils::RenameComponentMemberVariable(Blueprint, Node, NewName); }
	virtual void ReplaceAllActorRefrences(ULevelScriptBlueprint* InLevelScriptBlueprint, AActor* InOldActor, AActor* InNewActor) override { FBlueprintEditorUtils::ReplaceAllActorRefrences(InLevelScriptBlueprint, InOldActor, InNewActor); }
	virtual FString ReplaceInvalidBlueprintNameCharactersInline(FString InBaseName) override { return FBlueprintEditorUtils::ReplaceInvalidBlueprintNameCharactersInline(MoveTemp(InBaseName)); }
	virtual void ValidateBlueprintChildVariables(UBlueprint* InBlueprint, const FName InVariableName) override { FBlueprintEditorUtils::ValidateBlueprintChildVariables(InBlueprint, InVariableName); }

	// --- UBlueprintEditorSettings ---
	virtual bool GetShowShortTooltips() override { return GetDefault<UBlueprintEditorSettings>()->bShowShortTooltips; }
	virtual bool GetHideConstructionScriptComponentsInDetailsView() override { return GetDefault<UBlueprintEditorSettings>()->bHideConstructionScriptComponentsInDetailsView; }

	// --- FKismetEditorUtilities ---
	virtual void BringKismetToFocusAttentionOnObject(const UObject* ObjectToFocusOn, bool bRequestRename) override { FKismetEditorUtilities::BringKismetToFocusAttentionOnObject(ObjectToFocusOn, bRequestRename); }
	virtual bool CanBlueprintImplementInterface(UBlueprint const* Blueprint, UClass const* Class) override { return FKismetEditorUtilities::CanBlueprintImplementInterface(Blueprint, Class); }
	virtual bool CanCreateBlueprintOfClass(const UClass* Class) override { return FKismetEditorUtilities::CanCreateBlueprintOfClass(Class); }
	virtual void CompileBlueprint(UBlueprint* BlueprintObj, int32 CompileOptions, FCompilerResultsLog* pResults) override { FKismetEditorUtilities::CompileBlueprint(BlueprintObj, static_cast<EBlueprintCompileOptions>(CompileOptions), pResults); }
	virtual UBlueprint* CreateBlueprintFromActor(const FString& Path, AActor* Actor, bool bReplaceActor, bool bKeepMobility) override
	{
		FKismetEditorUtilities::FCreateBlueprintFromActorParams Params;
		Params.bReplaceActor = bReplaceActor;
		Params.bKeepMobility = bKeepMobility;
		return FKismetEditorUtilities::CreateBlueprintFromActor(Path, Actor, Params);
	}
	virtual UBlueprint* CreateBlueprintFromClass(FText InWindowTitle, UClass* InParentClass, FString NewNameSuggestion) override { return FKismetEditorUtilities::CreateBlueprintFromClass(MoveTemp(InWindowTitle), InParentClass, MoveTemp(NewNameSuggestion)); }
	virtual void FindAllBoundEventsForComponent(const UBlueprint* Blueprint, FName PropertyName, TArray<UEdGraphNode*>& OutNodes) override
	{
		TArray<UK2Node_ComponentBoundEvent*> EventNodes;
		FKismetEditorUtilities::FindAllBoundEventsForComponent(Blueprint, PropertyName, EventNodes);
		OutNodes.Append(EventNodes);
	}
	virtual bool IsClassABlueprintSkeleton(const UClass* Class) override { return FKismetEditorUtilities::IsClassABlueprintSkeleton(Class); }
	virtual bool IsClassABlueprintSpawnableComponent(const UClass* Class) override { return FKismetEditorUtilities::IsClassABlueprintSpawnableComponent(Class); }
	virtual void ShowActorReferencesInLevelScript(const AActor* Actor) override { FKismetEditorUtilities::ShowActorReferencesInLevelScript(Actor); }
	virtual TMulticastDelegate<void(UBlueprint*)>& OnBlueprintUnloaded() override { return FKismetEditorUtilities::OnBlueprintUnloaded; }
	virtual TMulticastDelegate<void(UBlueprintGeneratedClass*)>& OnBlueprintGeneratedClassUnloaded() override { return FKismetEditorUtilities::OnBlueprintGeneratedClassUnloaded; }

	// --- FKismetDebugUtilities ---
	virtual void EndOfScriptExecution(const FBlueprintContextTracker& BlueprintContext) override { FKismetDebugUtilities::EndOfScriptExecution(BlueprintContext); }
	virtual UWorld* GetCurrentDebuggingWorld() override { return FKismetDebugUtilities::GetCurrentDebuggingWorld(); }
	virtual UEdGraphNode* GetCurrentInstruction() override { return FKismetDebugUtilities::GetCurrentInstruction(); }
	virtual bool IsSingleStepping() override { return FKismetDebugUtilities::IsSingleStepping(); }
	virtual void NotifyDebuggerOfStartOfGameFrame(UWorld* CurrentWorld) override { FKismetDebugUtilities::NotifyDebuggerOfStartOfGameFrame(CurrentWorld); }
	virtual void NotifyDebuggerOfEndOfGameFrame(UWorld* CurrentWorld) override { FKismetDebugUtilities::NotifyDebuggerOfEndOfGameFrame(CurrentWorld); }
	virtual void OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info) override { FKismetDebugUtilities::OnScriptException(ActiveObject, StackFrame, Info); }
	virtual void RequestAbortingExecution() override { FKismetDebugUtilities::RequestAbortingExecution(); }
	virtual void RequestSingleStepIn() override { FKismetDebugUtilities::RequestSingleStepIn(); }
	virtual void RequestStepOver() override { FKismetDebugUtilities::RequestStepOver(); }
	virtual void RequestStepOut() override { FKismetDebugUtilities::RequestStepOut(); }

	// --- FEnumEditorUtils ---
	virtual UEnum* CreateUserDefinedEnum(UObject* InParent, FName EnumName, EObjectFlags Flags) override { return FEnumEditorUtils::CreateUserDefinedEnum(InParent, EnumName, Flags); }

	// --- FStructureEditorUtils ---
	virtual bool UserDefinedStructEnabled() override { return FStructureEditorUtils::UserDefinedStructEnabled(); }
	virtual UUserDefinedStruct* CreateUserDefinedStruct(UObject* InParent, FName Name, EObjectFlags Flags) override { return FStructureEditorUtils::CreateUserDefinedStruct(InParent, Name, Flags); }
	virtual void VisitUserDefinedStructTextDefaultValues(UUserDefinedStruct* Struct, TFunctionRef<void(FString& InOutDefaultValue)> Visitor) override
	{
		if (UUserDefinedStructEditorData* EditorData = Cast<UUserDefinedStructEditorData>(Struct->EditorData))
		{
			for (FStructVariableDescription& VariableDesc : EditorData->VariablesDescriptions)
			{
				if (VariableDesc.Category == UEdGraphSchema_K2::PC_Text)
				{
					Visitor(VariableDesc.DefaultValue);
				}
			}
		}
	}
	virtual void RemoveInvalidStructureMemberVariableFromBlueprint(UBlueprint* Blueprint) override { FStructureEditorUtils::RemoveInvalidStructureMemberVariableFromBlueprint(Blueprint); }

	// --- FBlueprintCompileReinstancer ---
	virtual void ReplaceInstancesOfClass(UClass* OldClass, UClass* NewClass, const FReplaceInstancesOfClassParameters& Params) override { FBlueprintCompileReinstancer::ReplaceInstancesOfClass(OldClass, NewClass, Params); }
	virtual void BatchReplaceInstancesOfClass(const TMap<UClass*, UClass*>& InOldToNewClassMap, const FReplaceInstancesOfClassParameters& Params) override { FBlueprintCompileReinstancer::BatchReplaceInstancesOfClass(InOldToNewClassMap, Params); }

	// --- FKismetNameValidator ---
	virtual TSharedPtr<INameValidatorInterface> CreateBlueprintNameValidator(const UBlueprint* InBlueprint, const FName& InOriginalName, const UStruct* InValidationScope) override
	{
		return MakeShareable(new FKismetNameValidator(InBlueprint, InOriginalName, InValidationScope));
	}
};

// --- always-non-null providers: bound to the directly-dereferenced ::GEditor*Provider globals /
// the UnrealEd-owned bridge slot by self-registering statics. The impl instance is defined first
// (constructed first), then the registrar takes its address at BlueprintGraph DLL static-init. ---

static FEditorBlueprintUtilsProviderImpl GBlueprintUtilsProviderImpl;
static struct FEditorBlueprintUtilsProviderRegistrar
{
	FEditorBlueprintUtilsProviderRegistrar() { ::GEditorBlueprintUtilsProvider = &GBlueprintUtilsProviderImpl; }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// may run after this TU's static destructors. Nulling here would turn an ordinary shutdown
	// into a check() failure.
} GBlueprintUtilsProviderRegistrar_Instance;

static FEditorEnumUtilsProviderImpl GEnumUtilsProviderImpl;
static struct FEditorEnumUtilsProviderRegistrar
{
	FEditorEnumUtilsProviderRegistrar() { ::GEditorEnumUtilsProvider = &GEnumUtilsProviderImpl; }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// may run after this TU's static destructors. Nulling here would turn an ordinary shutdown
	// into a check() failure.
} GEnumUtilsProviderRegistrar_Instance;

static FEditorKismetUtilsProviderImpl GKismetUtilsProviderImpl;
static struct FEditorKismetUtilsProviderRegistrar
{
	FEditorKismetUtilsProviderRegistrar() { ::GEditorKismetUtilsProvider = &GKismetUtilsProviderImpl; }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// may run after this TU's static destructors. Nulling here would turn an ordinary shutdown
	// into a check() failure.
} GKismetUtilsProviderRegistrar_Instance;

static FEditorKismetDebugProviderImpl GKismetDebugProviderImpl;
static struct FEditorKismetDebugProviderRegistrar
{
	FEditorKismetDebugProviderRegistrar() { ::GEditorKismetDebugProvider = &GKismetDebugProviderImpl; }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// may run after this TU's static destructors. Nulling here would turn an ordinary shutdown
	// into a check() failure.
} GKismetDebugProviderRegistrar_Instance;

static FBlueprintGraphBridgeImpl GBlueprintGraphBridgeImpl;
static struct FBlueprintGraphBridgeRegistrar
{
	FBlueprintGraphBridgeRegistrar() { SetBlueprintGraphBridge(&GBlueprintGraphBridgeImpl); }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// (e.g. the FComponentTypeRegistry singleton destructor) may run after this TU's static
	// destructors. Nulling here would turn an ordinary shutdown into a check() failure.
} GBlueprintGraphBridgeRegistrar_Instance;

} // namespace UE::BlueprintGraph::Private
