// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/IsSorted.h"
#include "AssetOperations/NiagaraHandleConversions.h"
#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "EditApi/NiagaraEditApiCodeModules.h"
#include "EditApi/NiagaraEditApiLightweight.h"
#include "EditApi/NiagaraEditApiSimulationStages.h"
#include "EditApi/NiagaraEditApiStacks.h"
#include "EditApi/NiagaraEditApiSubsystem.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/ScopeExit.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackScriptItemGroup.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"
#include "ViewModels/TNiagaraViewModelManager.h"

namespace NiagaraEditApiStacksTestsPrivate
{

/** The areas as Python reaches them, unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem). */
UNiagaraEditApiSubsystem* Api()
{
	return GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>();
}

UNiagaraEditApiStacks* Stacks()
{
	return Api()->Stacks;
}

UNiagaraScript* LoadScript(const TCHAR* Path)
{
	return LoadObject<UNiagaraScript>(nullptr, Path);
}

/** Its default sprite size scale is a linked value the stack's add menu sets up, which the graph alone does not give a new call. */
const TCHAR* ScaleSpriteSizePath = TEXT("/Niagara/Modules/Update/Size/ScaleSpriteSize.ScaleSpriteSize");

/** Has several versions. */
const TCHAR* ShapeLocationPath = TEXT("/Niagara/Modules/Spawn/Location/V2/ShapeLocation.ShapeLocation");

}

BEGIN_DEFINE_SPEC(FNiagaraEditApiStacksSpec, "Niagara.Editor.EditApi.Stacks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	FGuid InheritedModuleId;

	/** Script errors Call raised, which Python turns into exceptions. */
	FString CaptureScriptErrors(TFunction<void()>&& Call)
	{
		// The capture claims the error but ThrowScriptException still logs it, and these errors are expected.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void TestRaised(const TCHAR* What, TFunction<void()>&& Call, const FString& Needle)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises mentioning '%s': %s"), What, *Needle, *Error), !Error.IsEmpty() && Error.Contains(Needle));
	}

	void TestNotRaised(const TCHAR* What, TFunction<void()>&& Call)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises nothing: %s"), What, *Error), Error.IsEmpty());
	}

	const FNiagaraEmitterHandle& GetEmitterHandle() const
	{
		return System->GetEmitterHandles()[0];
	}

	FNiagaraStackHandle FindStack(ENiagaraEditApiScriptUsage Usage, FGuid UsageId = FGuid())
	{
		const bool bIsSystemUsage = Usage == ENiagaraEditApiScriptUsage::SystemSpawn || Usage == ENiagaraEditApiScriptUsage::SystemUpdate;
		const TArray<FNiagaraStackHandle> Candidates = bIsSystemUsage ? NiagaraEditApiStacksTestsPrivate::Stacks()->GetSystemStacks(System.Get()) : NiagaraEditApiStacksTestsPrivate::Stacks()->GetEmitterStacks(System.Get(), GetEmitterHandle());
		const FNiagaraStackHandle* Found = Candidates.FindByPredicate([Usage, &UsageId](const FNiagaraStackHandle& Candidate) { return UE::Niagara::EditApi::ToApiUsage(Candidate.GetUsage()) == Usage && Candidate.GetUsageId().Get(FGuid()) == UsageId; });
		TestNotNull(TEXT("The stack is listed"), Found);
		return Found != nullptr ? *Found : FNiagaraStackHandle();
	}

	TArray<UNiagaraNodeFunctionCall*> GetNodes(const FNiagaraEmitterHandle* EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId = FGuid())
	{
		TArray<UNiagaraNodeFunctionCall*> Nodes;
		if (UNiagaraNodeOutput* Output = FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterHandle != nullptr ? EmitterHandle->GetId() : FGuid(), Usage, UsageId))
		{
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Output, Nodes);
		}
		return Nodes;
	}

	TArray<FGuid> GetNodeIds(const FNiagaraEmitterHandle* EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId = FGuid())
	{
		TArray<FGuid> Ids;
		for (const UNiagaraNodeFunctionCall* Node : GetNodes(EmitterHandle, Usage, UsageId))
		{
			Ids.Add(Node->NodeGuid);
		}
		return Ids;
	}

	/** The ids get_modules lists, in its order. */
	TArray<FGuid> ReadModuleIds(const FNiagaraStackHandle& Stack)
	{
		TArray<FGuid> Ids;
		for (const FNiagaraApiModule& Module : NiagaraEditApiStacksTestsPrivate::Stacks()->GetModules(System.Get(), Stack))
		{
			Ids.Add(Module.Id.GetGuid());
		}
		return Ids;
	}

	UNiagaraNodeFunctionCall* FindNode(const FNiagaraApiModuleId& Id, ENiagaraScriptUsage Usage)
	{
		const TArray<UNiagaraNodeFunctionCall*> Nodes = GetNodes(&GetEmitterHandle(), Usage);
		UNiagaraNodeFunctionCall* const* Found = Nodes.FindByPredicate([&Id](const UNiagaraNodeFunctionCall* Node) { return Node->NodeGuid == Id.GetGuid(); });
		return Found != nullptr ? *Found : nullptr;
	}
END_DEFINE_SPEC(FNiagaraEditApiStacksSpec)

void FNiagaraEditApiStacksSpec::Define()
{
	using namespace NiagaraEditApiStacksTestsPrivate;

	BeforeEach([this]()
	{
		// Keep editor undo callbacks while isolating history from existing editor transactions.
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();

		UNiagaraEmitter* Template = LoadObject<UNiagaraEmitter>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
		BaseEmitter.Reset(Template != nullptr ? CastChecked<UNiagaraEmitter>(StaticDuplicateObject(Template, GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional)) : FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		// A module of the parent, so the system's emitter inherits it; only an inheritable emitter stays the copy's parent.
		BaseEmitter->bIsInheritable = true;
		// Only GPU emitters run simulation stages.
		BaseEmitter->GetLatestEmitterData()->SimTarget = ENiagaraSimTarget::GPUComputeSim;
		UNiagaraGraph* BaseGraph = CastChecked<UNiagaraScriptSource>(BaseEmitter->GetLatestEmitterData()->GraphSource)->NodeGraph;
		InheritedModuleId = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), "Emitter.InheritedValue") }, *BaseGraph->FindOutputNode(ENiagaraScriptUsage::EmitterSpawnScript), INDEX_NONE, { TEXT("0.0") })->NodeGuid;
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiStacksTests", "FixtureReady", "Stacks edit API fixture ready"));
	});

	AfterEach([this]()
	{
		System->KillAllActiveCompilations();
		// The shared merge cache must not retain keys for transient fixture emitters after teardown.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		BaseEmitter.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Reads the system's and an emitter's stacks with their modules in execution order", [this]()
	{
		const TArray<FNiagaraStackHandle> SystemStacks = Stacks()->GetSystemStacks(System.Get());
		if (TestEqual(TEXT("The system has two stacks"), SystemStacks.Num(), 2))
		{
			TestTrue(TEXT("System Spawn, then System Update"), SystemStacks[0] == FNiagaraStackHandle::SystemSpawn() && SystemStacks[1] == FNiagaraStackHandle::SystemUpdate());
			TestTrue(TEXT("With no emitter"), SystemStacks[1].IsSystemStack());
			TestTrue(TEXT("Its modules are the graph's, in order"), ReadModuleIds(SystemStacks[1]) == GetNodeIds(nullptr, ENiagaraScriptUsage::SystemUpdateScript));
		}

		UNiagaraSimulationStageBase* Stage = Api()->SimulationStages->AddSimulationStage(System.Get(), GetEmitterHandle(), UNiagaraSimulationStageGeneric::StaticClass());
		const TArray<FNiagaraStackHandle> EmitterStacks = Stacks()->GetEmitterStacks(System.Get(), GetEmitterHandle());
		TArray<ENiagaraEditApiScriptUsage> Usages;
		for (const FNiagaraStackHandle& Stack : EmitterStacks)
		{
			Usages.Add(UE::Niagara::EditApi::ToApiUsage(Stack.GetUsage()));
		}
		TestTrue(TEXT("Emitter, particle, then simulation stage stacks"), Usages == TArray<ENiagaraEditApiScriptUsage>({ ENiagaraEditApiScriptUsage::EmitterSpawn, ENiagaraEditApiScriptUsage::EmitterUpdate, ENiagaraEditApiScriptUsage::ParticleSpawn, ENiagaraEditApiScriptUsage::ParticleUpdate, ENiagaraEditApiScriptUsage::SimulationStage }));

		// The fountain's modules all come from its parent; this one is the emitter's own.
		UNiagaraScript* LocalScript = LoadScript(ScaleSpriteSizePath);
		if (LocalScript == nullptr || Stage == nullptr || EmitterStacks.Num() < 5)
		{
			AddError(TEXT("The fixture has Scale Sprite Size, a simulation stage and its stack"));
			return;
		}
		UNiagaraNodeFunctionCall* Local = UE::Niagara::AssetOperations::Private::FindScriptCall(*System, UE::Niagara::AssetOperations::AddModule(*System, FNiagaraStackHandle::ParticleUpdate(GetEmitterHandle()), *LocalScript, INDEX_NONE));
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		TestTrue(TEXT("The stage's stack carries its usage id"), EmitterStacks.Last().GetUsageId().Get(FGuid()) == Stage->Script->GetUsageId());
		TestTrue(TEXT("The first is the emitter's Emitter Spawn stack"), EmitterStacks[0] == FNiagaraStackHandle::EmitterSpawn(GetEmitterHandle()));
		const TArray<FNiagaraApiModule> Modules = Stacks()->GetModules(System.Get(), Update);
		const TArray<UNiagaraNodeFunctionCall*> Nodes = GetNodes(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript);
		if (TestEqual(TEXT("One record per module"), Modules.Num(), Nodes.Num()) && TestTrue(TEXT("The fountain updates particles"), Nodes.Num() > 0))
		{
			TestEqual(TEXT("A record knows its place"), Modules.Last().Index, Nodes.Num() - 1);
			TestTrue(TEXT("And its module"), Modules.Last().Id.GetGuid() == Nodes.Last()->NodeGuid && Modules.Last().Script == Nodes.Last()->FunctionScript);
			TestTrue(TEXT("A module runs until disabled"), Modules.Last().bEnabled);
			TestTrue(TEXT("The emitter's own module is not inherited"), Local != nullptr && Modules.Last().Id.GetGuid() == Local->NodeGuid && !Modules.Last().bInherited);
			TestTrue(TEXT("The parent's are"), Modules[0].bInherited);
			const FNiagaraApiModuleId SameId(Modules.Last().Id.GetGuid());
			TestTrue(TEXT("Ids compare by value, as Python compares them"), FNiagaraApiModuleId::StaticStruct()->CompareScriptStruct(&Modules.Last().Id, &SameId, PPF_None));
		}

		const TArray<FNiagaraApiModule> SpawnModules = Stacks()->GetModules(System.Get(), FindStack(ENiagaraEditApiScriptUsage::EmitterSpawn));
		const FNiagaraApiModule* Inherited = SpawnModules.FindByPredicate([this](const FNiagaraApiModule& Module) { return Module.Id.GetGuid() == InheritedModuleId; });
		if (TestNotNull(TEXT("The parent's module is listed"), Inherited))
		{
			TestTrue(TEXT("It is inherited"), Inherited->bInherited);
			TestTrue(TEXT("It sets parameters, calling no script"), Inherited->Script == nullptr);
		}
	});

	It("Refuses a null system, an emitter it cannot read, and a stack that is gone", [this]()
	{
		TestRaised(TEXT("A null system"), [this]() { Stacks()->GetSystemStacks(nullptr); }, TEXT("System is null"));
		TestRaised(TEXT("Another system's emitter"), [this]() { Stacks()->GetEmitterStacks(System.Get(), FNiagaraEmitterHandle(GetEmitterHandle().GetInstance())); }, FString::Printf(TEXT("it has '%s'"), *GetEmitterHandle().GetName().ToString()));
		const FNiagaraEmitterHandle Lightweight = Api()->Lightweight->AddLightweightEmitter(System.Get());
		TestRaised(TEXT("A lightweight emitter"), [this, &Lightweight]() { Stacks()->GetEmitterStacks(System.Get(), Lightweight); }, TEXT("is lightweight"));

		UNiagaraSimulationStageBase* Stage = Api()->SimulationStages->AddSimulationStage(System.Get(), GetEmitterHandle(), UNiagaraSimulationStageGeneric::StaticClass());
		const FNiagaraStackHandle StageStack = FindStack(ENiagaraEditApiScriptUsage::SimulationStage, Stage != nullptr ? Stage->Script->GetUsageId() : FGuid());
		Api()->SimulationStages->RemoveSimulationStage(Stage);
		TestRaised(TEXT("A removed stage's stack"), [this, &StageStack]() { Stacks()->GetModules(System.Get(), StageStack); }, TEXT("read its stacks again"));
		TestRaised(TEXT("A handle that names no stack"), [this]() { Stacks()->GetModules(System.Get(), FNiagaraStackHandle()); }, TEXT("names no stack"));
	});

	It("Adds a module asset at an index, sets up its inputs as the stack's add menu does, and undoes in one step", [this]()
	{
		UNiagaraScript* Script = LoadScript(ScaleSpriteSizePath);
		if (!TestNotNull(TEXT("Scale Sprite Size loads"), Script))
		{
			return;
		}
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const int32 NumModules = ReadModuleIds(Update).Num();
		FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(UE::Niagara::AssetOperations::OnModuleAdded());
		FNiagaraApiModule Module;
		TestNotRaised(TEXT("Adding at the top"), [this, &Module, &Update, Script]() { Module = Stacks()->AddModule(System.Get(), Update, Script, 0, FNiagaraApiScriptVersionId()); });
		TestEqual(TEXT("It is one undo step"), Transactions->GetQueueLength(), 1);
		TestEqual(TEXT("Adding notifies once, inside the transaction"), Added.CountInsideTransaction, 1);
		TestEqual(TEXT("The record is at the index asked"), Module.Index, 0);
		TestTrue(TEXT("And calls the script's exposed version"), Module.Script == Script && Module.ScriptVersion.GetGuid() == Script->GetExposedVersion().VersionGuid);
		const TArray<FGuid> Ids = GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript);
		TestTrue(TEXT("The stack runs it first"), Ids.Num() == NumModules + 1 && Ids[0] == Module.Id.GetGuid());
		UNiagaraNodeFunctionCall* Node = FindNode(Module.Id, ENiagaraScriptUsage::ParticleUpdateScript);
		TestTrue(TEXT("Its inputs are set up as the add menu sets them"), Node != nullptr && FNiagaraStackGraphUtilities::GetStackFunctionOverrideNode(*Node) != nullptr);

		UNiagaraNodeFunctionCall* NativeNode = UE::Niagara::AssetOperations::Private::FindScriptCall(*System, UE::Niagara::AssetOperations::AddModule(*System, FNiagaraStackHandle::ParticleUpdate(GetEmitterHandle()), *Script, INDEX_NONE));
		TestTrue(TEXT("The native add sets up its inputs the same way"), NativeNode != nullptr && FNiagaraStackGraphUtilities::GetStackFunctionOverrideNode(*NativeNode) != nullptr);
		TestTrue(TEXT("Undo the native add"), GEditor->UndoTransaction());

		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo removes the module and its inputs together"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Num(), NumModules);
		TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
		UNiagaraNodeFunctionCall* Redone = FindNode(Module.Id, ENiagaraScriptUsage::ParticleUpdateScript);
		TestTrue(TEXT("Redo brings both back"), Redone != nullptr && FNiagaraStackGraphUtilities::GetStackFunctionOverrideNode(*Redone) != nullptr);
		TestEqual(TEXT("And get_module reads it"), Stacks()->GetModule(System.Get(), FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate), Module.Id).Index, 0);
	});

	It("Leaves no view of the system behind when no editor is open", [this]()
	{
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		TestNotRaised(TEXT("Adding"), [this, &Update]() { Stacks()->AddModule(System.Get(), Update, LoadScript(ScaleSpriteSizePath), -1, FNiagaraApiScriptVersionId()); });
		TestFalse(TEXT("No view of the system remains"), TNiagaraViewModelManager<UNiagaraSystem, FNiagaraSystemViewModel>::GetExistingViewModelForObject(System.Get()).IsValid());
	});

	It("Sets up the inputs through an open editor, whose matching stack lists the module once and unrelated stacks stay", [this]()
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
		ON_SCOPE_EXIT
		{
			Model->Cleanup();
		};
		TArray<UNiagaraStackScriptItemGroup*> Groups;
		Model->GetEmitterHandleViewModelById(GetEmitterHandle().GetId())->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
		UNiagaraStackScriptItemGroup* const* UpdateGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleUpdateScript; });
		UNiagaraStackScriptItemGroup* const* SpawnGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleSpawnScript; });
		if (UpdateGroup == nullptr || SpawnGroup == nullptr)
		{
			AddError(TEXT("The open editor shows the particle spawn and update stacks"));
			return;
		}
		UNiagaraStackScriptItemGroup* OpenUpdate = *UpdateGroup;
		FNiagaraEditorTestUtilities::TScopedDelegateCounter SpawnRestructures((*SpawnGroup)->OnStructureChanged());

		FNiagaraApiModule Module;
		TestNotRaised(TEXT("Adding"), [this, &Module]() { Module = Stacks()->AddModule(System.Get(), FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate), LoadScript(ScaleSpriteSizePath), -1, FNiagaraApiScriptVersionId()); });
		TArray<UNiagaraStackModuleItem*> Items;
		OpenUpdate->GetUnfilteredChildrenOfType(Items);
		const int32 NumListed = Items.FilterByPredicate([&Module](const UNiagaraStackModuleItem* Item) { return Item->GetModuleNode().NodeGuid == Module.Id.GetGuid(); }).Num();
		TestEqual(TEXT("The open update stack lists it once when add_module returns"), NumListed, 1);
		UNiagaraNodeFunctionCall* Node = FindNode(Module.Id, ENiagaraScriptUsage::ParticleUpdateScript);
		TestTrue(TEXT("With its inputs set up"), Node != nullptr && FNiagaraStackGraphUtilities::GetStackFunctionOverrideNode(*Node) != nullptr);
		TestEqual(TEXT("The spawn stack, in the same graph, is not rebuilt"), SpawnRestructures.Count, 0);
		TestTrue(TEXT("The open editor's view is the one used"), TNiagaraViewModelManager<UNiagaraSystem, FNiagaraSystemViewModel>::GetExistingViewModelForObject(System.Get()) == Model.ToSharedPtr());
	});

	It("Calls the version asked for, and refuses one the script does not have", [this]()
	{
		UNiagaraScript* Script = LoadScript(ShapeLocationPath);
		const TArray<FNiagaraAssetVersion> Versions = Script != nullptr ? Script->GetAllAvailableVersions() : TArray<FNiagaraAssetVersion>();
		const FNiagaraAssetVersion* Other = Versions.FindByPredicate([Script](const FNiagaraAssetVersion& Version) { return Version.VersionGuid != Script->GetExposedVersion().VersionGuid; });
		if (!TestNotNull(TEXT("Shape Location has a version besides the exposed one"), Other))
		{
			return;
		}
		const FNiagaraStackHandle Spawn = FindStack(ENiagaraEditApiScriptUsage::ParticleSpawn);
		FNiagaraApiModule Module;
		TestNotRaised(TEXT("Adding another version"), [this, &Module, &Spawn, Script, Other]() { Module = Stacks()->AddModule(System.Get(), Spawn, Script, -1, FNiagaraApiScriptVersionId(Other->VersionGuid)); });
		UNiagaraNodeFunctionCall* Node = FindNode(Module.Id, ENiagaraScriptUsage::ParticleSpawnScript);
		TestTrue(TEXT("The module calls it"), Node != nullptr && Node->SelectedScriptVersion == Other->VersionGuid && Module.ScriptVersion.GetGuid() == Other->VersionGuid);

		const int32 QueueLength = Transactions->GetQueueLength();
		const FNiagaraStackHandle Current = FindStack(ENiagaraEditApiScriptUsage::ParticleSpawn);
		const int32 NumModules = ReadModuleIds(Current).Num();
		TestRaised(TEXT("A version the script does not have"), [this, &Current, Script]() { Stacks()->AddModule(System.Get(), Current, Script, -1, FNiagaraApiScriptVersionId(FGuid::NewGuid())); }, TEXT("has no version"));
		TestEqual(TEXT("Nothing was added"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript).Num(), NumModules);
		TestEqual(TEXT("Nor an undo step recorded"), Transactions->GetQueueLength(), QueueLength);
	});

	It("Lists a script's versions lowest first, marking the exposed one, for add_module to call", [this]()
	{
		UNiagaraScript* Script = LoadScript(ShapeLocationPath);
		if (!TestNotNull(TEXT("Shape Location loads"), Script))
		{
			return;
		}
		const TArray<FNiagaraApiScriptVersion> Versions = Stacks()->GetScriptVersions(Script);
		TestEqual(TEXT("Every version is listed"), Versions.Num(), Script->GetAllAvailableVersions().Num());
		TestTrue(TEXT("Lowest first"), Algo::IsSorted(Versions, [](const FNiagaraApiScriptVersion& A, const FNiagaraApiScriptVersion& B) { return A.MajorVersion < B.MajorVersion || (A.MajorVersion == B.MajorVersion && A.MinorVersion < B.MinorVersion); }));
		const TArray<FNiagaraApiScriptVersion> Exposed = Versions.FilterByPredicate([](const FNiagaraApiScriptVersion& Version) { return Version.bExposed; });
		TestTrue(TEXT("Exactly the exposed version is marked"), Exposed.Num() == 1 && Exposed[0].Id.GetGuid() == Script->GetExposedVersion().VersionGuid);
		const FNiagaraApiScriptVersion* Other = Versions.FindByPredicate([](const FNiagaraApiScriptVersion& Version) { return !Version.bExposed; });
		if (!TestNotNull(TEXT("Shape Location has a version besides the exposed one"), Other))
		{
			return;
		}
		const FVersionedNiagaraScriptData* OtherData = Script->GetScriptData(Other->Id.GetGuid());
		TestTrue(TEXT("Its numbers are the script's"), OtherData != nullptr && OtherData->Version.MajorVersion == Other->MajorVersion && OtherData->Version.MinorVersion == Other->MinorVersion);
		TestTrue(TEXT("Its menu visibility is the script's"), OtherData != nullptr && OtherData->Version.bIsVisibleInVersionSelector == Other->bVisibleInVersionSelector);
		FNiagaraApiModule Module;
		TestNotRaised(TEXT("Adding a listed version"), [this, &Module, Script, Other]() { Module = Stacks()->AddModule(System.Get(), FindStack(ENiagaraEditApiScriptUsage::ParticleSpawn), Script, -1, Other->Id); });
		TestTrue(TEXT("The module calls it"), Module.ScriptVersion == Other->Id);

		FNiagaraApiCodeModuleDefinition Definition;
		FNiagaraApiCodeModuleParameter& Output = Definition.Outputs.AddDefaulted_GetRef();
		Output.Variable = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")));
		Output.CodeName = TEXT("Mass");
		Definition.Code = TEXT("Mass = 1.0;");
		UNiagaraScript* Unversioned = Api()->CodeModules->CreateScratchModule(System.Get(), TEXT("Unversioned"), Definition);
		TestTrue(TEXT("A script without versions lists none"), Unversioned != nullptr && Stacks()->GetScriptVersions(Unversioned).IsEmpty());
		TestRaised(TEXT("A null script"), [this]() { Stacks()->GetScriptVersions(nullptr); }, TEXT("Script is null"));
	});

	It("Checks a simulation stage's writes against the version asked for, not the exposed one", [this]()
	{
		UNiagaraSimulationStageBase* Stage = Api()->SimulationStages->AddSimulationStage(System.Get(), GetEmitterHandle(), UNiagaraSimulationStageGeneric::StaticClass());
		FNiagaraApiCodeModuleDefinition Definition;
		FNiagaraApiCodeModuleParameter& Output = Definition.Outputs.AddDefaulted_GetRef();
		Output.Variable = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.Grid.Density")));
		Output.CodeName = TEXT("Density");
		Definition.Code = TEXT("Density = 1.0;");
		Definition.Usages = { ENiagaraEditApiScriptUsage::SimulationStage };
		UNiagaraScript* Module = nullptr;
		TestNotRaised(TEXT("Creating the module"), [this, &Module, &Definition]() { Module = Api()->CodeModules->CreateScratchModule(System.Get(), TEXT("VersionedWrite"), Definition); });
		if (Stage == nullptr || Module == nullptr)
		{
			AddError(TEXT("The fixture has a simulation stage and the code module"));
			return;
		}
		// The exposed version writes a grid's value, which a stage iterating over particles drops; version 2.0 writes the stack context, which any stage takes.
		Module->EnableVersioning();
		const FGuid GridVersion = Module->GetExposedVersion().VersionGuid;
		const FGuid ContextVersion = Module->AddNewVersion(2, 0);
		Module->ExposeVersion(ContextVersion);
		Definition.Outputs[0].Variable.Name = TEXT("StackContext.Density");
		TestNotRaised(TEXT("Writing the stack context in version 2.0"), [this, Module, &Definition]() { Api()->CodeModules->SetCodeModule(Module, Definition); });
		Module->ExposeVersion(GridVersion);

		const FNiagaraStackHandle StageStack = FindStack(ENiagaraEditApiScriptUsage::SimulationStage, Stage->Script->GetUsageId());
		TestRaised(TEXT("The exposed version"), [this, &StageStack, Module]() { Stacks()->AddModule(System.Get(), StageStack, Module, -1, FNiagaraApiScriptVersionId()); }, TEXT("does not iterate over a data interface"));
		FNiagaraApiModule Added;
		TestNotRaised(TEXT("Version 2.0"), [this, &Added, &StageStack, Module, &ContextVersion]() { Added = Stacks()->AddModule(System.Get(), StageStack, Module, -1, FNiagaraApiScriptVersionId(ContextVersion)); });
		TestTrue(TEXT("Which the module calls"), Added.ScriptVersion.GetGuid() == ContextVersion);
		Module->ExposeVersion(ContextVersion);
		TestRaised(TEXT("Version 1.0 asked for while 2.0 is exposed"), [this, &StageStack, Module, &GridVersion]() { Stacks()->AddModule(System.Get(), StageStack, Module, -1, FNiagaraApiScriptVersionId(GridVersion)); }, TEXT("does not iterate over a data interface"));
	});

	It("Refuses scripts and places the stack cannot take, changing nothing", [this]()
	{
		UNiagaraScript* Script = LoadScript(ScaleSpriteSizePath);
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const int32 NumModules = ReadModuleIds(Update).Num();
		TestRaised(TEXT("A null script"), [this, &Update]() { Stacks()->AddModule(System.Get(), Update, nullptr, -1, FNiagaraApiScriptVersionId()); }, TEXT("Script is null"));
		TestRaised(TEXT("A script that is not a module"), [this, &Update]() { Stacks()->AddModule(System.Get(), Update, System->GetSystemSpawnScript(), -1, FNiagaraApiScriptVersionId()); }, TEXT("is not a module script"));
		TestRaised(TEXT("A stack the module does not support"), [this, Script]() { Stacks()->AddModule(System.Get(), FindStack(ENiagaraEditApiScriptUsage::SystemSpawn), Script, -1, FNiagaraApiScriptVersionId()); }, TEXT("cannot be added to the"));
		TestRaised(TEXT("An index past the end"), [this, &Update, Script, NumModules]() { Stacks()->AddModule(System.Get(), Update, Script, NumModules + 1, FNiagaraApiScriptVersionId()); }, TEXT("is outside the stack"));
		TestRaised(TEXT("A handle that names no stack"), [this, Script]() { Stacks()->AddModule(System.Get(), FNiagaraStackHandle(), Script, -1, FNiagaraApiScriptVersionId()); }, TEXT("names no stack"));
		TestEqual(TEXT("Nothing was added"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Num(), NumModules);
		TestEqual(TEXT("Nor an undo step recorded"), Transactions->GetQueueLength(), 0);
	});

	It("Joins an outer transaction when told not to record its own", [this]()
	{
		UNiagaraScript* Script = LoadScript(ScaleSpriteSizePath);
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const int32 NumModules = ReadModuleIds(Update).Num();
		FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(UE::Niagara::AssetOperations::OnModuleAdded());
		{
			const FScopedTransaction Outer(NSLOCTEXT("NiagaraEditApiStacksTests", "Outer", "Outer edit"));
			TestNotRaised(TEXT("Adding without a transaction"), [this, &Update, Script]() { Stacks()->AddModule(System.Get(), Update, Script, -1, FNiagaraApiScriptVersionId(), false); });
		}
		TestEqual(TEXT("It is part of the outer transaction"), Transactions->GetQueueLength(), 1);
		TestEqual(TEXT("It notifies once, inside it"), Added.CountInsideTransaction, 1);
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undoing the outer edit removes it"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Num(), NumModules);
	});

	It("Adds a Set Parameters module writing typed entries at an index, and undoes in one step", [this]()
	{
		const FLinearColor Red(1.0f, 0.0f, 0.0f, 1.0f);
		TArray<FNiagaraApiAssignmentEntry> Entries;
		Entries.AddDefaulted_GetRef().Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color")));
		Entries[0].Value = FNiagaraApiLiteral(FNiagaraTypeDefinition::GetColorDef(), FNiagaraVariant(&Red, sizeof(Red)));
		const float Two = 2.0f;
		Entries.AddDefaulted_GetRef().Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")));
		Entries[1].Value = FNiagaraApiLiteral(FNiagaraTypeDefinition::GetFloatDef(), FNiagaraVariant(&Two, sizeof(Two)));

		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const int32 NumModules = ReadModuleIds(Update).Num();
		FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(UE::Niagara::AssetOperations::OnModuleAdded());
		FNiagaraApiModule Module;
		TestNotRaised(TEXT("Adding at the top"), [this, &Module, &Update, &Entries]() { Module = Stacks()->AddSetParameters(System.Get(), Update, Entries, 0); });
		TestEqual(TEXT("It is one undo step"), Transactions->GetQueueLength(), 1);
		TestEqual(TEXT("Adding notifies once, inside the transaction"), Added.CountInsideTransaction, 1);
		TestTrue(TEXT("The record is at the index asked, with no script"), Module.Index == 0 && Module.Script == nullptr);
		const TArray<FGuid> Ids = GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript);
		TestTrue(TEXT("The stack runs it first"), Ids.Num() == NumModules + 1 && Ids[0] == Module.Id.GetGuid());
		const UNiagaraNodeAssignment* Node = Cast<UNiagaraNodeAssignment>(FindNode(Module.Id, ENiagaraScriptUsage::ParticleUpdateScript));
		if (TestNotNull(TEXT("It is a Set Parameters module"), Node) && TestEqual(TEXT("Writing each entry"), Node->NumTargets(), 2))
		{
			TestTrue(TEXT("In the order given"), Node->GetAssignmentTarget(0).GetName() == FName("Particles.Color") && Node->GetAssignmentTarget(1).GetName() == FName("Particles.Mass"));
			TestTrue(TEXT("Holding the values given"), !Node->GetAssignmentDefaults()[0].IsEmpty() && FCString::Atof(*Node->GetAssignmentDefaults()[1]) == Two);
		}
		TestFalse(TEXT("No view of the system remains"), TNiagaraViewModelManager<UNiagaraSystem, FNiagaraSystemViewModel>::GetExistingViewModelForObject(System.Get()).IsValid());

		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo removes the module"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Num(), NumModules);
		TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
		TestEqual(TEXT("And get_module reads it again"), Stacks()->GetModule(System.Get(), FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate), Module.Id).Index, 0);
	});

	It("Adds a Set Parameters module holding a copy of a data interface literal", [this]()
	{
		TStrongObjectPtr<UNiagaraDataInterfaceCurve> Source(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage()));
		Source->Curve.AddKey(0.0f, 5.0f);
		const FNiagaraTypeDefinition CurveType(UNiagaraDataInterfaceCurve::StaticClass());
		TArray<FNiagaraApiAssignmentEntry> Entries;
		Entries.AddDefaulted_GetRef().Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(CurveType, TEXT("Emitter.StacksCurve")));
		Entries[0].Value = FNiagaraApiLiteral(CurveType, FNiagaraVariant(Source.Get()));
		auto HasCopy = [this, &Source]()
		{
			TArray<UNiagaraNodeInput*> Inputs;
			CastChecked<UNiagaraScriptSource>(GetEmitterHandle().GetEmitterData()->GraphSource)->NodeGraph->GetNodesOfClass<UNiagaraNodeInput>(Inputs);
			return Inputs.ContainsByPredicate([&Source](const UNiagaraNodeInput* Input) { const UNiagaraDataInterfaceCurve* Copy = Cast<UNiagaraDataInterfaceCurve>(Input->GetDataInterface()); return Copy != nullptr && Copy != Source.Get() && Copy->Curve == Source->Curve; });
		};
		TestFalse(TEXT("The emitter has no such curve yet"), HasCopy());
		TestNotRaised(TEXT("Adding"), [this, &Entries]() { Stacks()->AddSetParameters(System.Get(), FindStack(ENiagaraEditApiScriptUsage::EmitterUpdate), Entries, -1); });
		TestTrue(TEXT("The module's input holds a copy of the curve, after its inputs were set up"), HasCopy());
		TestEqual(TEXT("It is one undo step"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestFalse(TEXT("Undo removes the copy with the module"), HasCopy());
	});

	It("Refuses Set Parameters entries it cannot write, changing nothing", [this]()
	{
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const int32 NumModules = ReadModuleIds(Update).Num();
		const float One = 1.0f;
		FNiagaraApiAssignmentEntry Mass;
		Mass.Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")));
		Mass.Value = FNiagaraApiLiteral(FNiagaraTypeDefinition::GetFloatDef(), FNiagaraVariant(&One, sizeof(One)));
		FNiagaraApiAssignmentEntry FloatForColor = Mass;
		FloatForColor.Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color")));
		FNiagaraApiAssignmentEntry NoValue = Mass;
		NoValue.Value = FNiagaraApiLiteral();
		FNiagaraApiAssignmentEntry NoNamespace = Mass;
		NoNamespace.Target.Name = TEXT("Mass");

		TestRaised(TEXT("A null system"), [this, &Update, &Mass]() { Stacks()->AddSetParameters(nullptr, Update, { Mass }, -1); }, TEXT("System is null"));
		TestRaised(TEXT("No entries"), [this, &Update]() { Stacks()->AddSetParameters(System.Get(), Update, {}, -1); }, TEXT("at least one entry"));
		TestRaised(TEXT("A value of another type"), [this, &Update, &FloatForColor]() { Stacks()->AddSetParameters(System.Get(), Update, { FloatForColor }, -1); }, TEXT("exactly the type"));
		TestRaised(TEXT("An entry without a value"), [this, &Update, &Mass, &NoValue]() { Stacks()->AddSetParameters(System.Get(), Update, { Mass, NoValue }, -1); }, TEXT("entry 1"));
		TestRaised(TEXT("A parameter written twice"), [this, &Update, &Mass]() { Stacks()->AddSetParameters(System.Get(), Update, { Mass, Mass }, -1); }, TEXT("more than once"));
		TestRaised(TEXT("A parameter without a namespace"), [this, &Update, &NoNamespace]() { Stacks()->AddSetParameters(System.Get(), Update, { NoNamespace }, -1); }, TEXT("with its namespace"));
		TestRaised(TEXT("An index past the end"), [this, &Update, &Mass, NumModules]() { Stacks()->AddSetParameters(System.Get(), Update, { Mass }, NumModules + 1); }, TEXT("is outside the stack"));
		TestEqual(TEXT("Nothing was added"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Num(), NumModules);
		TestEqual(TEXT("Nor an undo step recorded"), Transactions->GetQueueLength(), 0);

		{
			const FScopedTransaction Outer(NSLOCTEXT("NiagaraEditApiStacksTests", "OuterSetParameters", "Outer edit"));
			TestNotRaised(TEXT("Adding without a transaction"), [this, &Update, &Mass]() { Stacks()->AddSetParameters(System.Get(), Update, { Mass }, -1, false); });
		}
		TestEqual(TEXT("Told not to record its own, it joins the outer transaction"), Transactions->GetQueueLength(), 1);
	});

	It("Adds and removes Set Parameters entries, each in one undo step, and lists them on the module", [this]()
	{
		const float One = 1.0f;
		const FLinearColor Red(1.0f, 0.0f, 0.0f, 1.0f);
		FNiagaraApiAssignmentEntry Mass;
		Mass.Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")));
		Mass.Value = FNiagaraApiLiteral(FNiagaraTypeDefinition::GetFloatDef(), FNiagaraVariant(&One, sizeof(One)));
		FNiagaraApiAssignmentEntry Color;
		Color.Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color")));
		Color.Value = FNiagaraApiLiteral(FNiagaraTypeDefinition::GetColorDef(), FNiagaraVariant(&Red, sizeof(Red)));
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		FNiagaraApiModule Module = Stacks()->AddSetParameters(System.Get(), Update, { Mass }, -1);
		TestTrue(TEXT("The record lists what the module writes"), Module.Targets.Num() == 1 && Module.Targets[0].Name == FName("Particles.Mass"));
		TestTrue(TEXT("A module calling a script writes no targets"), Stacks()->GetModules(System.Get(), Update)[0].Targets.IsEmpty());
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiStacksTests", "EntriesReady", "Set Parameters module added"));

		FNiagaraEditorTestUtilities::TScopedDelegateCounter EntryAdded(UE::Niagara::AssetOperations::OnSetParametersEntryAdded());
		TestNotRaised(TEXT("Adding an entry"), [this, &Module, &Update, &Color]() { Module = Stacks()->AddSetParametersEntry(System.Get(), Update, Module.Id, Color); });
		TestEqual(TEXT("It notifies open views once"), EntryAdded.Count, 1);
		TestTrue(TEXT("It is written after the others"), Module.Targets.Num() == 2 && Module.Targets[1].Name == FName("Particles.Color"));
		const UNiagaraNodeAssignment* Node = Cast<UNiagaraNodeAssignment>(FindNode(Module.Id, ENiagaraScriptUsage::ParticleUpdateScript));
		TestTrue(TEXT("Holding the value given"), Node != nullptr && Node->NumTargets() == 2 && !Node->GetAssignmentDefaults()[1].IsEmpty());
		TestEqual(TEXT("Adding is one undo step"), Transactions->GetQueueLength(), 1);

		TestNotRaised(TEXT("Removing an entry"), [this, &Module, &Update, &Mass]() { Module = Stacks()->RemoveSetParametersEntry(System.Get(), Update, Module.Id, Mass.Target); });
		TestTrue(TEXT("The others stay"), Module.Targets.Num() == 1 && Module.Targets[0].Name == FName("Particles.Color"));
		TestEqual(TEXT("Removing is one undo step"), Transactions->GetQueueLength(), 2);

		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo writes the removed entry again"), Stacks()->GetModule(System.Get(), Update, Module.Id).Targets.Num(), 2);
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("And then drops the added one"), Stacks()->GetModule(System.Get(), Update, Module.Id).Targets.Num(), 1);

		TestNotRaised(TEXT("Removing the last entry"), [this, &Module, &Update, &Mass]() { Module = Stacks()->RemoveSetParametersEntry(System.Get(), Update, Module.Id, Mass.Target); });
		TestTrue(TEXT("Leaves an empty module in the stack"), Module.Targets.IsEmpty() && GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Contains(Module.Id.GetGuid()));
	});

	It("Refuses Set Parameters entries it cannot add or remove, changing nothing", [this]()
	{
		const float One = 1.0f;
		FNiagaraApiAssignmentEntry Mass;
		Mass.Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")));
		Mass.Value = FNiagaraApiLiteral(FNiagaraTypeDefinition::GetFloatDef(), FNiagaraVariant(&One, sizeof(One)));
		FNiagaraApiAssignmentEntry FloatForColor = Mass;
		FloatForColor.Target = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color")));
		FNiagaraApiVariableDescriptor MassAsColor = Mass.Target;
		MassAsColor.Type = FloatForColor.Target.Type;
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const FNiagaraStackHandle Spawn = FindStack(ENiagaraEditApiScriptUsage::EmitterSpawn);
		const FNiagaraApiModule Module = Stacks()->AddSetParameters(System.Get(), Update, { Mass }, -1);
		const FNiagaraApiModuleId ScriptModule = Stacks()->GetModules(System.Get(), Update)[0].Id;
		const FNiagaraApiModuleId Inherited(InheritedModuleId);
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiStacksTests", "RefusalsReady", "Set Parameters module added"));

		TestRaised(TEXT("A parameter it writes already"), [this, &Update, &Module, &Mass]() { Stacks()->AddSetParametersEntry(System.Get(), Update, Module.Id, Mass); }, TEXT("already writes"));
		TestRaised(TEXT("A value of another type"), [this, &Update, &Module, &FloatForColor]() { Stacks()->AddSetParametersEntry(System.Get(), Update, Module.Id, FloatForColor); }, TEXT("exactly the type"));
		TestRaised(TEXT("A module calling a script"), [this, &Update, &ScriptModule, &FloatForColor]() { Stacks()->AddSetParametersEntry(System.Get(), Update, ScriptModule, FloatForColor); }, TEXT("calls a script"));
		TestRaised(TEXT("Adding to an inherited module"), [this, &Spawn, &Inherited, &Mass]() { Stacks()->AddSetParametersEntry(System.Get(), Spawn, Inherited, Mass); }, TEXT("comes from the emitter's parent"));
		TestRaised(TEXT("A target it does not write"), [this, &Update, &Module, &FloatForColor]() { Stacks()->RemoveSetParametersEntry(System.Get(), Update, Module.Id, FloatForColor.Target); }, TEXT("does not write"));
		TestRaised(TEXT("A target of another type"), [this, &Update, &Module, &MassAsColor]() { Stacks()->RemoveSetParametersEntry(System.Get(), Update, Module.Id, MassAsColor); }, TEXT("writes 'Particles.Mass' as a"));
		TestRaised(TEXT("Removing from an inherited module"), [this, &Spawn, &Inherited]() { Stacks()->RemoveSetParametersEntry(System.Get(), Spawn, Inherited, FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.InheritedValue")))); }, TEXT("comes from the emitter's parent"));
		TestEqual(TEXT("The module still writes only its entry"), Stacks()->GetModule(System.Get(), Update, Module.Id).Targets.Num(), 1);
		TestEqual(TEXT("Nor an undo step recorded"), Transactions->GetQueueLength(), 0);
	});

	It("Enables and disables a module in one undo step", [this]()
	{
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const TArray<FNiagaraApiModule> Modules = Stacks()->GetModules(System.Get(), Update);
		if (Modules.IsEmpty())
		{
			AddError(TEXT("The fixture's particle update stack has modules"));
			return;
		}
		const FNiagaraApiModuleId Id = Modules.Last().Id;
		FNiagaraEditorTestUtilities::TScopedDelegateCounter Changed(UE::Niagara::AssetOperations::OnModuleEnabledChanged());
		TestNotRaised(TEXT("Disabling"), [this, &Update, &Id]() { Stacks()->SetModuleEnabled(System.Get(), Update, Id, false); });
		TestTrue(TEXT("It reads back disabled"), !Stacks()->GetModule(System.Get(), Update, Id).bEnabled);
		TestEqual(TEXT("It notifies once, inside the transaction"), Changed.CountInsideTransaction, 1);
		TestEqual(TEXT("It is one undo step"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo enables it again"), Stacks()->GetModule(System.Get(), Update, Id).bEnabled);
	});

	It("Removes a module, and refuses an inherited one or one already gone", [this]()
	{
		UNiagaraScript* LocalScript = LoadScript(ScaleSpriteSizePath);
		if (LocalScript == nullptr)
		{
			AddError(TEXT("Scale Sprite Size loads"));
			return;
		}
		UNiagaraNodeFunctionCall* Local = UE::Niagara::AssetOperations::Private::FindScriptCall(*System, UE::Niagara::AssetOperations::AddModule(*System, FNiagaraStackHandle::ParticleUpdate(GetEmitterHandle()), *LocalScript, INDEX_NONE));
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiStacksTests", "LocalAdded", "Local module added"));
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const TArray<FNiagaraApiModule> Modules = Stacks()->GetModules(System.Get(), Update);
		if (Modules.IsEmpty())
		{
			AddError(TEXT("The particle update stack lists the emitter's own module"));
			return;
		}
		const FNiagaraApiModuleId Id = Modules.Last().Id;
		TestTrue(TEXT("The emitter's own module is last"), Local != nullptr && Id.GetGuid() == Local->NodeGuid);
		FNiagaraEditorTestUtilities::TScopedDelegateCounter Removed(UE::Niagara::AssetOperations::OnModuleRemoved());
		TestNotRaised(TEXT("Removing"), [this, &Update, &Id]() { Stacks()->RemoveModule(System.Get(), Update, Id); });
		TestFalse(TEXT("The stack no longer runs it"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Contains(Id.GetGuid()));
		TestEqual(TEXT("It notifies once, inside the transaction"), Removed.CountInsideTransaction, 1);
		TestEqual(TEXT("It is one undo step"), Transactions->GetQueueLength(), 1);
		TestRaised(TEXT("Reading a removed module"), [this, &Update, &Id]() { Stacks()->GetModule(System.Get(), Update, Id); }, TEXT("has no module"));
		TestRaised(TEXT("Removing it again"), [this, &Update, &Id]() { Stacks()->RemoveModule(System.Get(), Update, Id); }, TEXT("has no module"));

		const FNiagaraStackHandle Spawn = FindStack(ENiagaraEditApiScriptUsage::EmitterSpawn);
		TestRaised(TEXT("An inherited module"), [this, &Spawn]() { Stacks()->RemoveModule(System.Get(), Spawn, FNiagaraApiModuleId(InheritedModuleId)); }, TEXT("comes from the emitter's parent"));
		TestTrue(TEXT("The inherited module stays"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::EmitterSpawnScript).Contains(InheritedModuleId));
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo brings the removed module back"), GetNodeIds(&GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript).Contains(Id.GetGuid()));
	});
	It("Removing a Set Parameters module with no editor open clears what read its target, in the same undo step", [this]()
	{
		const FNiagaraVariable Color(FNiagaraTypeDefinition::GetColorDef(), FName("Particles.StacksRemovalColor"));
		const FVersionedNiagaraEmitter Instance = GetEmitterHandle().GetInstance();
		UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>(Instance.Emitter, NAME_None, RF_Transactional);
		Instance.Emitter->AddRenderer(Sprite, Instance.Version);
		UNiagaraGraph* Graph = CastChecked<UNiagaraScriptSource>(GetEmitterHandle().GetEmitterData()->GraphSource)->NodeGraph;
		UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ Color }, *Graph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript), INDEX_NONE, { FString() });
		if (!TestNotNull(TEXT("The Set Parameters module is added"), Write) || !TestTrue(TEXT("The sprite binds the colour"), UE::Niagara::AssetOperations::SetParameterBinding(*Sprite, Sprite->ColorBinding, Color, false)))
		{
			return;
		}
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiStacksTests", "ColourBound", "Colour bound"));
		const FNiagaraStackHandle Update = FindStack(ENiagaraEditApiScriptUsage::ParticleUpdate);
		const FNiagaraApiModuleId Id(Write->NodeGuid);
		TestNotRaised(TEXT("Removing"), [this, &Update, &Id]() { Stacks()->RemoveModule(System.Get(), Update, Id); });
		TestTrue(TEXT("The binding is reset"), UE::Niagara::AssetOperations::IsParameterBindingAtDefault(*Sprite, Sprite->ColorBinding));
		TestFalse(TEXT("No view of the system was needed"), TNiagaraViewModelManager<UNiagaraSystem, FNiagaraSystemViewModel>::GetExistingViewModelForObject(System.Get()).IsValid());
		TestEqual(TEXT("It is one undo step"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the binding"), Sprite->ColorBinding.GetParamMapBindableVariable().GetName(), Color.GetName());
	});
}

#endif
