// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"
#include "AssetOperations/NiagaraHandleConversions.h"
#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "AssetOperations/NiagaraScratchPadAssetOperations.h"
#include "Editor.h"
#include "Misc/ScopeExit.h"
#include "NiagaraAssetOperationsTestUtilities.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeCustomUsl.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptFactoryNew.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraCodeModuleAssetOperationsTests
{

using UE::Niagara::AssetOperations::FCodeModuleDefinition;
using UE::Niagara::AssetOperations::FCodeModuleParameter;

int32 UsageBit(ENiagaraScriptUsage Usage)
{
	return 1 << static_cast<int32>(Usage);
}

/** Sets the sprite size from a Module input, which a particle update or spawn stack calls. */
FCodeModuleDefinition MakeSizeDefinition(float Size, FName InputName = TEXT("Module.Size"))
{
	FCodeModuleDefinition Definition;
	FNiagaraVariable Input(FNiagaraTypeDefinition::GetFloatDef(), InputName);
	Input.SetValue(Size);
	Definition.Inputs.Add({ Input, TEXT("Size") });
	Definition.Outputs.Add({ FNiagaraVariable(FNiagaraTypeDefinition::GetVec2Def(), TEXT("Particles.SpriteSize")), NAME_None });
	Definition.Code = TEXT("SpriteSize = float2(Size, Size);");
	Definition.ModuleUsageBitmask = UsageBit(ENiagaraScriptUsage::ParticleSpawnScript) | UsageBit(ENiagaraScriptUsage::ParticleUpdateScript);
	return Definition;
}

/** Writes an array element and has no outputs, as code that only writes a data interface, such as a grid, does. */
FCodeModuleDefinition MakeWriteOnlyDefinition()
{
	FCodeModuleDefinition Definition;
	Definition.Inputs.Add({ FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.Scale")), TEXT("Scale") });
	Definition.Inputs.Add({ FNiagaraVariable(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat::StaticClass()), TEXT("Module.Values")), TEXT("Values") });
	Definition.Code = TEXT("Values.SetArrayElem(false, 0, Scale);");
	Definition.ModuleUsageBitmask = UsageBit(ENiagaraScriptUsage::ParticleUpdateScript);
	return Definition;
}

float GetDefault(const UNiagaraScript& Script)
{
	FCodeModuleDefinition Definition;
	return UE::Niagara::AssetOperations::GetCodeModuleDefinition(Script, Definition) && Definition.Inputs.Num() > 0 && Definition.Inputs[0].Variable.IsDataAllocated() ? Definition.Inputs[0].Variable.GetValue<float>() : -1.0f;
}

FString GetCode(const UNiagaraScript& Script)
{
	FCodeModuleDefinition Definition;
	return UE::Niagara::AssetOperations::GetCodeModuleDefinition(Script, Definition) ? Definition.Code : FString();
}

}

BEGIN_DEFINE_SPEC(FNiagaraCodeModuleAssetOperationsSpec, "Niagara.Editor.AssetOperations.CodeModules", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
	TStrongObjectPtr<UNiagaraSystem> System;
	FGuid EmitterId;

	UNiagaraScript* CreateSizeModule(float Size, FName Name = TEXT("SetSize"))
	{
		TArray<FText> Errors;
		UNiagaraScript* Module = UE::Niagara::AssetOperations::CreateScratchCodeModule(*System, Name, NiagaraCodeModuleAssetOperationsTests::MakeSizeDefinition(Size), Errors);
		TestNotNull(TEXT("The size module is created"), Module);
		return Module;
	}

	UNiagaraNodeOutput* UpdateOutput() const
	{
		return FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterId, ENiagaraScriptUsage::ParticleUpdateScript);
	}

	TArray<UNiagaraNodeFunctionCall*> UpdateModules() const
	{
		TArray<UNiagaraNodeFunctionCall*> Modules;
		if (UNiagaraNodeOutput* Output = UpdateOutput())
		{
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Output, Modules);
		}
		return Modules;
	}

	UNiagaraScript* UpdateScript() const
	{
		return FNiagaraEditorUtilities::GetScriptFromSystem(*System, EmitterId, ENiagaraScriptUsage::ParticleUpdateScript, FGuid());
	}

	/** The value a placed call holds for its Size input, as the stack keeps it in the scripts compiling the stack. */
	FNiagaraVariable PlacedSize(const UNiagaraNodeFunctionCall& Caller, const FString& UniqueEmitterName) const
	{
		const FNiagaraParameterHandle Handle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(TEXT("Module.Size")), &Caller);
		return FNiagaraStackGraphUtilities::CreateRapidIterationParameter(UniqueEmitterName, ENiagaraScriptUsage::ParticleUpdateScript, Handle.GetParameterHandleString(), FNiagaraTypeDefinition::GetFloatDef());
	}

	static float GetFloat(const UNiagaraScript& Script, const FNiagaraVariable& Value)
	{
		const uint8* Data = Script.RapidIterationParameters.GetParameterData(Value);
		return Data != nullptr ? *reinterpret_cast<const float*>(Data) : -1.0f;
	}

	static void SetFloat(UNiagaraScript& Script, const FNiagaraVariable& Value, float Float)
	{
		Script.RapidIterationParameters.SetParameterData(reinterpret_cast<const uint8*>(&Float), Value, true);
	}
END_DEFINE_SPEC(FNiagaraCodeModuleAssetOperationsSpec)

void FNiagaraCodeModuleAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;
	using namespace NiagaraCodeModuleAssetOperationsTests;

	BeforeEach([this]()
	{
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterId));
		// Load fixups would otherwise run inside the first tested transaction.
		System->EnsureFullyLoaded();
		Transactions->Reset();
	});

	AfterEach([this]()
	{
		System->KillAllActiveCompilations();
		// The shared merge cache must not retain keys for transient fixture emitters after teardown.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		Transactions.Reset();
	});

	It("Creates a scratch code module in one transaction, which undo removes and redo restores", [this]()
	{
		UNiagaraScript* Module = CreateSizeModule(37.0f);
		if (!TestNotNull(TEXT("The module"), Module))
		{
			return;
		}
		TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("The system lists it"), System->ScratchPadScripts.Contains(Module));
		TestEqual(TEXT("It is named as asked"), Module->GetFName(), FName(TEXT("SetSize")));
		FCodeModuleDefinition ReadBack;
		if (TestTrue(TEXT("It reads back as a code module"), GetCodeModuleDefinition(*Module, ReadBack)))
		{
			TestEqual(TEXT("The code reads back"), ReadBack.Code, MakeSizeDefinition(37.0f).Code);
			TestEqual(TEXT("The default reads back"), GetDefault(*Module), 37.0f);
			TestEqual(TEXT("The usages read back"), ReadBack.ModuleUsageBitmask, MakeSizeDefinition(37.0f).ModuleUsageBitmask);
		}

		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestFalse(TEXT("Undo removes it"), System->ScratchPadScripts.Contains(Module));
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestTrue(TEXT("Redo restores it"), System->ScratchPadScripts.Contains(Module));
		TestEqual(TEXT("With its code"), GetCode(*Module), MakeSizeDefinition(37.0f).Code);
	});

	It("Refuses names, scripts and definitions before writing anything", [this]()
	{
		UNiagaraScript* Module = CreateSizeModule(500.0f);
		if (Module == nullptr)
		{
			return;
		}
		// Fixtures record transactions of their own as they are built, so they are built before the baseline.
		UNiagaraScript* Loose = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
		TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter()));
		Transactions->Reset();
		const int32 NumScratchPads = System->ScratchPadScripts.Num();
		auto TestRefusedCreate = [this, NumScratchPads](const TCHAR* What, FName Name, const FCodeModuleDefinition& Definition)
		{
			TArray<FText> Errors;
			TestNull(FString::Printf(TEXT("%s is refused"), What), CreateScratchCodeModule(*System, Name, Definition, Errors));
			TestTrue(FString::Printf(TEXT("%s says why"), What), Errors.Num() > 0);
			TestEqual(FString::Printf(TEXT("%s adds nothing"), What), System->ScratchPadScripts.Num(), NumScratchPads);
			TestEqual(FString::Printf(TEXT("%s records no transaction"), What), Transactions->GetQueueLength(), 0);
		};
		TestRefusedCreate(TEXT("A name that is not an identifier"), TEXT("Set Size"), MakeSizeDefinition(1.0f));
		TestRefusedCreate(TEXT("A name a scratch pad has"), TEXT("SetSize"), MakeSizeDefinition(1.0f));
		TestRefusedCreate(TEXT("The name of the system's own script"), System->GetSystemSpawnScript()->GetFName(), MakeSizeDefinition(1.0f));

		FCodeModuleDefinition BadCode = MakeSizeDefinition(1.0f);
		BadCode.Code = TEXT("SpriteSize = float2(Size, Missing);");
		TestRefusedCreate(TEXT("Code that does not compile"), TEXT("Broken"), BadCode);
		FCodeModuleDefinition ReadOnlyOutput = MakeSizeDefinition(1.0f);
		ReadOnlyOutput.Outputs[0].Variable.SetName(TEXT("User.SpriteSize"));
		TestRefusedCreate(TEXT("An output a module cannot write"), TEXT("Broken"), ReadOnlyOutput);
		FCodeModuleDefinition EngineManaged = MakeSizeDefinition(1.0f);
		EngineManaged.Outputs.Add({ FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.UniqueID")), TEXT("OutId") });
		EngineManaged.Code = TEXT("SpriteSize = float2(Size, Size); OutId = 1;");
		TestRefusedCreate(TEXT("An attribute the engine manages"), TEXT("Broken"), EngineManaged);
		FCodeModuleDefinition WrongStack = MakeSizeDefinition(1.0f);
		WrongStack.ModuleUsageBitmask |= UsageBit(ENiagaraScriptUsage::SystemUpdateScript);
		TestRefusedCreate(TEXT("A particle output from a module listing a system stack"), TEXT("Broken"), WrongStack);
		FCodeModuleDefinition NoStack = MakeSizeDefinition(1.0f);
		NoStack.ModuleUsageBitmask = 0;
		TestRefusedCreate(TEXT("A module listing no stack"), TEXT("Broken"), NoStack);

		auto TestRefusedSet = [this, Module](const TCHAR* What, UNiagaraScript& Script, const FCodeModuleDefinition& Definition)
		{
			TArray<FText> Errors;
			TestFalse(FString::Printf(TEXT("%s is refused"), What), SetCodeModule(Script, Definition, Errors));
			TestTrue(FString::Printf(TEXT("%s says why"), What), Errors.Num() > 0);
			TestEqual(FString::Printf(TEXT("%s leaves the module"), What), GetCode(*Module), MakeSizeDefinition(500.0f).Code);
			TestEqual(FString::Printf(TEXT("%s records no transaction"), What), Transactions->GetQueueLength(), 0);
		};
		TestRefusedSet(TEXT("Setting code that does not compile"), *Module, BadCode);
		TestRefusedSet(TEXT("Setting a script that is not a module"), *System->GetSystemSpawnScript(), MakeSizeDefinition(1.0f));
		TestRefusedSet(TEXT("Setting a module that is neither a scratch pad nor an asset"), *Loose, MakeSizeDefinition(1.0f));

		TArray<FText> Errors;
		TestFalse(TEXT("Removing another system's scratch pad is refused"), RemoveScratchModule(*OtherSystem, *Module, Errors));
		TestTrue(TEXT("Saying why"), Errors.Num() > 0);
		TestTrue(TEXT("Leaving it listed"), System->ScratchPadScripts.Contains(Module));
		TestEqual(TEXT("Recording no transaction"), Transactions->GetQueueLength(), 0);
		OtherSystem->KillAllActiveCompilations();
	});

	It("Setting a definition rebuilds the module in place for the calls to it, in one transaction", [this]()
	{
		UNiagaraScript* Module = CreateSizeModule(500.0f);
		UNiagaraNodeFunctionCall* Caller = Module != nullptr ? NiagaraAssetOperationsTests::NodeOf(*System, AddModule(*System, NiagaraAssetOperationsTests::StackOf(System->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Module, INDEX_NONE)) : nullptr;
		if (!TestNotNull(TEXT("The module is placed"), Caller))
		{
			return;
		}
		Transactions->Reset();

		FCodeModuleDefinition Replacement = MakeSizeDefinition(300.0f, TEXT("Module.Width"));
		Replacement.Code = TEXT("SpriteSize = float2(Size, Size) * 3.0;");
		TArray<FText> Errors;
		TestTrue(TEXT("Setting succeeds"), SetCodeModule(*Module, Replacement, Errors));
		TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("The call still calls the script"), Caller->FunctionScript == Module);
		TestEqual(TEXT("The new code reads back"), GetCode(*Module), Replacement.Code);
		TestEqual(TEXT("The new default reads back"), GetDefault(*Module), 300.0f);

		// A kept input given no default is reset rather than keeping the one it had.
		FCodeModuleDefinition NoDefault = Replacement;
		NoDefault.Inputs[0].Variable = FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.Width"));
		TestTrue(TEXT("Setting without a default succeeds"), SetCodeModule(*Module, NoDefault, Errors));
		TestEqual(TEXT("The kept input's default is zero"), GetDefault(*Module), 0.0f);

		TestTrue(TEXT("Undo the reset"), Transactions->Undo());
		TestTrue(TEXT("Undo the replacement"), Transactions->Undo());
		TestEqual(TEXT("Undo restores the old code"), GetCode(*Module), MakeSizeDefinition(500.0f).Code);
		TestEqual(TEXT("And the old default"), GetDefault(*Module), 500.0f);
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestEqual(TEXT("Redo restores the new code"), GetCode(*Module), Replacement.Code);
	});

	It("A changed default reaches placed values still at the old one, and keeps values changed in the stack", [this]()
	{
		UNiagaraScript* Module = CreateSizeModule(500.0f);
		UNiagaraNodeFunctionCall* Untouched = Module != nullptr ? NiagaraAssetOperationsTests::NodeOf(*System, AddModule(*System, NiagaraAssetOperationsTests::StackOf(System->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Module, INDEX_NONE)) : nullptr;
		UNiagaraNodeFunctionCall* Changed = Module != nullptr ? NiagaraAssetOperationsTests::NodeOf(*System, AddModule(*System, NiagaraAssetOperationsTests::StackOf(System->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Module, INDEX_NONE)) : nullptr;
		UNiagaraScript* Update = UpdateScript();
		if (!TestNotNull(TEXT("The module"), Module) || !TestNotNull(TEXT("The first call is placed"), Untouched) || !TestNotNull(TEXT("The second call is placed"), Changed) || !TestNotNull(TEXT("The update script"), Update))
		{
			return;
		}
		// Held as the stack holds them: one still at the default, one changed in the stack.
		const FString EmitterName = System->GetEmitterHandles()[0].GetInstance().Emitter->GetUniqueEmitterName();
		const FNiagaraVariable UntouchedValue = PlacedSize(*Untouched, EmitterName);
		const FNiagaraVariable ChangedValue = PlacedSize(*Changed, EmitterName);
		SetFloat(*Update, UntouchedValue, 500.0f);
		SetFloat(*Update, ChangedValue, 123.0f);
		Transactions->Reset();

		TArray<FText> Errors;
		TestTrue(TEXT("Changing the default succeeds"), SetCodeModule(*Module, MakeSizeDefinition(200.0f), Errors));
		TestEqual(TEXT("The value still at the old default takes the new one"), GetFloat(*Update, UntouchedValue), 200.0f);
		TestEqual(TEXT("The value changed in the stack is kept"), GetFloat(*Update, ChangedValue), 123.0f);
		TestEqual(TEXT("In the same transaction"), Transactions->GetQueueLength(), 1);

		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestEqual(TEXT("Undo restores the old default in the stack"), GetFloat(*Update, UntouchedValue), 500.0f);
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestEqual(TEXT("Redo applies the new default again"), GetFloat(*Update, UntouchedValue), 200.0f);
	});

	It("A module asset's changed default reaches an emitter asset's stack, which has no system", [this]()
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraCodeModuleOperationsTest_%s"), *FGuid::NewGuid().ToString()));
		TStrongObjectPtr<UNiagaraScript> Asset(NewObject<UNiagaraScript>(Package, TEXT("SizeAsset"), RF_Public | RF_Standalone | RF_Transactional));
		Asset->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptFactoryNew::InitializeScript(Asset.Get());
		TArray<FText> Errors;
		TestTrue(TEXT("Setting the asset's definition succeeds"), SetCodeModule(*Asset, MakeSizeDefinition(500.0f), Errors));

		TStrongObjectPtr<UNiagaraEmitter> EmitterAsset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		UNiagaraScript* EmitterUpdate = EmitterAsset->GetLatestEmitterData()->UpdateScriptProps.Script;
		UNiagaraNodeOutput* EmitterOutput = EmitterUpdate != nullptr ? FNiagaraEditorUtilities::GetScriptOutputNode(*EmitterUpdate) : nullptr;
		UNiagaraNodeFunctionCall* Caller = EmitterOutput != nullptr ? FNiagaraEditorTestUtilities::AddTestModule(*EmitterOutput, *Asset) : nullptr;
		if (TestNotNull(TEXT("The asset is in the emitter asset's stack"), Caller))
		{
			const FNiagaraVariable Value = PlacedSize(*Caller, EmitterAsset->GetUniqueEmitterName());
			SetFloat(*EmitterUpdate, Value, 500.0f);
			TestTrue(TEXT("Changing the default succeeds"), SetCodeModule(*Asset, MakeSizeDefinition(200.0f), Errors));
			TestEqual(TEXT("The emitter asset's value takes the new default"), GetFloat(*EmitterUpdate, Value), 200.0f);
		}
		Asset->ClearFlags(RF_Public | RF_Standalone);
		Asset->MarkAsGarbage();
	});

	It("Removing a scratch module removes the calls to it from the stacks through RemoveModule, in one transaction", [this]()
	{
		UNiagaraScript* Module = CreateSizeModule(500.0f);
		const int32 NumModules = UpdateModules().Num();
		const bool bPlaced = Module != nullptr && NiagaraAssetOperationsTests::NodeOf(*System, AddModule(*System, NiagaraAssetOperationsTests::StackOf(System->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Module, INDEX_NONE)) != nullptr
			&& NiagaraAssetOperationsTests::NodeOf(*System, AddModule(*System, NiagaraAssetOperationsTests::StackOf(System->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleSpawnScript, FGuid()), *Module, INDEX_NONE)) != nullptr;
		if (!TestNotNull(TEXT("The module"), Module) || !TestTrue(TEXT("The module is placed in two stacks"), bPlaced))
		{
			return;
		}
		Transactions->Reset();

		FNiagaraEditorTestUtilities::TScopedDelegateCounter Removals(OnModuleRemoved());
		TArray<FText> Errors;
		TestTrue(TEXT("Removing succeeds"), RemoveScratchModule(*System, *Module, Errors));
		TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1);
		TestFalse(TEXT("The system no longer lists it"), System->ScratchPadScripts.Contains(Module));
		TestEqual(TEXT("The update stack is as it was"), UpdateModules().Num(), NumModules);
		TestEqual(TEXT("Each call's removal is published"), Removals.Count, 2);
		TestEqual(TEXT("Inside the transaction"), Removals.CountInsideTransaction, 2);

		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestTrue(TEXT("Undo lists it again"), System->ScratchPadScripts.Contains(Module));
		TestTrue(TEXT("And restores the call"), UpdateModules().Num() == NumModules + 1 && UpdateModules().Last()->FunctionScript == Module);
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestFalse(TEXT("Redo removes it again"), System->ScratchPadScripts.Contains(Module));
		TestEqual(TEXT("And its call"), UpdateModules().Num(), NumModules);

		// Its name is free again, though the removed script keeps it for undo.
		UNiagaraScript* Recreated = CreateSizeModule(1.0f);
		TestTrue(TEXT("A new module takes its name"), Recreated != nullptr && Recreated->GetFName() == FName(TEXT("SetSize")));
	});

	It("Creating, setting and removing each notify once inside their transaction, and an open system editor's scratch pads follow them", [this]()
	{
		auto OpenEditor = [](UNiagaraSystem& OpenSystem)
		{
			FNiagaraSystemViewModelOptions Options;
			Options.bCanAutoCompile = false;
			Options.bCanSimulate = false;
			Options.bCompileForEdit = false;
			Options.MessageLogGuid = FGuid::NewGuid();
			TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
			Model->Initialize(OpenSystem, Options);
			return Model;
		};
		TSharedRef<FNiagaraSystemViewModel> Model = OpenEditor(*System);
		FGuid OtherEmitterId;
		TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(OtherEmitterId));
		TSharedRef<FNiagaraSystemViewModel> OtherModel = OpenEditor(*OtherSystem);
		bool bModelCleanedUp = false;
		ON_SCOPE_EXIT
		{
			if (!bModelCleanedUp)
			{
				Model->Cleanup();
			}
			OtherModel->Cleanup();
			OtherSystem->KillAllActiveCompilations();
		};
		UNiagaraScratchPadViewModel* Panel = Model->GetScriptScratchPadViewModel();
		FNiagaraEditorTestUtilities::TScopedDelegateCounter ListChanges(OnScratchPadListChanged());
		FNiagaraEditorTestUtilities::TScopedDelegateCounter Changes(OnScratchPadChanged());
		FNiagaraEditorTestUtilities::TScopedDelegateCounter OtherPanelChanges(OtherModel->GetScriptScratchPadViewModel()->OnScriptViewModelsChanged());

		UNiagaraScript* Module = CreateSizeModule(37.0f);
		if (!TestNotNull(TEXT("The module"), Module))
		{
			return;
		}
		TestEqual(TEXT("Creating notifies once"), ListChanges.Count, 1);
		TestEqual(TEXT("Inside its transaction"), ListChanges.CountInsideTransaction, 1);
		TestTrue(TEXT("For the system"), ListChanges.LastArguments.IsSet() && ListChanges.LastArguments->Get<0>() == System.Get());
		const TSharedPtr<FNiagaraScratchPadScriptViewModel> Open = Panel->GetViewModelForScript(Module);
		TestTrue(TEXT("The open editor lists it"), Open.IsValid());
		TestEqual(TEXT("With its finished definition"), Open.IsValid() ? GetDefault(*Open->GetEditScript().Script) : -1.0f, 37.0f);

		TArray<FText> Errors;
		TestTrue(TEXT("Setting succeeds"), SetCodeModule(*Module, MakeSizeDefinition(12.0f), Errors));
		TestEqual(TEXT("Setting notifies once"), Changes.Count, 1);
		TestEqual(TEXT("Inside its transaction"), Changes.CountInsideTransaction, 1);
		TestTrue(TEXT("For the module"), Changes.LastArguments.IsSet() && Changes.LastArguments->Get<0>() == Module);
		TestEqual(TEXT("Without changing the list"), ListChanges.Count, 1);
		const TSharedPtr<FNiagaraScratchPadScriptViewModel> Rebuilt = Panel->GetViewModelForScript(Module);
		TestTrue(TEXT("The open editor rebuilds its copy"), Rebuilt.IsValid() && Rebuilt != Open);
		TestEqual(TEXT("From the new definition"), Rebuilt.IsValid() ? GetDefault(*Rebuilt->GetEditScript().Script) : -1.0f, 12.0f);

		TestTrue(TEXT("Removing succeeds"), RemoveScratchModule(*System, *Module, Errors));
		TestEqual(TEXT("Removing notifies once"), ListChanges.Count, 2);
		TestEqual(TEXT("Inside its transaction"), ListChanges.CountInsideTransaction, 2);
		TestFalse(TEXT("The open editor no longer lists it"), Panel->GetViewModelForScript(Module).IsValid());

		Errors.Reset();
		TestFalse(TEXT("Removing it again is refused"), RemoveScratchModule(*System, *Module, Errors));
		TestFalse(TEXT("Setting a script that is not a module is refused"), SetCodeModule(*System->GetSystemSpawnScript(), MakeSizeDefinition(1.0f), Errors));
		TestEqual(TEXT("Refusals notify nothing"), ListChanges.Count + Changes.Count, 3);
		TestEqual(TEXT("Another system's open editor is untouched"), OtherPanelChanges.Count, 0);

		Model->Cleanup();
		bModelCleanedUp = true;
		TestFalse(TEXT("A closed editor's scratch pads unbind from list changes"), OnScratchPadListChanged().IsBoundToObject(Panel));
		TestFalse(TEXT("And from scratch pad changes"), OnScratchPadChanged().IsBoundToObject(Panel));
	});

	for (bool bShouldTransact : { true, false })
	{
		It(bShouldTransact ? "Creating, setting and removing join an outer transaction" : "Opted out operations record in an outer transaction", [this, bShouldTransact]()
		{
			const int32 NumScratchPads = System->ScratchPadScripts.Num();
			FNiagaraEditorTestUtilities::TScopedDelegateCounter ListChanges(OnScratchPadListChanged());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Changes(OnScratchPadChanged());
			{
				const FScopedTransaction Outer(NSLOCTEXT("NiagaraCodeModuleAssetOperationsTests", "Outer", "Author a code module"));
				TArray<FText> Errors;
				UNiagaraScript* Module = CreateScratchCodeModule(*System, TEXT("SetSize"), MakeSizeDefinition(1.0f), Errors, bShouldTransact);
				TestNotNull(TEXT("Creating succeeds"), Module);
				TestTrue(TEXT("Placing succeeds"), Module != nullptr && NiagaraAssetOperationsTests::NodeOf(*System, AddModule(*System, NiagaraAssetOperationsTests::StackOf(System->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Module, INDEX_NONE, FAddModuleOptions(), bShouldTransact)) != nullptr);
				TestTrue(TEXT("Setting succeeds"), Module != nullptr && SetCodeModule(*Module, MakeSizeDefinition(2.0f), Errors, bShouldTransact));
				TestTrue(TEXT("Removing succeeds"), Module != nullptr && RemoveScratchModule(*System, *Module, Errors, bShouldTransact));
			}
			if (TestEqual(TEXT("All of it is the outer transaction"), Transactions->GetQueueLength(), 1))
			{
				TestEqual(TEXT("Which is the caller's"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Author a code module")));
			}
			TestEqual(TEXT("Creating and removing notify inside it"), ListChanges.CountInsideTransaction, 2);
			TestEqual(TEXT("Setting notifies inside it"), Changes.CountInsideTransaction, 1);
			TestTrue(TEXT("Undo"), Transactions->Undo());
			TestEqual(TEXT("Undo leaves the system as it was"), System->ScratchPadScripts.Num(), NumScratchPads);
			TestTrue(TEXT("Redo"), Transactions->Redo());
			TestEqual(TEXT("Redo ends with the module removed"), System->ScratchPadScripts.Num(), NumScratchPads);
		});
	}

	It("Passes the parameter map through the code, so code with no outputs is compiled", [this]()
	{
		TArray<FText> Errors;
		UNiagaraScript* Module = CreateScratchCodeModule(*System, TEXT("WriteOnly"), MakeWriteOnlyDefinition(), Errors);
		UNiagaraNodeFunctionCall* Caller = Module != nullptr ? NiagaraAssetOperationsTests::NodeOf(*System, AddModule(*System, NiagaraAssetOperationsTests::StackOf(System->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Module, INDEX_NONE)) : nullptr;
		UNiagaraScriptSource* Source = Module != nullptr ? Cast<UNiagaraScriptSource>(Module->GetLatestSource()) : nullptr;
		if (!TestNotNull(TEXT("The module is placed"), Caller) || !TestNotNull(TEXT("The module's graph"), Source))
		{
			return;
		}
		TArray<UNiagaraNodeCustomUsl*> CodeNodes;
		TArray<UNiagaraNodeParameterMapSet*> SetNodes;
		Source->NodeGraph->GetNodesOfClass(CodeNodes);
		Source->NodeGraph->GetNodesOfClass(SetNodes);
		if (TestEqual(TEXT("One code node"), CodeNodes.Num(), 1) && TestEqual(TEXT("One map set"), SetNodes.Num(), 1))
		{
			const UEdGraphPin* SetMapIn = SetNodes[0]->GetInputPin(0);
			TestTrue(TEXT("Map Set takes its map from the code node"), SetMapIn->LinkedTo.Num() == 1 && SetMapIn->LinkedTo[0]->GetOwningNode() == CodeNodes[0]);
		}
		FCodeModuleDefinition ReadBack;
		if (TestTrue(TEXT("It reads back"), GetCodeModuleDefinition(*Module, ReadBack)))
		{
			TestEqual(TEXT("The map pins are not read back as parameters"), ReadBack.Inputs.Num(), 2);
			TestEqual(TEXT("And it has no outputs"), ReadBack.Outputs.Num(), 0);
		}

		System->RequestCompile(true);
		System->WaitForCompilationComplete(true, false);
		UNiagaraScript* Update = UpdateScript();
		if (TestNotNull(TEXT("The update script"), Update))
		{
			TestNotEqual(TEXT("It compiles"), Update->GetLastCompileStatus(), ENiagaraScriptCompileStatus::NCS_Error);
			TestTrue(TEXT("With the data interface write in it"), Update->GetVMExecutableData().LastHlslTranslation.Contains(TEXT("SetArrayElem")));
		}
	});

	It("Refuses the parameter map pins' names as code names", [this]()
	{
		FCodeModuleDefinition Definition = MakeSizeDefinition(1.0f);
		Definition.Inputs[0].CodeName = TEXT("MapIn");
		Definition.Code = TEXT("SpriteSize = float2(MapIn, MapIn);");
		TArray<FText> Errors;
		TestNull(TEXT("MapIn is refused"), CreateScratchCodeModule(*System, TEXT("Reserved"), Definition, Errors));
		TestTrue(TEXT("Saying why"), Errors.ContainsByPredicate([](const FText& Error) { return Error.ToString().Contains(TEXT("parameter map")); }));
	});

	It("Reads back a graph built before the code passed the map through, and rebuilds it in the new shape when set", [this]()
	{
		UNiagaraScript* Module = CreateSizeModule(500.0f);
		UNiagaraScriptSource* Source = Module != nullptr ? Cast<UNiagaraScriptSource>(Module->GetLatestSource()) : nullptr;
		if (!TestNotNull(TEXT("The module's graph"), Source))
		{
			return;
		}
		TArray<UNiagaraNodeCustomUsl*> CodeNodes;
		TArray<UNiagaraNodeParameterMapSet*> SetNodes;
		Source->NodeGraph->GetNodesOfClass(CodeNodes);
		Source->NodeGraph->GetNodesOfClass(SetNodes);
		UEdGraphPin* CodeMapIn = CodeNodes.Num() == 1 ? CodeNodes[0]->FindPin(TEXT("MapIn"), EGPD_Input) : nullptr;
		UEdGraphPin* CodeMapOut = CodeNodes.Num() == 1 ? CodeNodes[0]->FindPin(TEXT("MapOut"), EGPD_Output) : nullptr;
		if (!TestNotNull(TEXT("The code node's map input"), CodeMapIn) || !TestNotNull(TEXT("Its map output"), CodeMapOut) || !TestEqual(TEXT("One map set"), SetNodes.Num(), 1) || !TestEqual(TEXT("The map input is linked"), CodeMapIn->LinkedTo.Num(), 1))
		{
			return;
		}
		// The old shape: the module input feeds Map Set directly and the code node has no map pins.
		UEdGraphPin* ModuleMapIn = CodeMapIn->LinkedTo[0];
		UEdGraphPin* SetMapIn = SetNodes[0]->GetInputPin(0);
		SetMapIn->BreakAllPinLinks();
		CodeMapIn->BreakAllPinLinks();
		ModuleMapIn->MakeLinkTo(SetMapIn);
		CodeNodes[0]->RemovePin(CodeMapIn);
		CodeNodes[0]->RemovePin(CodeMapOut);

		FCodeModuleDefinition ReadBack;
		TestTrue(TEXT("The old shape reads back"), GetCodeModuleDefinition(*Module, ReadBack));
		TestEqual(TEXT("With its code"), ReadBack.Code, MakeSizeDefinition(500.0f).Code);
		TestEqual(TEXT("And its default"), GetDefault(*Module), 500.0f);

		TArray<FText> Errors;
		TestTrue(TEXT("Setting it succeeds"), SetCodeModule(*Module, MakeSizeDefinition(200.0f), Errors));
		TArray<UNiagaraNodeCustomUsl*> NewCodeNodes;
		Source->NodeGraph->GetNodesOfClass(NewCodeNodes);
		TestTrue(TEXT("The rebuilt code node passes the map through"), NewCodeNodes.Num() == 1 && NewCodeNodes[0]->FindPin(TEXT("MapOut"), EGPD_Output) != nullptr);
	});

	It("Reads back only a graph it generated", [this]()
	{
		UNiagaraScript* Factory = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
		FCodeModuleDefinition Definition;
		TestFalse(TEXT("A module the factory made is not a code module"), GetCodeModuleDefinition(*Factory, Definition));

		UNiagaraScript* Module = CreateSizeModule(500.0f);
		UNiagaraScriptSource* Source = Module != nullptr ? Cast<UNiagaraScriptSource>(Module->GetLatestSource()) : nullptr;
		if (!TestNotNull(TEXT("The module's graph"), Source))
		{
			return;
		}
		TestTrue(TEXT("The generated graph reads back"), GetCodeModuleDefinition(*Module, Definition));
		FGraphNodeCreator<UNiagaraNodeParameterMapGet> Creator(*Source->NodeGraph);
		Creator.CreateNode();
		Creator.Finalize();
		TestFalse(TEXT("A graph edited since does not"), GetCodeModuleDefinition(*Module, Definition));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
