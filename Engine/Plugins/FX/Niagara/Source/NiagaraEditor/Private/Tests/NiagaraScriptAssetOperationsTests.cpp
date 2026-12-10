// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraHandleConversions.h"
#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "AssetOperations/NiagaraScriptAssetOperations.h"
#include "AssetOperations/NiagaraScriptAssetOperationsInternal.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "INiagaraEditorTypeUtilities.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "NiagaraAssetOperationsTestUtilities.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterfaceColorCurve.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraParameterDefinitions.h"
#include "NiagaraScript.h"
#include "NiagaraScriptRuntimeData.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "NiagaraVariant.h"
#include "ScopedTransaction.h"
#include "StructUtils/StructView.h"
#include "UObject/StrongObjectPtr.h"
#include "UpgradeNiagaraScriptResults.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/NiagaraCurveSelectionViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

namespace NiagaraScriptAssetOperationsTests
{
	using namespace UE::Niagara::AssetOperations;

	/** The handle the call lists for Input. */
	FNiagaraScriptCallInputHandle FindInputOf(UNiagaraSystem& System, UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
	{
		const TArray<FNiagaraScriptCallInputHandle> Inputs = GetInputs(System, Private::MakeScriptCallHandle(System, FunctionCall));
		const FNiagaraScriptCallInputHandle* Found = Inputs.FindByPredicate([&Input](const FNiagaraScriptCallInputHandle& Candidate)
		{
			return Candidate.GetVariable() == Input;
		});
		// An invalid handle is refused by every operation, so a refusal test would pass without testing its refusal.
		ensureAlwaysMsgf(Found != nullptr, TEXT("'%s' does not list the input '%s'"), *FunctionCall.GetFunctionName(), *Input.GetName().ToString());
		return Found != nullptr ? *Found : FNiagaraScriptCallInputHandle();
	}

	struct FFixture
	{
		FFixture(FAutomationTestBase& InTest, const FNiagaraTypeDefinition& InType)
			: Test(InTest)
			, Type(InType)
			, Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter())
			, System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Source.Get()))
		{
			// These tests require a disposable editor session because they clear its undo history.
			GEditor->Trans->Reset(NSLOCTEXT("NiagaraScriptAssetOperationsTests", "Setup", "Script asset operations test setup"));
		}

		~FFixture()
		{
			System->KillAllActiveCompilations();
			if (Model.IsValid())
			{
				Model->Cleanup();
			}

			GEditor->Trans->Reset(NSLOCTEXT("NiagaraScriptAssetOperationsTests", "Teardown", "Script asset operations test teardown"));
			FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		}

		bool Initialize(UNiagaraScript* Script = nullptr)
		{
			Script = Script != nullptr ? Script : System->GetSystemSpawnScript();
			UNiagaraGraph* Graph = CastChecked<UNiagaraScriptSource>(Script->GetLatestSource())->NodeGraph;
			UNiagaraNodeOutput* Output = Graph->FindOutputNode(Script->GetUsage());
			if (!Test.TestNotNull(TEXT("Stack output exists"), Output))
			{
				return false;
			}

			const FName TargetName = UNiagaraScript::IsParticleScript(Script->GetUsage()) ? FName("Particles.InputResult") : FName("System.InputResult");
			const FNiagaraVariable Target(Type, TargetName);
			// A pin default on a type that cannot hold one, such as a matrix or an object, is reported as a warning.
			const TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> TypeUtilities = FNiagaraEditorModule::Get().GetTypeUtilities(Type);
			const FString Default = TypeUtilities.IsValid() && TypeUtilities->CanHandlePinDefaults() ? FString(TEXT("0.0")) : FString();
			Function = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ Target }, *Output, INDEX_NONE, { Default });
			if (!Test.TestNotNull(TEXT("Input assignment authoring succeeds"), Function))
			{
				return false;
			}

			const FNiagaraParameterHandle Input = FNiagaraParameterHandle::CreateModuleParameterHandle(Target.GetName());
			const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Input, Function);
			UEdGraphPin& Pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Function, Aliased, Type, FGuid(), FGuid());
			// A User parameter the system declares, so a compile has a source for the linked read.
			const FNiagaraVariable Read(Type, FName("User.InputSource"));
			System->GetExposedParameters().AddParameter(Read, true, true);
			FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(Pin, Read, { Read });
			Override = FEdGraphPinReference(&Pin);
			return true;
		}

		void InitializeModel()
		{
			FNiagaraSystemViewModelOptions Options;
			Options.bCanAutoCompile = false;
			Options.bCanSimulate = false;
			Options.bCompileForEdit = false;
			Options.MessageLogGuid = FGuid::NewGuid();
			Model = MakeShared<FNiagaraSystemViewModel>();
			Model->Initialize(*System, Options);
		}

		UNiagaraStackFunctionInput* FindStackInput()
		{
			Model->Tick(0.0f);
			TArray<UNiagaraStackModuleItem*> Modules;
			Model->GetSystemStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Modules, true);
			for (const TSharedRef<FNiagaraEmitterHandleViewModel>& Handle : Model->GetEmitterHandleViewModels())
			{
				Handle->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Modules, true);
			}

			for (UNiagaraStackModuleItem* Module : Modules)
			{
				if (Module->GetModuleNode().NodeGuid == Function->NodeGuid)
				{
					TArray<UNiagaraStackFunctionInput*> Inputs;
					Module->GetUnfilteredChildrenOfType(Inputs, true);
					for (UNiagaraStackFunctionInput* Input : Inputs)
					{
						if (Input->GetInputParameterHandle().GetParameterHandleString() == GetInput().GetName())
						{
							return Input;
						}
					}
				}
			}

			return nullptr;
		}

		FNiagaraVariableBase GetInput() const
		{
			return FNiagaraVariableBase(Type, FNiagaraParameterHandle::CreateModuleParameterHandle(Function->GetAssignmentTargets()[0].GetName()).GetParameterHandleString());
		}

		FAutomationTestBase& Test;
		FNiagaraTypeDefinition Type;
		TStrongObjectPtr<UNiagaraEmitter> Source;
		TStrongObjectPtr<UNiagaraSystem> System;
		UNiagaraNodeAssignment* Function = nullptr;
		FEdGraphPinReference Override;
		TSharedPtr<FNiagaraSystemViewModel> Model;
	};

	bool TestLocalStorage(FAutomationTestBase& Test, const FNiagaraTypeDefinition& Type, FConstStructView Value, bool bUseDefaultBinding = false)
	{
		FFixture Fixture(Test, Type);
		if (!Fixture.Initialize())
		{
			return false;
		}

		if (bUseDefaultBinding)
		{
			UNiagaraScriptVariable* Variable = Fixture.Function->GetFunctionScriptSource()->NodeGraph->AddParameter(Fixture.GetInput());
			Variable->DefaultMode = ENiagaraDefaultMode::Binding;
			Variable->DefaultBinding.SetName(FName("System.InputFallback"));
		}

		UNiagaraNodeOutput* Output = Fixture.Function->GetNiagaraGraph()->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript);
		Output->NodePosX = 13579;
		Test.TestTrue(TEXT("Native input write succeeds"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Fixture.GetInput()), Value));
		Test.TestNotEqual(TEXT("Replacing a linked input updates graph layout"), Output->NodePosX, 13579);
		Test.TestTrue(TEXT("Native input write is undoable"), GEditor->UndoTransaction());
		Test.TestEqual(TEXT("Undo restores the input's graph layout"), Output->NodePosX, 13579);
		UEdGraphPin* Restored = Fixture.Override.Get();
		Test.TestTrue(TEXT("Undo restores the linked input"), Restored != nullptr && Restored->LinkedTo.Num() == 1);
		Test.TestTrue(TEXT("Native input write is redoable"), GEditor->RedoTransaction());
		Test.TestNotEqual(TEXT("Redo restores the updated graph layout"), Output->NodePosX, 13579);
		Fixture.InitializeModel();
		UNiagaraStackFunctionInput* Input = Fixture.FindStackInput();
		if (!Test.TestNotNull(TEXT("Native edit is visible through the stack"), Input))
		{
			return false;
		}

		Test.TestTrue(TEXT("Native edit produces a local input"), Input->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Local);
		Test.TestTrue(TEXT("Native edit preserves the supplied value"), FNiagaraEditorUtilities::DataMatches(FConstStructView(Input->GetLocalValueStruct()), Value));
		return !Test.HasAnyErrors();
	}

	/** Edits Scale Color's curve in a child emitter through its stack, resets it to the parent, and checks what the stack shows. */
	void TestStackCurveResetToBase(FAutomationTestBase& Test, bool bParentOverridesCurve)
	{
		FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer Transactions;
		UNiagaraScript* ScaleColor = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor"));
		if (!Test.TestNotNull(TEXT("The Scale Color module loads"), ScaleColor))
		{
			return;
		}
		TStrongObjectPtr<UNiagaraEmitter> Parent(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		Parent->bIsInheritable = true;
		UNiagaraGraph* ParentGraph = CastChecked<UNiagaraScriptSource>(Parent->GetLatestEmitterData()->GraphSource)->NodeGraph;
		UNiagaraNodeFunctionCall* ParentModule = FNiagaraStackGraphUtilities::AddScriptModuleToStack(ScaleColor, *ParentGraph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript));
		if (!Test.TestNotNull(TEXT("The parent has the module"), ParentModule))
		{
			return;
		}
		const FNiagaraParameterHandle CurveHandle = FNiagaraParameterHandle::CreateModuleParameterHandle(FName("Linear Color Curve"));
		// The curve input only shows in the module's curve mode, the last of its scale modes.
		UEdGraphPin* const* ScaleMode = ParentModule->Pins.FindByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Input && Pin->PinName == FName("Scale Mode"); });
		if (!Test.TestNotNull(TEXT("The module has a scale mode"), ScaleMode))
		{
			return;
		}
		(*ScaleMode)->DefaultValue = TEXT("2");
		ParentGraph->NotifyGraphChanged();
		const UNiagaraDataInterface* ParentValue = nullptr;
		if (bParentOverridesCurve)
		{
			UEdGraphPin& Pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*ParentModule, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(CurveHandle, ParentModule),
				FNiagaraTypeDefinition(UNiagaraDataInterfaceColorCurve::StaticClass()), FGuid(), FGuid());
			UNiagaraDataInterface* DataInterface = nullptr;
			FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(Pin, UNiagaraDataInterfaceColorCurve::StaticClass(), CurveHandle.GetParameterHandleString().ToString(), DataInterface);
			UNiagaraDataInterfaceColorCurve* ParentCurve = CastChecked<UNiagaraDataInterfaceColorCurve>(DataInterface);
			ParentCurve->RedCurve.Reset();
			ParentCurve->RedCurve.AddKey(0.0f, 0.25f);
			ParentCurve->RedCurve.AddKey(1.0f, 0.75f);
			ParentCurve->UpdateLUT();
			ParentValue = ParentCurve;
		}
		else
		{
			TArray<UNiagaraNodeInput*> ModuleInputs;
			CastChecked<UNiagaraScriptSource>(ScaleColor->GetLatestSource())->NodeGraph->GetNodesOfClass(ModuleInputs);
			// The module's one color curve is the default its curve input reads.
			UNiagaraNodeInput* const* DefaultInput = ModuleInputs.FindByPredicate([](const UNiagaraNodeInput* Node) { return Cast<UNiagaraDataInterfaceColorCurve>(Node->GetDataInterface()) != nullptr; });
			ParentValue = DefaultInput != nullptr ? (*DefaultInput)->GetDataInterface() : nullptr;
		}
		if (!Test.TestNotNull(TEXT("The parent's curve is known"), ParentValue))
		{
			return;
		}

		TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Parent.Get()));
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
			System->KillAllActiveCompilations();
			FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		};
		const FGuid ModuleId = ParentModule->NodeGuid;
		const auto FindStackCurve = [&Model, ModuleId, &CurveHandle]() -> UNiagaraStackFunctionInput*
		{
			Model->Tick(0.0f);
			TArray<UNiagaraStackModuleItem*> Modules;
			for (const TSharedRef<FNiagaraEmitterHandleViewModel>& Handle : Model->GetEmitterHandleViewModels())
			{
				Handle->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Modules, true);
			}
			for (UNiagaraStackModuleItem* Module : Modules)
			{
				if (Module->GetModuleNode().NodeGuid == ModuleId)
				{
					TArray<UNiagaraStackFunctionInput*> Inputs;
					Module->GetUnfilteredChildrenOfType(Inputs, true);
					for (UNiagaraStackFunctionInput* Input : Inputs)
					{
						if (Input->GetInputParameterHandle() == CurveHandle)
						{
							return Input;
						}
					}
				}
			}
			return nullptr;
		};

		UNiagaraStackFunctionInput* Input = FindStackCurve();
		if (!Test.TestNotNull(TEXT("The child's stack shows the curve"), Input) || !Test.TestNotNull(TEXT("The child's curve has a value"), Input->GetDataValueObject()))
		{
			return;
		}
		Test.TestTrue(TEXT("The child shows the parent's curve"), Input->GetDataValueObject()->Equals(ParentValue));

		UNiagaraDataInterfaceColorCurve* Shown = CastChecked<UNiagaraDataInterfaceColorCurve>(Input->GetDataValueObject());
		Shown->Modify();
		Shown->RedCurve.Reset();
		Shown->RedCurve.AddKey(0.0f, 9.0f);
		Shown->UpdateLUT();
		Shown->OnChanged().Broadcast();
		Model->NotifyDataObjectChanged({ Shown }, ENiagaraDataObjectChange::Changed);

		Input = FindStackCurve();
		if (!Test.TestNotNull(TEXT("The edited curve is in the stack"), Input) || !Test.TestTrue(TEXT("The edited curve can reset to the parent"), Input->CanResetToBase()))
		{
			return;
		}
		Input->ResetToBase();
		Input = FindStackCurve();
		if (Test.TestNotNull(TEXT("The reset curve is in the stack"), Input) && Test.TestNotNull(TEXT("The reset curve has a value"), Input->GetDataValueObject()))
		{
			Test.TestTrue(TEXT("The stack shows the parent's curve"), Input->GetDataValueObject()->Equals(ParentValue));
			Test.TestFalse(TEXT("A curve reset to the parent cannot reset again"), Input->CanResetToBase());
		}
	}
}

using namespace NiagaraScriptAssetOperationsTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputRapidIterationTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.StoresRapidIterationValue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputRapidIterationTest::RunTest(const FString& Parameters)
{
	const FNiagaraFloat Value(13.0f);
	return TestLocalStorage(*this, FNiagaraTypeDefinition::GetFloatDef(), FConstStructView::Make(Value));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputValueOnlyLayoutTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.PreservesLayoutOnValueEdit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputValueOnlyLayoutTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraFloat InitialValue(13.0f);
	TestTrue(TEXT("Initial local value is set"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Fixture.GetInput()), FConstStructView::Make(InitialValue)));
	UNiagaraNodeOutput* Output = Fixture.Function->GetNiagaraGraph()->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript);
	Output->NodePosX = 13579;
	const FNiagaraFloat EditedValue(27.0f);
	TestTrue(TEXT("Local value update succeeds"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Fixture.GetInput()), FConstStructView::Make(EditedValue)));
	TestEqual(TEXT("Value-only update preserves graph layout"), Output->NodePosX, 13579);
	TestTrue(TEXT("Value-only update is undoable"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo preserves the custom graph layout"), Output->NodePosX, 13579);
	Fixture.InitializeModel();
	UNiagaraStackFunctionInput* Input = Fixture.FindStackInput();
	if (!TestNotNull(TEXT("Local input is visible through the stack"), Input))
	{
		return false;
	}

	if (TestTrue(TEXT("Undo leaves the input local"), Input->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Local))
	{
		TestEqual(TEXT("Undo restores the previous local value"), Input->GetLocalValueStruct().Get<FNiagaraFloat>().Value, InitialValue.Value);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputMatrixTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.StoresMatrixValue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputMatrixTest::RunTest(const FString& Parameters)
{
	FMatrix44f Value = FMatrix44f::Identity;
	Value.M[2][3] = 17.0f;
	FNiagaraVariable LocalValue(FNiagaraTypeDefinition::GetMatrix4Def(), NAME_None);
	LocalValue.SetValue(Value);
	return TestLocalStorage(*this, LocalValue.GetType(), FConstStructView(LocalValue.GetType().GetScriptStruct(), LocalValue.GetData()));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputPinDefaultTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.StoresPinDefaultOverBoundDefault", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputPinDefaultTest::RunTest(const FString& Parameters)
{
	const FNiagaraInt32 Value(7);
	return TestLocalStorage(*this, FNiagaraTypeDefinition::GetIntDef(), FConstStructView::Make(Value), true);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputEmitterOwnerTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.ResolvesEmitterOwner", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputEmitterOwnerTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	UNiagaraScript* Script = Fixture.System->GetEmitterHandles()[0].GetEmitterData()->UpdateScriptProps.Script;
	if (!Fixture.Initialize(Script))
	{
		return false;
	}

	const FNiagaraFloat Value(19.0f);
	TestTrue(TEXT("Input write resolves its emitter instance and system"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Fixture.GetInput()), FConstStructView::Make(Value)));
	Fixture.InitializeModel();
	UNiagaraStackFunctionInput* Input = Fixture.FindStackInput();
	if (TestNotNull(TEXT("Emitter stack exposes the edited input"), Input))
	{
		TestTrue(TEXT("Emitter input is local"), Input->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Local);
		TestTrue(TEXT("Emitter input retains the native value"), FNiagaraEditorUtilities::DataMatches(FConstStructView(Input->GetLocalValueStruct()), FConstStructView::Make(Value)));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputStandaloneEmitterTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.WritesToEditedEmitterVersion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputStandaloneEmitterTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	Fixture.Source->EnableVersioning();
	const FGuid OriginalVersion = Fixture.Source->GetExposedVersion().VersionGuid;
	const FGuid EditedVersion = Fixture.Source->AddNewVersion(2, 0);
	UNiagaraScript* Script = Fixture.Source->GetEmitterData(EditedVersion)->UpdateScriptProps.Script;
	if (!Fixture.Initialize(Script))
	{
		return false;
	}

	const FNiagaraFloat Value(23.0f);
	TestNull(TEXT("Standalone emitter node has no system owner"), Fixture.Function->GetTypedOuter<UNiagaraSystem>());
	int32 Broadcasts = 0;
	const FDelegateHandle Handle = OnInputValueChanged().AddLambda([&Broadcasts](UNiagaraSystem& ChangedSystem, const FNiagaraScriptCallInputHandle& Changed) { ++Broadcasts; });
	ON_SCOPE_EXIT
	{
		OnInputValueChanged().Remove(Handle);
	};
	TestTrue(TEXT("Input write resolves the standalone emitter version"), Private::SetLocalInputValue(*Fixture.Function, Fixture.GetInput(), FConstStructView::Make(Value), true, nullptr));
	TestEqual(TEXT("A write no handle reaches broadcasts nothing"), Broadcasts, 0);
	const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Fixture.GetInput().GetName()), Fixture.Function);
	const FNiagaraVariable RapidParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Fixture.Source->GetUniqueEmitterName(), Script->GetUsage(), Aliased.GetParameterHandleString(), Fixture.Type);
	TestEqual(TEXT("Edited emitter version stores the value"), Script->RapidIterationParameters.GetParameterValue<FNiagaraFloat>(RapidParameter).Value, Value.Value);
	TestEqual(TEXT("Exposed emitter version is unchanged"), Fixture.Source->GetExposedVersion().VersionGuid, OriginalVersion);
	TestEqual(TEXT("Other emitter version receives no input override"), Fixture.Source->GetEmitterData(OriginalVersion)->UpdateScriptProps.Script->RapidIterationParameters.IndexOf(RapidParameter), INDEX_NONE);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputReferencedEmitterTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Changed.BroadcastsForEmitterTheSystemOnlyRefersTo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputReferencedEmitterTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	// The system a merge views an emitter through refers to it without owning it.
	const TStrongObjectPtr<UNiagaraEmitter> Referenced(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	FNiagaraEmitterHandle ReferencedHandle(*Referenced, Referenced->GetExposedVersion().VersionGuid);
	Fixture.System->AddEmitterHandleDirect(ReferencedHandle);
	if (!Fixture.Initialize(Referenced->GetLatestEmitterData()->UpdateScriptProps.Script))
	{
		return false;
	}

	TestNull(TEXT("The emitter's node has no system above it"), Fixture.Function->GetTypedOuter<UNiagaraSystem>());
	TestTrue(TEXT("The system gives the call a handle"), Private::MakeScriptCallHandle(*Fixture.System, *Fixture.Function).IsValid());
	const FNiagaraVariableBase Input = Fixture.GetInput();
	int32 Broadcasts = 0;
	const FDelegateHandle Handle = OnInputValueChanged().AddLambda([this, &Fixture, &Broadcasts](UNiagaraSystem& ChangedSystem, const FNiagaraScriptCallInputHandle& Changed)
	{
		++Broadcasts;
		TestTrue(TEXT("The broadcast names the system the handle was looked up in"), &ChangedSystem == Fixture.System.Get());
	});
	ON_SCOPE_EXIT
	{
		OnInputValueChanged().Remove(Handle);
	};

	const FNiagaraFloat Value(29.0f);
	TestTrue(TEXT("Local value is set"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), FConstStructView::Make(Value)));
	TestEqual(TEXT("Setting a local value broadcasts once"), Broadcasts, 1);
	TestTrue(TEXT("Reset succeeds"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestEqual(TEXT("Resetting broadcasts once"), Broadcasts, 2);
	return !HasAnyErrors();
}

namespace NiagaraScriptAssetOperationsTests
{
	FGuid SubscribeInputDefinition(INiagaraParameterDefinitionsSubscriber& Subscriber, const FNiagaraVariableBase& Input)
	{
		UNiagaraParameterDefinitions* Definitions = NewObject<UNiagaraParameterDefinitions>(GetTransientPackage());
		const FNiagaraVariable Target(Input.GetType(), FNiagaraParameterHandle(Input.GetName()).GetName());
		Definitions->AddParameter(Target);
		Subscriber.SubscribeToParameterDefinitions(Definitions);
		return Definitions->GetScriptVariable(Target)->Metadata.GetVariableGuid();
	}

	FNiagaraVariable GetRapidParameter(UNiagaraNodeFunctionCall& Function, const FNiagaraVariableBase& Input, UNiagaraScript& Script)
	{
		const FVersionedNiagaraEmitter Emitter = Function.GetNiagaraGraph()->GetOwningEmitter();
		const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		return FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.Emitter ? Emitter.Emitter->GetUniqueEmitterName() : FString(), Script.GetUsage(), Aliased.GetParameterHandleString(), Input.GetType());
	}

	/** System is the one that has the call, null for a call in an emitter outside a system, which no handle reaches. */
	bool TestNativeInputGuid(FAutomationTestBase& Test, UNiagaraSystem* System, UNiagaraNodeFunctionCall& Function, const FNiagaraVariableBase& Input, UNiagaraScript& Script, const TOptional<FGuid>& ExpectedGuid)
	{
		const FNiagaraFloat Value(13.0f);
		const bool bWritten = System != nullptr
			? SetLocalInputValue(*System, FindInputOf(*System, Function, Input), FConstStructView::Make(Value))
			: Private::SetLocalInputValue(Function, Input, FConstStructView::Make(Value), true, nullptr);
		if (!Test.TestTrue(TEXT("Native input write succeeds without a view model"), bWritten))
		{
			return false;
		}

		const FNiagaraVariable RapidParameter = GetRapidParameter(Function, Input, Script);
		const FGuid* StoredGuid = Script.RapidIterationParameters.ParameterGuidMapping.Find(RapidParameter);
		Test.TestEqual(TEXT("Rapid iteration stores the supplied value"), Script.RapidIterationParameters.GetParameterValue<FNiagaraFloat>(RapidParameter).Value, Value.Value);
		if (ExpectedGuid.IsSet())
		{
			if (Test.TestNotNull(TEXT("Native write records metadata identity"), StoredGuid))
			{
				Test.TestEqual(TEXT("Native write uses the input's metadata GUID"), *StoredGuid, ExpectedGuid.GetValue());
			}
		}
		else
		{
			Test.TestNull(TEXT("An assignment without metadata has no GUID mapping"), StoredGuid);
		}

		return !Test.HasAnyErrors();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputFunctionMetadataGuidTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Metadata.UsesFunctionMetadata", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputFunctionMetadataGuidTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	UNiagaraScriptVariable* Variable = Fixture.Function->GetFunctionScriptSource()->NodeGraph->AddParameter(Input);
	Variable->Metadata.CreateNewGuid();
	UNiagaraNodeOutput* Output = Fixture.Function->GetNiagaraGraph()->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript);
	UNiagaraNodeFunctionCall* Function = FNiagaraStackGraphUtilities::AddScriptModuleToStack(Fixture.Function->FunctionScript, *Output);
	return TestNativeInputGuid(*this, Fixture.System.Get(), *Function, Input, *Fixture.System->GetSystemSpawnScript(), Variable->Metadata.GetVariableGuid());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputAssignmentDefinitionGuidTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Metadata.UsesSystemDefinition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputAssignmentDefinitionGuidTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	UNiagaraScript* Script = Fixture.System->GetEmitterHandles()[0].GetEmitterData()->UpdateScriptProps.Script;
	if (!Fixture.Initialize(Script))
	{
		return false;
	}

	const FGuid ExpectedGuid = SubscribeInputDefinition(*Fixture.System, Fixture.GetInput());
	SubscribeInputDefinition(*Fixture.System->GetEmitterHandles()[0].GetInstance().Emitter, Fixture.GetInput());
	Fixture.Function->GetFunctionScriptSource()->NodeGraph->AddParameter(Fixture.GetInput())->Metadata.CreateNewGuid();
	TestNativeInputGuid(*this, Fixture.System.Get(), *Fixture.Function, Fixture.GetInput(), *Script, ExpectedGuid);
	Fixture.InitializeModel();
	if (TestNotNull(TEXT("The edited input is visible through the stack"), Fixture.FindStackInput()))
	{
		TestEqual(TEXT("Stack refresh preserves the native metadata identity"), Script->RapidIterationParameters.ParameterGuidMapping.FindRef(GetRapidParameter(*Fixture.Function, Fixture.GetInput(), *Script)), ExpectedGuid);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputStandaloneDefinitionGuidTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Metadata.UsesStandaloneEmitterDefinition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputStandaloneDefinitionGuidTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	UNiagaraScript* Script = Fixture.Source->GetLatestEmitterData()->UpdateScriptProps.Script;
	if (!Fixture.Initialize(Script))
	{
		return false;
	}

	const FGuid ExpectedGuid = SubscribeInputDefinition(*Fixture.Source, Fixture.GetInput());
	return TestNativeInputGuid(*this, nullptr, *Fixture.Function, Fixture.GetInput(), *Script, ExpectedGuid);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputPlaceholderDefinitionGuidTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Metadata.UsesPlaceholderEmitterDefinition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputPlaceholderDefinitionGuidTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	UNiagaraScript* Script = Fixture.System->GetEmitterHandles()[0].GetEmitterData()->UpdateScriptProps.Script;
	if (!Fixture.Initialize(Script))
	{
		return false;
	}

	CastChecked<UNiagaraSystemEditorData>(Fixture.System->GetEditorData())->SetOwningSystemIsPlaceholder(true, *Fixture.System);
	SubscribeInputDefinition(*Fixture.System, Fixture.GetInput());
	const FGuid ExpectedGuid = SubscribeInputDefinition(*Fixture.System->GetEmitterHandles()[0].GetInstance().Emitter, Fixture.GetInput());
	return TestNativeInputGuid(*this, Fixture.System.Get(), *Fixture.Function, Fixture.GetInput(), *Script, ExpectedGuid);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputConstantMetadataGuidTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Metadata.PrefersConstantMetadata", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputConstantMetadataGuidTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	const FNiagaraVariableBase Target(Fixture.Type, FName("Particles.Lifetime"));
	const FNiagaraVariableMetaData* MetaData = FNiagaraConstants::GetConstantMetaData(Target);
	if (!TestNotNull(TEXT("Particle lifetime has constant metadata"), MetaData))
	{
		return false;
	}

	UNiagaraScript* Script = Fixture.System->GetEmitterHandles()[0].GetEmitterData()->UpdateScriptProps.Script;
	UNiagaraGraph* Graph = CastChecked<UNiagaraScriptSource>(Script->GetLatestSource())->NodeGraph;
	Fixture.Function = NiagaraAssetOperationsTests::AddAssignment(*Graph->FindOutputNode(Script->GetUsage()), Target.GetName());
	SubscribeInputDefinition(*Fixture.System, Fixture.GetInput());
	return TestNativeInputGuid(*this, Fixture.System.Get(), *Fixture.Function, Fixture.GetInput(), *Script, MetaData->GetVariableGuid());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputTypedDefinitionGuidTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Metadata.UsesDefinitionOfInputType", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputTypedDefinitionGuidTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	SubscribeInputDefinition(*Fixture.System, FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), Fixture.GetInput().GetName()));
	const FGuid ExpectedGuid = SubscribeInputDefinition(*Fixture.System, Fixture.GetInput());
	return TestNativeInputGuid(*this, Fixture.System.Get(), *Fixture.Function, Fixture.GetInput(), *Fixture.System->GetSystemSpawnScript(), ExpectedGuid);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputUnsubscribedMetadataGuidTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Metadata.OmitsUnsubscribedDefinition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputUnsubscribedMetadataGuidTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	Fixture.Function->GetFunctionScriptSource()->NodeGraph->AddParameter(Fixture.GetInput())->Metadata.CreateNewGuid();
	return TestNativeInputGuid(*this, Fixture.System.Get(), *Fixture.Function, Fixture.GetInput(), *Fixture.System->GetSystemSpawnScript(), TOptional<FGuid>());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputMissingOwnerTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.RejectsMissingOwner", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputMissingOwnerTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	// A copy of the stack's graph outside any system or emitter keeps the called script and the stack output, so the owner is all it lacks.
	TStrongObjectPtr<UNiagaraGraph> Graph(DuplicateObject<UNiagaraGraph>(Fixture.Function->GetNiagaraGraph(), GetTransientPackage()));
	UNiagaraNodeFunctionCall* Function = nullptr;
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		UNiagaraNodeFunctionCall* Candidate = Cast<UNiagaraNodeFunctionCall>(Node);
		if (Candidate != nullptr && Candidate->GetFunctionName() == Fixture.Function->GetFunctionName())
		{
			Function = Candidate;
		}
	}

	if (!TestNotNull(TEXT("The copied graph has the input's function call"), Function))
	{
		return false;
	}

	TestNotNull(TEXT("The copy keeps its called script"), Function->GetCalledGraph());
	TestNotNull(TEXT("The copy keeps its stack output"), FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(*Function));
	TestNull(TEXT("The copy has no system above it"), Function->GetTypedOuter<UNiagaraSystem>());
	const int32 NodeCount = Graph->Nodes.Num();
	const FNiagaraFloat Value(5.0f);
	const FNiagaraScriptCallHandle OwnerlessCall = Private::MakeScriptCallHandle(*Fixture.System, *Function);
	TestFalse(TEXT("A call without an asset owner gets no handle"), OwnerlessCall.IsValid());
	TestFalse(TEXT("A node without an asset owner is rejected"), SetLocalInputValue(*Fixture.System, Private::MakeInputHandle(OwnerlessCall, Fixture.GetInput()), FConstStructView::Make(Value)));
	TestFalse(TEXT("The node itself is rejected too"), Private::SetLocalInputValue(*Function, Fixture.GetInput(), FConstStructView::Make(Value), true, nullptr));
	TestEqual(TEXT("Missing owner preserves the graph"), Graph->Nodes.Num(), NodeCount);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputUndeclaredTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.RejectsUndeclaredInput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputUndeclaredTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	UNiagaraScript* Script = Fixture.System->GetSystemSpawnScript();
	const FNiagaraFloat FloatValue(5.0f);
	const FNiagaraVariableBase UnknownInput(Fixture.Type, FName("Module.NotAnInput"));
	TestFalse(TEXT("An input the called script does not have is rejected"), SetLocalInputValue(*Fixture.System, Private::MakeInputHandle(Private::MakeScriptCallHandle(*Fixture.System, *Fixture.Function), UnknownInput), FConstStructView::Make(FloatValue)));
	const FNiagaraParameterHandle UnknownAliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(UnknownInput.GetName()), Fixture.Function);
	TestNull(TEXT("The unknown input gets no override"), FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture.Function, UnknownAliased));
	TestEqual(TEXT("The unknown input gets no rapid iteration parameter"), Script->RapidIterationParameters.IndexOf(GetRapidParameter(*Fixture.Function, UnknownInput, *Script)), static_cast<int32>(INDEX_NONE));

	const FNiagaraVariableBase WrongTypeInput(FNiagaraTypeDefinition::GetIntDef(), Fixture.GetInput().GetName());
	const FNiagaraInt32 IntValue(5);
	TestFalse(TEXT("An input named correctly but given another type is rejected"), SetLocalInputValue(*Fixture.System, Private::MakeInputHandle(Private::MakeScriptCallHandle(*Fixture.System, *Fixture.Function), WrongTypeInput), FConstStructView::Make(IntValue)));
	TestEqual(TEXT("The mistyped input gets no rapid iteration parameter"), Script->RapidIterationParameters.IndexOf(GetRapidParameter(*Fixture.Function, WrongTypeInput, *Script)), static_cast<int32>(INDEX_NONE));
	UEdGraphPin* Override = Fixture.Override.Get();
	TestTrue(TEXT("The refusals preserve the linked input"), Override != nullptr && Override->LinkedTo.Num() == 1);
	TestTrue(TEXT("The declared input is still accepted"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Fixture.GetInput()), FConstStructView::Make(FloatValue)));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputLocalValueRemovalTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.ReplacesDynamicInput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputLocalValueRemovalTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	Fixture.InitializeModel();
	TSharedPtr<FNiagaraScratchPadScriptViewModel> DynamicScript = Fixture.Model->GetScriptScratchPadViewModel()->CreateNewScript(ENiagaraScriptUsage::DynamicInput, ENiagaraScriptUsage::SystemSpawnScript, Fixture.Type);
	if (!TestTrue(TEXT("Dynamic script authoring succeeds"), DynamicScript.IsValid()))
	{
		return false;
	}

	UEdGraphPin* Override = Fixture.Override.Get();
	FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
	UNiagaraNodeFunctionCall* DynamicNode = nullptr;
	FNiagaraStackGraphUtilities::SetDynamicInputForFunctionInput(*Override, DynamicScript->GetOriginalScript(), DynamicNode);
	if (!TestNotNull(TEXT("Input is supplied by a dynamic function"), DynamicNode))
	{
		return false;
	}

	const FNiagaraScriptCallHandle DynamicCall = Private::MakeScriptCallHandle(*Fixture.System, *DynamicNode);
	TestTrue(TEXT("A dynamic input's handle says it is one"), Private::FindScriptCallKind(*Fixture.System, DynamicCall) == ENiagaraScriptCallKind::DynamicInput);
	TestTrue(TEXT("The call it supplies is a module"), Private::FindScriptCallKind(*Fixture.System, Private::MakeScriptCallHandle(*Fixture.System, *Fixture.Function)) == ENiagaraScriptCallKind::Module);
	TestFalse(TEXT("A handle of no call has no kind"), Private::FindScriptCallKind(*Fixture.System, FNiagaraScriptCallHandle()).IsSet());
	TestFalse(TEXT("A dynamic input is not removed as a module"), RemoveModule(*Fixture.System, DynamicCall));
	TestTrue(TEXT("The refused removal leaves the dynamic input placed"), NiagaraAssetOperationsTests::NodeOf(*Fixture.System, DynamicCall) == DynamicNode);

	// A dynamic script can retain an override after the corresponding input is removed from its source.
	const FNiagaraParameterHandle CurveInput(FName("Module.LegacyCurve"));
	const FNiagaraParameterHandle CurveAlias = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(CurveInput, DynamicNode);
	UEdGraphPin& CurveOverride = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*DynamicNode, CurveAlias, FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FGuid(), FGuid());
	UNiagaraDataInterface* Curve = nullptr;
	FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(CurveOverride, UNiagaraDataInterfaceCurve::StaticClass(), TEXT("LegacyCurve"), Curve);
	const FGuid DynamicNodeId = DynamicNode->NodeGuid;
	const FNiagaraParameterHandle Input = FNiagaraParameterHandle::CreateModuleParameterHandle(Fixture.Function->GetAssignmentTargets()[0].GetName());
	Fixture.System->RequestCompile(false);
	Fixture.System->WaitForCompilationComplete(false, false);
	const TSharedPtr<const FNiagaraScriptRuntimeData> RuntimeBefore = Fixture.System->GetScriptRuntimeData(nullptr, *Fixture.System->GetSystemSpawnScript());
	if (!TestTrue(TEXT("Compiled runtime data is available"), RuntimeBefore.IsValid()))
	{
		return false;
	}

	int32 CurveRefreshes = 0;
	const FDelegateHandle CurveHandle = Fixture.Model->GetCurveSelectionViewModel()->OnRefreshed().AddLambda([&CurveRefreshes]()
	{
		++CurveRefreshes;
	});
	ON_SCOPE_EXIT
	{
		Fixture.Model->GetCurveSelectionViewModel()->OnRefreshed().Remove(CurveHandle);
	};
	const FNiagaraInt32 WrongType(3);
	TestFalse(TEXT("A mismatched value is rejected by the operation"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, FNiagaraVariableBase(Fixture.Type, Input.GetParameterHandleString())), FConstStructView::Make(WrongType)));
	TestTrue(TEXT("Rejected input edits preserve runtime data"), Fixture.System->GetScriptRuntimeData(nullptr, *Fixture.System->GetSystemSpawnScript()) == RuntimeBefore);
	TestTrue(TEXT("Rejected input edits preserve the dynamic input"), Override->LinkedTo.Num() == 1 && Override->LinkedTo[0]->GetOwningNode()->NodeGuid == DynamicNodeId);
	TestTrue(TEXT("Rejected input edits preserve nested interfaces"), CurveOverride.LinkedTo.Num() == 1 && CastChecked<UNiagaraNodeInput>(CurveOverride.LinkedTo[0]->GetOwningNode())->GetDataInterface() == Curve);
	const FNiagaraFloat Value(13.0f);
	UNiagaraNodeOutput* Output = Fixture.Function->GetNiagaraGraph()->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript);
	Output->NodePosX = 13579;
	TestTrue(TEXT("Native local edit replaces the dynamic input"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, FNiagaraVariableBase(Fixture.Type, Input.GetParameterHandleString())), FConstStructView::Make(Value)));
	TestEqual(TEXT("Native edit refreshes curves synchronously"), CurveRefreshes, 1);
	TestNotEqual(TEXT("Native local edit updates graph layout"), Output->NodePosX, 13579);
	TestFalse(TEXT("Dynamic input is removed from the graph"), Fixture.Function->GetNiagaraGraph()->Nodes.ContainsByPredicate([DynamicNodeId](const UEdGraphNode* Node)
	{
		return Node->NodeGuid == DynamicNodeId;
	}));
	const TSharedPtr<const FNiagaraScriptRuntimeData> RuntimeAfter = Fixture.System->GetScriptRuntimeData(nullptr, *Fixture.System->GetSystemSpawnScript());
	TestTrue(TEXT("DI removal invalidates runtime data synchronously"), RuntimeAfter.IsValid() && RuntimeAfter != RuntimeBefore);
	TestTrue(TEXT("The system no longer has the replaced dynamic input's call"), NiagaraAssetOperationsTests::NodeOf(*Fixture.System, DynamicCall) == nullptr && !Private::FindScriptCallKind(*Fixture.System, DynamicCall).IsSet());
	TestTrue(TEXT("The complete edit is undoable"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo has the handle name the dynamic input again"), NiagaraAssetOperationsTests::NodeOf(*Fixture.System, DynamicCall) == DynamicNode && Private::FindScriptCallKind(*Fixture.System, DynamicCall) == ENiagaraScriptCallKind::DynamicInput);
	TestEqual(TEXT("Undo restores graph layout with the native input"), Output->NodePosX, 13579);
	UEdGraphPin* Restored = Fixture.Override.Get();
	TestTrue(TEXT("Undo restores the dynamic input link"), Restored != nullptr && Restored->LinkedTo.Num() == 1 && Restored->LinkedTo[0]->GetOwningNode()->NodeGuid == DynamicNodeId);
	UNiagaraStackFunctionInput* StackInput = Fixture.FindStackInput();

	if (!TestNotNull(TEXT("Restored dynamic input is visible in the stack"), StackInput))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraStackFunctionInput> RetainedInput(StackInput);
	CurveRefreshes = 0;
	Output->NodePosX = 13579;
	StackInput->SetLocalValue(FConstStructView::Make(Value));
	TestNotEqual(TEXT("Stack edit updates graph layout"), Output->NodePosX, 13579);
	TestEqual(TEXT("Stack edit refreshes curves synchronously"), CurveRefreshes, 1);
	if (TestTrue(TEXT("Stack edit commits a local value"), StackInput->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Local))
	{
		TestEqual(TEXT("Stack edit retains the requested value"), StackInput->GetLocalValueStruct().Get<FNiagaraFloat>().Value, Value.Value);
	}

	TestTrue(TEXT("Stack replacement is undoable"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores graph layout with the stack input"), Output->NodePosX, 13579);
	Restored = Fixture.Override.Get();
	TestTrue(TEXT("Undo restores the stack's dynamic input link"), Restored != nullptr && Restored->LinkedTo.Num() == 1 && Restored->LinkedTo[0]->GetOwningNode()->NodeGuid == DynamicNodeId);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputLocalValueStorageRefusalTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.RejectsUnstorableValue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputLocalValueStorageRefusalTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetMatrix4Def());
	if (!Fixture.Initialize())
	{
		return false;
	}

	UNiagaraNodeAssignment* Function = Fixture.Function;
	const FNiagaraVariableBase Input(Fixture.Type, FNiagaraParameterHandle::CreateModuleParameterHandle(Function->GetAssignmentTargets()[0].GetName()).GetParameterHandleString());
	UNiagaraGraph* FunctionGraph = Function->GetFunctionScriptSource()->NodeGraph;
	UNiagaraScriptVariable* Variable = FunctionGraph->AddParameter(Input);
	Variable->DefaultMode = ENiagaraDefaultMode::Binding;
	Variable->DefaultBinding.SetName(FName("System.MatrixFallback"));
	const FMatrix44f Matrix = FMatrix44f::Identity;
	FNiagaraVariable LocalValue(Fixture.Type, NAME_None);
	LocalValue.SetValue(Matrix);
	const FConstStructView Value(Fixture.Type.GetScriptStruct(), LocalValue.GetData());
	TestFalse(TEXT("Unsupported local storage is rejected by the operation"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Function, Input), Value));
	UEdGraphPin* Override = Fixture.Override.Get();
	TestTrue(TEXT("Storage refusal preserves the linked input"), Override != nullptr && Override->LinkedTo.Num() == 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputResetLinkedOverrideTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Reset.RemovesLinkedOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputResetLinkedOverrideTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	UNiagaraScript* Script = Fixture.System->GetSystemSpawnScript();
	const FNiagaraVariable RapidParameter = GetRapidParameter(*Fixture.Function, Input, *Script);
	TestTrue(TEXT("A linked input with a local default can reset"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestTrue(TEXT("Reset succeeds"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), Fixture.Function);
	TestNull(TEXT("Reset removes the linked override"), FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture.Function, Aliased));
	TestNotEqual(TEXT("Reset stores a rapid iteration parameter"), Script->RapidIterationParameters.IndexOf(RapidParameter), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("Reset stores the script default"), Script->RapidIterationParameters.GetParameterValue<FNiagaraFloat>(RapidParameter).Value, 0.0f);
	TestFalse(TEXT("An input at its default cannot reset"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestFalse(TEXT("Resetting an input at its default changes nothing"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestTrue(TEXT("Reset is undoable"), GEditor->UndoTransaction());
	UEdGraphPin* Restored = Fixture.Override.Get();
	TestTrue(TEXT("Undo restores the linked input"), Restored != nullptr && Restored->LinkedTo.Num() == 1);
	TestTrue(TEXT("The restored input can reset again"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputResetLocalValueTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Reset.RestoresLocalDefault", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputResetLocalValueTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	UNiagaraScript* Script = Fixture.System->GetSystemSpawnScript();
	const FNiagaraVariable RapidParameter = GetRapidParameter(*Fixture.Function, Input, *Script);
	const FNiagaraFloat Value(13.0f);
	TestTrue(TEXT("Local value is set"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), FConstStructView::Make(Value)));
	TestTrue(TEXT("An edited local input can reset"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestTrue(TEXT("Reset succeeds"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestNotEqual(TEXT("Reset keeps the rapid iteration parameter"), Script->RapidIterationParameters.IndexOf(RapidParameter), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("Reset stores the script default"), Script->RapidIterationParameters.GetParameterValue<FNiagaraFloat>(RapidParameter).Value, 0.0f);
	TestFalse(TEXT("The reset input cannot reset"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	Fixture.InitializeModel();
	UNiagaraStackFunctionInput* StackInput = Fixture.FindStackInput();
	if (TestNotNull(TEXT("Reset input is visible through the stack"), StackInput))
	{
		TestFalse(TEXT("The stack agrees the input is at its default"), StackInput->CanReset());
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputResetBindingDefaultTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Reset.RestoresBoundDefault", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputResetBindingDefaultTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetIntDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	UNiagaraScriptVariable* Variable = Fixture.Function->GetFunctionScriptSource()->NodeGraph->AddParameter(Input);
	Variable->DefaultMode = ENiagaraDefaultMode::Binding;
	Variable->DefaultBinding.SetName(FName("System.InputFallback"));
	const FNiagaraInt32 Value(7);
	TestTrue(TEXT("Local value is set over the bound default"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), FConstStructView::Make(Value)));
	const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), Fixture.Function);
	TestNotNull(TEXT("The local value is held by an override"), FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture.Function, Aliased));
	TestTrue(TEXT("A local value over a bound default can reset"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestTrue(TEXT("Reset succeeds"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestNull(TEXT("Reset removes the override so the binding applies"), FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture.Function, Aliased));
	TestFalse(TEXT("The reset input cannot reset"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputValueChangedBroadcastTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Changed.BroadcastsOncePerChange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputValueChangedBroadcastTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	int32 Broadcasts = 0;
	const FDelegateHandle Handle = OnInputValueChanged().AddLambda([this, &Fixture, &Input, &Broadcasts](UNiagaraSystem& ChangedSystem, const FNiagaraScriptCallInputHandle& Changed)
	{
		++Broadcasts;
		TestTrue(TEXT("The broadcast names the system, the call and the input"), &ChangedSystem == Fixture.System.Get() && Changed == FindInputOf(*Fixture.System, *Fixture.Function, Input));
	});
	ON_SCOPE_EXIT
	{
		OnInputValueChanged().Remove(Handle);
	};

	const FNiagaraFloat Value(13.0f);
	TestTrue(TEXT("Local value is set"), SetLocalInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), FConstStructView::Make(Value)));
	TestEqual(TEXT("Setting a local value broadcasts once"), Broadcasts, 1);
	TestTrue(TEXT("Reset succeeds"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	TestEqual(TEXT("Resetting broadcasts once"), Broadcasts, 2);
	TestFalse(TEXT("An input at its default does not reset"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)));
	const FNiagaraVariableBase Undeclared(FNiagaraTypeDefinition::GetFloatDef(), FName("Module.NotAnInput"));
	TestFalse(TEXT("An undeclared input is refused"), SetLocalInputValue(*Fixture.System, Private::MakeInputHandle(Private::MakeScriptCallHandle(*Fixture.System, *Fixture.Function), Undeclared), FConstStructView::Make(Value)));
	TestEqual(TEXT("A refused change does not broadcast"), Broadcasts, 2);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputObjectValueTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Object.AssignsObject", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputObjectValueTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition(UMaterialInterface::StaticClass()));
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	int32 Broadcasts = 0;
	const FDelegateHandle Handle = OnInputValueChanged().AddLambda([&Broadcasts](UNiagaraSystem& ChangedSystem, const FNiagaraScriptCallInputHandle& Changed)
	{
		++Broadcasts;
	});
	ON_SCOPE_EXIT
	{
		OnInputValueChanged().Remove(Handle);
	};

	const auto FindObjectNode = [&Fixture, &Input]() -> const UNiagaraNodeInput*
	{
		const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), Fixture.Function);
		const UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture.Function, Aliased);
		return OverridePin != nullptr && OverridePin->LinkedTo.Num() == 1 ? Cast<UNiagaraNodeInput>(OverridePin->LinkedTo[0]->GetOwningNode()) : nullptr;
	};

	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	TestFalse(TEXT("An object of another class is refused"), SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), Fixture.System.Get()));
	TestEqual(TEXT("A refused assignment does not broadcast"), Broadcasts, 0);
	TestTrue(TEXT("An object of the input's class is assigned"), SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), Material));
	TestEqual(TEXT("Assigning broadcasts once"), Broadcasts, 1);
	const UNiagaraNodeInput* ObjectNode = FindObjectNode();
	if (ObjectNode == nullptr)
	{
		AddError(TEXT("The linked input is replaced by an object override"));
		return false;
	}

	TestTrue(TEXT("The override holds the assigned object"), ObjectNode->GetObjectAsset().Get() == Material);

	TestTrue(TEXT("The object is cleared"), SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), nullptr));
	TestTrue(TEXT("Assigning again keeps the override's node"), FindObjectNode() == ObjectNode && ObjectNode->GetObjectAsset().Get() == nullptr);
	TestTrue(TEXT("Clearing is undoable"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the object"), FindObjectNode() == ObjectNode && ObjectNode->GetObjectAsset().Get() == Material);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputObjectCompiledDataTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Object.UpdatesCompiledScripts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputObjectCompiledDataTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition(UMaterialInterface::StaticClass()));
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	TestTrue(TEXT("The input starts with an empty object override"), SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), nullptr));
	Fixture.System->RequestCompile(false);
	Fixture.System->WaitForCompilationComplete(false, false);

	const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), Fixture.Function);
	const UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture.Function, Aliased);
	const UNiagaraNodeInput* ObjectNode = OverridePin != nullptr && OverridePin->LinkedTo.Num() == 1 ? Cast<UNiagaraNodeInput>(OverridePin->LinkedTo[0]->GetOwningNode()) : nullptr;
	if (!TestNotNull(TEXT("The input has an object override"), ObjectNode))
	{
		return false;
	}

	const UNiagaraScript* Script = Fixture.System->GetSystemSpawnScript();
	const FName ReadName = ObjectNode->Input.GetName();
	const auto FindCompiledObject = [Script, ReadName]() -> const FNiagaraScriptUObjectCompileInfo*
	{
		return Script->GetCachedDefaultUObjects().FindByPredicate([ReadName](const FNiagaraScriptUObjectCompileInfo& Info) { return Info.Variable.GetName() == ReadName; });
	};
	if (!TestNotNull(TEXT("The compiled script reads the object input"), FindCompiledObject()))
	{
		return false;
	}

	UMaterialInterface* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	const TSharedPtr<const FNiagaraScriptRuntimeData> RuntimeBefore = Fixture.System->GetScriptRuntimeData(nullptr, *Script);
	const auto CountReinitializations = [&Fixture](TFunctionRef<void()> Edit)
	{
		const uint32 RevisionBefore = Fixture.System->GetInstanceRevision();
		Edit();
		return Fixture.System->GetInstanceRevision() - RevisionBefore;
	};
	const uint32 AssignRevisions = CountReinitializations([this, &Fixture, &Input, Material]() { TestTrue(TEXT("An object is assigned without a view"), SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), Material)); });
	TestTrue(TEXT("Assigning without a view advances the instance revision"), AssignRevisions > 0);
	TestTrue(TEXT("The compiled script takes the object without a recompile"), FindCompiledObject()->Object == Material);
	TestTrue(TEXT("The runtime data is rebuilt for the object"), Fixture.System->GetScriptRuntimeData(nullptr, *Script) != RuntimeBefore);
	const uint32 ResetRevisions = CountReinitializations([this, &Fixture, &Input]() { TestTrue(TEXT("The input resets without a view"), ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input))); });
	TestTrue(TEXT("Resetting without a view advances the instance revision"), ResetRevisions > 0);
	TestTrue(TEXT("The compiled script takes the default back"), FindCompiledObject()->Object == nullptr);

	Fixture.InitializeModel();
	UNiagaraStackFunctionInput* StackInput = Fixture.FindStackInput();
	if (!TestNotNull(TEXT("The view shows the input"), StackInput))
	{
		return false;
	}
	StackInput->SetObjectAssetValue(Material);
	TestTrue(TEXT("Assigning through the stack reaches the compiled script"), FindCompiledObject()->Object == Material);
	StackInput->Reset();
	TestTrue(TEXT("Resetting through the stack reaches the compiled script"), FindCompiledObject()->Object == nullptr);

	const TSharedPtr<FNiagaraSystemViewModel> FirstModel = Fixture.Model;
	ON_SCOPE_EXIT
	{
		FirstModel->Cleanup();
	};
	Fixture.InitializeModel();
	TestEqual(TEXT("Assigning with two views open advances the instance revision as often as without one"), CountReinitializations([&Fixture, &Input, Material]() { SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), Material); }), AssignRevisions);
	TestEqual(TEXT("Resetting with two views open advances the instance revision as often as without one"), CountReinitializations([&Fixture, &Input]() { ResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input)); }), ResetRevisions);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputResetToBaseTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.ResetToBase", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputResetToBaseTest::RunTest(const FString& Parameters)
{
	FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer Transactions;
	TStrongObjectPtr<UNiagaraEmitter> Parent(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	Parent->bIsInheritable = true;
	UNiagaraGraph* ParentGraph = CastChecked<UNiagaraScriptSource>(Parent->GetLatestEmitterData()->GraphSource)->NodeGraph;
	const FNiagaraVariable Target(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.ResetToBase"));
	UNiagaraNodeAssignment* ParentModule = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ Target }, *ParentGraph->FindOutputNode(ENiagaraScriptUsage::ParticleSpawnScript), INDEX_NONE, { TEXT("1.0") });
	if (!TestNotNull(TEXT("The parent has the module"), ParentModule))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Parent.Get()));
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
	};
	const FVersionedNiagaraEmitter Child = System->GetEmitterHandle(0).GetInstance();
	if (!TestTrue(TEXT("The system's emitter inherits from the parent"), Child.GetEmitterData() != nullptr && Child.GetEmitterData()->GetParent().Emitter == Parent.Get()))
	{
		return false;
	}
	UNiagaraGraph* ChildGraph = CastChecked<UNiagaraScriptSource>(Child.GetEmitterData()->GraphSource)->NodeGraph;
	TArray<UNiagaraNodeAssignment*> ChildModules;
	ChildGraph->GetNodesOfClass(ChildModules);
	UNiagaraNodeAssignment* const* ChildModule = ChildModules.FindByPredicate([ParentModule](const UNiagaraNodeAssignment* Module) { return Module->NodeGuid == ParentModule->NodeGuid; });
	if (!TestNotNull(TEXT("The child has the inherited module"), ChildModule))
	{
		return false;
	}

	const FNiagaraVariableBase Input(Target.GetType(), FNiagaraParameterHandle::CreateModuleParameterHandle(Target.GetName()).GetParameterHandleString());
	int32 Broadcasts = 0;
	const FDelegateHandle Handle = OnInputValueChanged().AddLambda([&Broadcasts](UNiagaraSystem&, const FNiagaraScriptCallInputHandle&) { ++Broadcasts; });
	ON_SCOPE_EXIT
	{
		OnInputValueChanged().Remove(Handle);
	};

	Transactions.Reset();
	TestFalse(TEXT("An input matching the parent cannot reset to it"), CanResetInputToBase(*System, FindInputOf(*System, **ChildModule, Input)));
	TestFalse(TEXT("An input matching the parent is not reset"), ResetInputToBase(*System, FindInputOf(*System, **ChildModule, Input)));
	TestFalse(TEXT("The parent's own module has no parent to reset to"), Private::CanResetInputToBase(*ParentModule, Input));
	TestEqual(TEXT("Refusals do not broadcast"), Broadcasts, 0);
	TestEqual(TEXT("Refusals leave no undo entry"), Transactions.GetQueueLength(), 0);

	const FNiagaraFloat Changed(5.0f);
	TestTrue(TEXT("The child's input is changed"), SetLocalInputValue(*System, FindInputOf(*System, **ChildModule, Input), FConstStructView::Make(Changed)));
	Transactions.Reset();
	Broadcasts = 0;
	TestTrue(TEXT("A changed input can reset to the parent"), CanResetInputToBase(*System, FindInputOf(*System, **ChildModule, Input)));
	TestTrue(TEXT("The input resets to the parent"), ResetInputToBase(*System, FindInputOf(*System, **ChildModule, Input)));
	TestFalse(TEXT("The reset input matches the parent"), CanResetInputToBase(*System, FindInputOf(*System, **ChildModule, Input)));
	TestEqual(TEXT("The reset broadcasts once"), Broadcasts, 1);
	TestEqual(TEXT("The reset is one undo entry"), Transactions.GetQueueLength(), 1);
	TestTrue(TEXT("Undo succeeds"), Transactions.Undo());
	TestTrue(TEXT("Undo restores the child's change"), CanResetInputToBase(*System, FindInputOf(*System, **ChildModule, Input)));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraCurveInputResetToBaseTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.ResetCurveToBase", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraCurveInputResetToBaseTest::RunTest(const FString& Parameters)
{
	FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer Transactions;
	TStrongObjectPtr<UNiagaraEmitter> Parent(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	Parent->bIsInheritable = true;
	UNiagaraGraph* ParentGraph = CastChecked<UNiagaraScriptSource>(Parent->GetLatestEmitterData()->GraphSource)->NodeGraph;
	UNiagaraNodeAssignment* ParentModule = NiagaraAssetOperationsTests::AddAssignment(*ParentGraph->FindOutputNode(ENiagaraScriptUsage::ParticleSpawnScript), FName("Particles.CurveHost"));
	if (!TestNotNull(TEXT("The parent has the module"), ParentModule))
	{
		return false;
	}
	UNiagaraDataInterfaceCurve* ParentCurve = CastChecked<UNiagaraDataInterfaceCurve>(NiagaraAssetOperationsTests::AddCurveInput(*ParentModule, "Curve")->GetDataInterface());
	ParentCurve->Curve.Reset();
	ParentCurve->Curve.AddKey(0.0f, 2.0f);
	ParentCurve->Curve.AddKey(1.0f, 3.0f);
	ParentCurve->UpdateLUT();

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Parent.Get()));
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
	};
	const FVersionedNiagaraEmitter Child = System->GetEmitterHandle(0).GetInstance();
	UNiagaraGraph* ChildGraph = CastChecked<UNiagaraScriptSource>(Child.GetEmitterData()->GraphSource)->NodeGraph;
	TArray<UNiagaraNodeAssignment*> ChildModules;
	ChildGraph->GetNodesOfClass(ChildModules);
	UNiagaraNodeAssignment* const* ChildModule = ChildModules.FindByPredicate([ParentModule](const UNiagaraNodeAssignment* Module) { return Module->NodeGuid == ParentModule->NodeGuid; });
	if (!TestNotNull(TEXT("The child has the inherited module"), ChildModule))
	{
		return false;
	}
	const auto FindChildCurve = [ChildModule]() -> UNiagaraDataInterfaceCurve*
	{
		const UEdGraphPin* Override = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(**ChildModule, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle("Curve"), *ChildModule));
		const UNiagaraNodeInput* InputNode = Override != nullptr && Override->LinkedTo.Num() == 1 ? Cast<UNiagaraNodeInput>(Override->LinkedTo[0]->GetOwningNode()) : nullptr;
		return InputNode != nullptr ? Cast<UNiagaraDataInterfaceCurve>(InputNode->GetDataInterface()) : nullptr;
	};
	UNiagaraDataInterfaceCurve* ChildCurve = FindChildCurve();
	if (!TestNotNull(TEXT("The child has the inherited curve"), ChildCurve))
	{
		return false;
	}
	TestTrue(TEXT("The child's curve starts as the parent's"), ChildCurve->Equals(ParentCurve));

	ChildCurve->Modify();
	ChildCurve->Curve.Reset();
	ChildCurve->Curve.AddKey(0.0f, 7.0f);
	ChildCurve->UpdateLUT();
	ChildGraph->NotifyGraphChanged();
	const FNiagaraVariableBase Input(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FNiagaraParameterHandle::CreateModuleParameterHandle("Curve").GetParameterHandleString());
	// The curve is an override the test adds to an assignment, which declares no such input, so the call does not list it.
	const FNiagaraScriptCallInputHandle CurveInput = Private::MakeInputHandle(Private::MakeScriptCallHandle(*System, **ChildModule), Input);
	TestTrue(TEXT("A changed curve can reset to the parent"), CanResetInputToBase(*System, CurveInput));
	TestTrue(TEXT("The curve resets to the parent"), ResetInputToBase(*System, CurveInput));
	ChildCurve = FindChildCurve();
	if (TestNotNull(TEXT("The reset child has a curve"), ChildCurve))
	{
		TestEqual(TEXT("The reset curve has the parent's keys"), ChildCurve->Curve.GetNumKeys(), 2);
		TestTrue(TEXT("The reset curve matches the parent's"), ChildCurve->Equals(ParentCurve));
	}
	TestFalse(TEXT("A curve reset to the parent cannot reset again"), CanResetInputToBase(*System, CurveInput));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraStackCurveResetToOverriddenBaseTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Stack.ResetCurveToParentOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraStackCurveResetToOverriddenBaseTest::RunTest(const FString& Parameters)
{
	TestStackCurveResetToBase(*this, true);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraStackCurveResetToDefaultBaseTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Stack.ResetCurveToParentDefault", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraStackCurveResetToDefaultBaseTest::RunTest(const FString& Parameters)
{
	TestStackCurveResetToBase(*this, false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputObjectResetStateTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Object.RefreshesResetStateOnEveryEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputObjectResetStateTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition(UMaterialInterface::StaticClass()));
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	TestTrue(TEXT("The input starts with an empty object override"), SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), nullptr));

	// Two views of one system each hold an entry for the input.
	Fixture.InitializeModel();
	UNiagaraStackFunctionInput* First = Fixture.FindStackInput();
	const TSharedPtr<FNiagaraSystemViewModel> FirstModel = Fixture.Model;
	ON_SCOPE_EXIT
	{
		FirstModel->Cleanup();
	};
	Fixture.InitializeModel();
	UNiagaraStackFunctionInput* Second = Fixture.FindStackInput();
	if (!TestNotNull(TEXT("The first view shows the input"), First) || !TestNotNull(TEXT("The second view shows the input"), Second) || !TestTrue(TEXT("The views hold separate entries"), First != Second))
	{
		return false;
	}

	TestFalse(TEXT("An empty object input cannot reset in the first view"), First->CanReset());
	TestFalse(TEXT("An empty object input cannot reset in the second view"), Second->CanReset());
	First->SetObjectAssetValue(UMaterial::GetDefaultMaterial(MD_Surface));
	TestTrue(TEXT("Assigning an asset lets the editing entry reset"), First->CanReset());
	TestTrue(TEXT("The other entry sees the assignment without a refresh"), Second->CanReset());
	Second->Reset();
	TestFalse(TEXT("Resetting through the other entry clears the editing entry's reset state"), First->CanReset());
	TestFalse(TEXT("The reset entry cannot reset again"), Second->CanReset());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputObjectValueTypeTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.Object.RejectsNonObjectInput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputObjectValueTypeTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	if (!Fixture.Initialize())
	{
		return false;
	}

	const FNiagaraVariableBase Input = Fixture.GetInput();
	TestFalse(TEXT("A float input takes no object"), SetObjectInputValue(*Fixture.System, FindInputOf(*Fixture.System, *Fixture.Function, Input), UMaterial::GetDefaultMaterial(MD_Surface)));
	TestTrue(TEXT("The linked input is left as it was"), Fixture.Override.Get() != nullptr && Fixture.Override.Get()->LinkedTo.Num() == 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInputApplyDefaultsStaleValueTest, "Niagara.Editor.AssetOperations.Scripts.Inputs.ApplyDefaults.ReplacesStaleRapidIterationValue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInputApplyDefaultsStaleValueTest::RunTest(const FString& Parameters)
{
	FFixture Fixture(*this, FNiagaraTypeDefinition::GetFloatDef());
	UNiagaraScript* Script = Fixture.System->GetSystemSpawnScript();
	const FString CallName(TEXT("StaleValueModule"));
	const FNiagaraVariable Target(Fixture.Type, FName("System.StaleValueResult"));
	const FString AliasedInputName = FString::Printf(TEXT("%s.%s"), *CallName, *Target.GetName().ToString());
	const FNiagaraVariable StaleParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(FString(), Script->GetUsage(), *AliasedInputName, Fixture.Type);
	Script->RapidIterationParameters.SetParameterValue<FNiagaraFloat>(FNiagaraFloat(99.0f), StaleParameter, true);

	const FNiagaraFloat EntryValue(5.0f);
	FSetParametersEntry Entry;
	Entry.Target = Target;
	Entry.Value = FNiagaraVariant(&EntryValue, sizeof(EntryValue));
	FAddSetParametersModuleOptions Options;
	Options.CallName = CallName;
	Options.bRequestCompile = false;
	UNiagaraNodeAssignment* Module = Cast<UNiagaraNodeAssignment>(NiagaraAssetOperationsTests::NodeOf(*Fixture.System, AddSetParametersModule(*Fixture.System, NiagaraAssetOperationsTests::StackOf(FNiagaraEmitterHandle(), Script->GetUsage(), Script->GetUsageId()), MakeArrayView(&Entry, 1), INDEX_NONE, Options)));
	if (!TestNotNull(TEXT("Set Parameters module is added without a view model"), Module))
	{
		return false;
	}

	const FNiagaraVariableBase Input(Fixture.Type, FNiagaraParameterHandle::CreateModuleParameterHandle(Target.GetName()).GetParameterHandleString());
	TestEqual(TEXT("The stale value was stored under the new call's input"), GetRapidParameter(*Module, Input, *Script).GetName(), StaleParameter.GetName());
	TestEqual(TEXT("Adding the module replaces the stale value with the entry's"), Script->RapidIterationParameters.GetParameterValue<FNiagaraFloat>(StaleParameter).Value, EntryValue.Value);
	TestFalse(TEXT("The new module's input is at its default"), CanResetInput(*Fixture.System, FindInputOf(*Fixture.System, *Module, Input)));
	return !HasAnyErrors();
}

BEGIN_DEFINE_SPEC(FNiagaraScriptInputRemovalSpec, "Niagara.Editor.AssetOperations.Scripts.InputRemoval", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<NiagaraScriptAssetOperationsTests::FFixture> Fixture;
END_DEFINE_SPEC(FNiagaraScriptInputRemovalSpec)

void FNiagaraScriptInputRemovalSpec::Define()
{
	using namespace NiagaraAssetOperationsTests;

	BeforeEach([this]()
	{
		Fixture = MakeUnique<NiagaraScriptAssetOperationsTests::FFixture>(*this, FNiagaraTypeDefinition::GetFloatDef());
		UNiagaraGraph* Graph = CastChecked<UNiagaraScriptSource>(Fixture->System->GetEmitterHandles()[0].GetEmitterData()->GraphSource)->NodeGraph;
		Fixture->Function = AddAssignment(*Graph->FindOutputNode(ENiagaraScriptUsage::EmitterSpawnScript), "Emitter.ModuleValue");
	});

	AfterEach([this]()
	{
		Fixture.Reset();
	});

	for (bool bSystemGraph : { false, true })
	{
		for (bool bWithView : { false, true })
		{
			const FString Name = FString::Printf(TEXT("%s input removal invalidates runtime data synchronously %s"), bSystemGraph ? TEXT("System") : TEXT("Emitter"), bWithView ? TEXT("with a view open") : TEXT("without a view"));
			It(Name, [this, bSystemGraph, bWithView]()
			{
				if (bWithView)
				{
					Fixture->InitializeModel();
				}
				UNiagaraGraph* EditedGraph = bSystemGraph ? CastChecked<UNiagaraScriptSource>(Fixture->System->GetSystemSpawnScript()->GetLatestSource())->NodeGraph.Get() : Fixture->Function->GetNiagaraGraph();
				UNiagaraNodeFunctionCall* EditedModule = bSystemGraph ? AddAssignment(*EditedGraph->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript), "System.GraphRemoval") : Fixture->Function;
				UNiagaraNodeInput* Curve = AddCurveInput(*EditedModule, "Curve");
				UEdGraphPin* Override = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*EditedModule, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle("Curve"), EditedModule));
				if (!TestNotNull(TEXT("Input override exists"), Override))
				{
					return;
				}

				Fixture->System->RequestCompile(false);
				Fixture->System->WaitForCompilationComplete(false, false);
				const TSharedPtr<const FNiagaraScriptRuntimeData> RuntimeBefore = Fixture->System->GetScriptRuntimeData(nullptr, *Fixture->System->GetSystemSpawnScript());
				if (!TestTrue(TEXT("Compiled runtime data is available"), RuntimeBefore.IsValid()))
				{
					return;
				}

				{
					const FScopedTransaction Transaction(NSLOCTEXT("NiagaraScriptAssetOperationsTests", "RemoveCurveNode", "Remove curve input"));
					FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
				}

				TestFalse(TEXT("DI node is removed"), EditedGraph->Nodes.Contains(Curve));
				const TSharedPtr<const FNiagaraScriptRuntimeData> RuntimeAfter = Fixture->System->GetScriptRuntimeData(nullptr, *Fixture->System->GetSystemSpawnScript());
				TestTrue(TEXT("Input removal invalidates DI runtime data synchronously"), RuntimeAfter.IsValid() && RuntimeAfter != RuntimeBefore);
			});
		}
	}

	It("Removing a data interface input advances the instance revision as often with two views open as without one", [this]()
	{
		const auto CountRemovalReinitializations = [this](FName InputName)
		{
			AddCurveInput(*Fixture->Function, InputName);
			UEdGraphPin* Override = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture->Function, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle(InputName), Fixture->Function));
			if (!TestNotNull(TEXT("Input override exists"), Override))
			{
				return 0u;
			}
			const uint32 RevisionBefore = Fixture->System->GetInstanceRevision();
			FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
			return Fixture->System->GetInstanceRevision() - RevisionBefore;
		};
		const uint32 WithoutView = CountRemovalReinitializations("FirstCurve");
		TestTrue(TEXT("Removal without a view advances the instance revision"), WithoutView > 0);

		Fixture->InitializeModel();
		const TSharedPtr<FNiagaraSystemViewModel> FirstModel = Fixture->Model;
		ON_SCOPE_EXIT
		{
			FirstModel->Cleanup();
		};
		Fixture->InitializeModel();
		TestEqual(TEXT("Removal with two views open advances the instance revision as often"), CountRemovalReinitializations("SecondCurve"), WithoutView);
	});

	It("Recursive input removal completes once after all nested nodes are removed", [this]()
	{
		Fixture->InitializeModel();
		TSharedPtr<FNiagaraScratchPadScriptViewModel> DynamicScript = Fixture->Model->GetScriptScratchPadViewModel()->CreateNewScript(ENiagaraScriptUsage::DynamicInput, ENiagaraScriptUsage::EmitterSpawnScript, FNiagaraTypeDefinition::GetFloatDef());
		if (!TestTrue(TEXT("Dynamic script authoring succeeds"), DynamicScript.IsValid()))
		{
			return;
		}

		const FNiagaraParameterHandle Input = FNiagaraParameterHandle::CreateModuleParameterHandle(Fixture->Function->GetAssignmentTargets()[0].GetName());
		const FNiagaraParameterHandle AliasedInput = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Input, Fixture->Function);
		UEdGraphPin& Override = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Fixture->Function, AliasedInput, FNiagaraTypeDefinition::GetFloatDef(), FGuid(), FGuid());
		UNiagaraNodeFunctionCall* DynamicNode = nullptr;
		FNiagaraStackGraphUtilities::SetDynamicInputForFunctionInput(Override, DynamicScript->GetOriginalScript(), DynamicNode);
		if (!TestNotNull(TEXT("Dynamic input authoring succeeds"), DynamicNode))
		{
			return;
		}

		// Retained overrides can outlive their inputs in the source script.
		UNiagaraNodeInput* FirstCurve = AddCurveInput(*DynamicNode, "FirstCurve");
		UNiagaraNodeInput* SecondCurve = AddCurveInput(*DynamicNode, "SecondCurve");
		int32 Completions = 0;
		const FDelegateHandle CompletionHandle = UE::Niagara::AssetOperations::OnDataInterfacesRemoved().AddLambda([this, DynamicNode, FirstCurve, SecondCurve, &Completions](const UNiagaraGraph& ChangedGraph, const TArray<UNiagaraDataInterface*>& RemovedDataInterfaces)
		{
			if (&ChangedGraph != Fixture->Function->GetNiagaraGraph())
			{
				return;
			}

			++Completions;
			TestTrue(TEXT("Notification contains exactly both nested DIs"), RemovedDataInterfaces.Num() == 2 && RemovedDataInterfaces.Contains(FirstCurve->GetDataInterface()) && RemovedDataInterfaces.Contains(SecondCurve->GetDataInterface()));
			TestFalse(TEXT("Completion runs after the dynamic input leaves the graph"), Fixture->Function->GetNiagaraGraph()->Nodes.Contains(DynamicNode));
			TestFalse(TEXT("Completion runs after the first DI leaves the graph"), Fixture->Function->GetNiagaraGraph()->Nodes.Contains(FirstCurve));
			TestFalse(TEXT("Completion runs after the second DI leaves the graph"), Fixture->Function->GetNiagaraGraph()->Nodes.Contains(SecondCurve));
		});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnDataInterfacesRemoved().Remove(CompletionHandle);
		};
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraScriptAssetOperationsTests", "RemoveNestedInput", "Remove dynamic input"));
			FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(Override);
			TestEqual(TEXT("Recursive input removal completes once before returning"), Completions, 1);
		}

		TestTrue(TEXT("Recursive removal is undoable"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the dynamic input and nested DIs"), Fixture->Function->GetNiagaraGraph()->Nodes.Contains(DynamicNode) && Fixture->Function->GetNiagaraGraph()->Nodes.Contains(FirstCurve) && Fixture->Function->GetNiagaraGraph()->Nodes.Contains(SecondCurve));
	});

	It("Script updates notify when removing obsolete input overrides", [this]()
	{
		Fixture->InitializeModel();
		if (!TestNotNull(TEXT("Assignment has a function script"), Fixture->Function->FunctionScript.Get()))
		{
			return;
		}

		// An override can remain after its input has been removed from the script.
		UNiagaraNodeInput* Curve = AddCurveInput(*Fixture->Function, "ObsoleteCurve");
		int32 Notifications = 0;
		const FDelegateHandle RemovalHandle = UE::Niagara::AssetOperations::OnDataInterfacesRemoved().AddLambda([this, Curve, &Notifications](const UNiagaraGraph& ChangedGraph, const TArray<UNiagaraDataInterface*>& RemovedDataInterfaces)
		{
			TestTrue(TEXT("Script update identifies its graph"), &ChangedGraph == Fixture->Function->GetNiagaraGraph());
			TestTrue(TEXT("Script update reports the removed DI"), RemovedDataInterfaces == TArray<UNiagaraDataInterface*>{Curve->GetDataInterface()});
			TestFalse(TEXT("Notification follows node removal"), Fixture->Function->GetNiagaraGraph()->Nodes.Contains(Curve));
			++Notifications;
		});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnDataInterfacesRemoved().Remove(RemovalHandle);
		};
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraScriptAssetOperationsTests", "UpdateInputOverrides", "Update input overrides"));
			FNiagaraScriptVersionUpgradeContext UpgradeContext;
			UpgradeContext.ConstantResolver = FCompileConstantResolver(Fixture->System->GetEmitterHandles()[0].GetInstance(), ENiagaraScriptUsage::EmitterSpawnScript);
			Fixture->Function->UpdateOverridePins(UpgradeContext);
		}

		TestEqual(TEXT("Script update publishes once for its obsolete override"), Notifications, 1);
		TestTrue(TEXT("Script update remains undoable"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the removed curve"), Fixture->Function->GetNiagaraGraph()->Nodes.Contains(Curve));
	});

	It("Input removal publishes without a view model and ignores unrelated or cleaned views", [this]()
	{
		UNiagaraNodeInput* Curve = AddCurveInput(*Fixture->Function, "Curve");
		UEdGraphPin* Override = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Fixture->Function, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle("Curve"), Fixture->Function));
		if (!TestNotNull(TEXT("Input override exists"), Override))
		{
			return;
		}

		TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Fixture->Source.Get()));
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		TSharedRef<FNiagaraSystemViewModel> OtherModel = MakeShared<FNiagaraSystemViewModel>();
		OtherModel->Initialize(*OtherSystem, Options);
		int32 OtherRefreshes = 0;
		const FDelegateHandle OtherHandle = OtherModel->GetCurveSelectionViewModel()->OnRefreshed().AddLambda([&OtherRefreshes]()
		{
			++OtherRefreshes;
		});
		int32 Notifications = 0;
		const FDelegateHandle RemovalHandle = UE::Niagara::AssetOperations::OnDataInterfacesRemoved().AddLambda([this, Curve, &Notifications](const UNiagaraGraph& ChangedGraph, const TArray<UNiagaraDataInterface*>& RemovedDataInterfaces)
		{
			TestTrue(TEXT("Notification identifies the edited graph"), &ChangedGraph == Fixture->Function->GetNiagaraGraph());
			++Notifications;
			TestTrue(TEXT("Notification reports the removed DI"), RemovedDataInterfaces == TArray<UNiagaraDataInterface*>{Curve->GetDataInterface()});
		});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnDataInterfacesRemoved().Remove(RemovalHandle);
			OtherModel->GetCurveSelectionViewModel()->OnRefreshed().Remove(OtherHandle);
			OtherModel->Cleanup();
		};

		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestEqual(TEXT("Native input removal publishes without an owning view model"), Notifications, 1);
		TestEqual(TEXT("Unrelated view ignores input removal"), OtherRefreshes, 0);
		TestFalse(TEXT("Input node is removed"), Fixture->Function->GetNiagaraGraph()->Nodes.Contains(Curve));
		Fixture->InitializeModel();
		TestTrue(TEXT("Matching view subscribes"), UE::Niagara::AssetOperations::OnDataInterfacesRemoved().IsBoundToObject(Fixture->Model.Get()));
		int32 MatchingRefreshes = 0;
		const FDelegateHandle MatchingHandle = Fixture->Model->GetCurveSelectionViewModel()->OnRefreshed().AddLambda([&MatchingRefreshes]()
		{
			++MatchingRefreshes;
		});
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestEqual(TEXT("Empty removal does not refresh the matching view"), MatchingRefreshes, 0);
		const FNiagaraVariableBase LinkedCurve(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), "User.LinkedCurve");
		FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(*Override, LinkedCurve, {LinkedCurve});
		TestEqual(TEXT("Linked parameter creates a value node"), Override->LinkedTo.Num(), 1);
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestTrue(TEXT("Non-DI value node is removed"), Override->LinkedTo.IsEmpty());
		TestEqual(TEXT("Non-DI removal does not refresh the matching view"), MatchingRefreshes, 0);
		Fixture->Model->GetCurveSelectionViewModel()->OnRefreshed().Remove(MatchingHandle);
		Fixture->Model->Cleanup();
		TestFalse(TEXT("Cleaned view unsubscribes"), UE::Niagara::AssetOperations::OnDataInterfacesRemoved().IsBoundToObject(Fixture->Model.Get()));
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestEqual(TEXT("Empty and non-DI removals publish no DI events"), Notifications, 1);
		TestEqual(TEXT("Unrelated view remains unchanged"), OtherRefreshes, 0);
	});
}

#endif
