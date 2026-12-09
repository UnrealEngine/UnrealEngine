// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraClipboard.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/SharedStruct.h"
#include "StructUtils/StructView.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

namespace NiagaraStackFunctionInputTests
{
	class FFixture
	{
	public:
		explicit FFixture(FAutomationTestBase& InTest)
			: Test(InTest)
		{
		}

		~FFixture()
		{
			if (Model.IsValid())
			{
				System->KillAllActiveCompilations();
				Model->Cleanup();
			}
		}

		bool Initialize(const FNiagaraTypeDefinition& Type)
		{
			Emitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
			UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Emitter->GetLatestEmitterData()->GraphSource);
			if (!Test.TestNotNull(TEXT("Fixture script source"), Source) || !Test.TestNotNull(TEXT("Fixture graph"), Source->NodeGraph.Get()))
			{
				return false;
			}

			UNiagaraNodeOutput* Output = Source->NodeGraph->FindOutputNode(ENiagaraScriptUsage::EmitterSpawnScript);
			if (!Test.TestNotNull(TEXT("Fixture emitter spawn output"), Output))
			{
				return false;
			}

			const TArray<FNiagaraVariable> Variables = { FNiagaraVariable(Type, "Emitter.StructAdoptionValue") };
			FString DefaultString;
			if (!Test.TestTrue(TEXT("Input type supports a pin default"), GetDefault<UEdGraphSchema_Niagara>()->TryGetPinDefaultValueFromNiagaraVariable(Variables[0], DefaultString)))
			{
				return false;
			}

			const TArray<FString> Defaults = { DefaultString };
			UNiagaraNodeAssignment* Assignment = FNiagaraStackGraphUtilities::AddParameterModuleToStack(Variables, *Output, INDEX_NONE, Defaults);
			if (!Test.TestNotNull(TEXT("Fixture assignment module"), Assignment))
			{
				return false;
			}

			ModuleId = Assignment->NodeGuid;
			System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
			if (!Test.TestEqual(TEXT("Fixture system owns one emitter"), System->GetEmitterHandles().Num(), 1))
			{
				return false;
			}

			TArray<UNiagaraScript*> Scripts;
			System->GetEmitterHandles()[0].GetEmitterData()->GetScripts(Scripts, false);
			Scripts.Add(System->GetSystemSpawnScript());
			Scripts.Add(System->GetSystemUpdateScript());
			for (UNiagaraScript* Script : Scripts)
			{
				if (!Test.TestNotNull(TEXT("Fixture script"), Script))
				{
					return false;
				}

				UNiagaraScriptSource* ScriptSource = Cast<UNiagaraScriptSource>(Script->GetLatestSource());
				if (!Test.TestNotNull(TEXT("Every fixture script has a source"), ScriptSource)
					|| !Test.TestNotNull(TEXT("Every fixture source has a graph"), ScriptSource->NodeGraph.Get())
					|| !Test.TestNotNull(TEXT("Every fixture script has an output"), ScriptSource->NodeGraph->FindEquivalentOutputNode(Script->GetUsage(), Script->GetUsageId())))
				{
					return false;
				}
			}

			FNiagaraSystemViewModelOptions Options;
			Options.bCanAutoCompile = false;
			Options.bCanSimulate = false;
			Options.bCompileForEdit = false;
			Model = MakeShared<FNiagaraSystemViewModel>();
			Model->Initialize(*System, Options);
			if (!Test.TestEqual(TEXT("Fixture has one emitter"), Model->GetEmitterHandleViewModels().Num(), 1))
			{
				return false;
			}

			EmitterId = Model->GetEmitterHandleViewModels()[0]->GetId();
			return FindInput() != nullptr;
		}

		UNiagaraStackFunctionInput* FindInput()
		{
			TSharedPtr<FNiagaraEmitterHandleViewModel> Handle = Model->GetEmitterHandleViewModelById(EmitterId);
			if (!Test.TestTrue(TEXT("Fixture emitter identity resolves"), Handle.IsValid()))
			{
				return nullptr;
			}

			UNiagaraStackEntry* Root = Handle->GetEmitterStackViewModel()->GetRootEntry();
			if (!Test.TestNotNull(TEXT("Fixture stack root"), Root))
			{
				return nullptr;
			}

			TArray<UNiagaraStackModuleItem*> Modules;
			Root->GetUnfilteredChildrenOfType(Modules, true);
			TArray<UNiagaraStackFunctionInput*> Matches;
			for (UNiagaraStackModuleItem* Module : Modules)
			{
				if (Module->GetModuleNode().NodeGuid != ModuleId)
				{
					continue;
				}

				TArray<UNiagaraStackFunctionInput*> Inputs;
				Module->GetUnfilteredChildrenOfType(Inputs, true);
				for (UNiagaraStackFunctionInput* Input : Inputs)
				{
					if (Input->GetInputParameterHandle().GetName() == FName("Emitter.StructAdoptionValue"))
					{
						Matches.Add(Input);
					}
				}
			}

			return Test.TestEqual(TEXT("Exactly one fixture input"), Matches.Num(), 1) ? Matches[0] : nullptr;
		}

		UNiagaraStackFunctionInput* Rebuild()
		{
			Model->ResetStack();
			return FindInput();
		}

		bool HasValue(const FInstancedStruct& Expected)
		{
			UNiagaraStackFunctionInput* Input = FindInput();
			if (!Input)
			{
				return false;
			}

			const FConstSharedStruct Actual = Input->GetLocalValueStruct();
			return Test.TestTrue(TEXT("Input is local"), Input->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Local)
				&& Test.TestTrue(TEXT("Input payload type is preserved"), Actual.IsValid() && Actual.GetScriptStruct() == Expected.GetScriptStruct())
				&& Test.TestTrue(TEXT("Input payload matches expected value"), Expected.GetScriptStruct()->CompareScriptStruct(Actual.GetMemory(), Expected.GetMemory(), 0));
		}

	private:
		FAutomationTestBase& Test;
		TStrongObjectPtr<UNiagaraEmitter> Emitter;
		TStrongObjectPtr<UNiagaraSystem> System;
		TSharedPtr<FNiagaraSystemViewModel> Model;
		FGuid EmitterId;
		FGuid ModuleId;
	};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNiagaraStackLocalValueTest,
	"Niagara.Editor.StackFunctionInput.LocalValue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNiagaraStackLocalValueTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Case : { TEXT("Float.ValueLifecycle"), TEXT("Bool.ValueLifecycle"), TEXT("Enum.ValueLifecycle"),
		TEXT("Float.UndoRedo"), TEXT("Float.GroupedEdits"), TEXT("Float.GarbageCollection"),
		TEXT("Float.ClipboardRoundTrip"), TEXT("Float.ClipboardRefusal") })
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNiagaraStackLocalValueTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("Editor is available"), GEditor) || !TestFalse(TEXT("No external transaction is active"), GEditor->IsTransactionActive()))
	{
		return false;
	}

	FNiagaraTypeDefinition Type = FNiagaraTypeDefinition::GetFloatDef();
	if (Parameters.StartsWith(TEXT("Bool.")))
	{
		Type = FNiagaraTypeDefinition::GetBoolDef();
	}
	else if (Parameters.StartsWith(TEXT("Enum.")))
	{
		// Pin the native Niagara enum carrier contract without requiring a content asset.
		Type = FNiagaraTypeDefinition(StaticEnum<ENiagaraExecutionState>());
	}

	FInstancedStruct RetainedSnapshot;
	FInstancedStruct CommittedSnapshot;
	FInstancedStruct ExpectedRetainedValue;
	FConstSharedStruct RetainedSharedValue;
	{
		NiagaraStackFunctionInputTests::FFixture Fixture(*this);
		if (!Fixture.Initialize(Type))
		{
			return false;
		}

		UNiagaraStackFunctionInput* Input = Fixture.FindInput();
		if (!Input)
		{
			return false;
		}

		const FInstancedStruct DefaultValue(Type.GetScriptStruct());
		if (!Fixture.HasValue(DefaultValue))
		{
			return false;
		}

		FInstancedStruct EditedValue(Type.GetScriptStruct());
		if (Type == FNiagaraTypeDefinition::GetFloatDef())
		{
			EditedValue.GetMutable<FNiagaraFloat>().Value = 13.25f;
		}
		else if (Type == FNiagaraTypeDefinition::GetBoolDef())
		{
			EditedValue.GetMutable<FNiagaraBool>().SetValue(true);
		}
		else
		{
			EditedValue.GetMutable<FNiagaraInt32>().Value = static_cast<int32>(ENiagaraExecutionState::Inactive);
		}

		const FInstancedStruct ExpectedValue = EditedValue;
		RetainedSnapshot = FConstStructView(Input->GetLocalValueStruct());
		FInstancedStruct UncommittedValue(FConstStructView(Input->GetLocalValueStruct()));
		Type.GetScriptStruct()->CopyScriptStruct(UncommittedValue.GetMutableMemory(), EditedValue.GetMemory());
		TestTrue(TEXT("Changing a caller-owned snapshot does not commit"), Fixture.HasValue(DefaultValue));

		const bool bGrouped = Parameters.EndsWith(TEXT("GroupedEdits"));
		if (bGrouped)
		{
			Input->NotifyBeginLocalValueChange();
			FInstancedStruct IntermediateValue = EditedValue;
			IntermediateValue.GetMutable<FNiagaraFloat>().Value = 7.5f;
			Input->SetLocalValue(IntermediateValue);
		}

		Input->SetLocalValue(EditedValue);
		Input->SetLocalValue(EditedValue);
		RetainedSharedValue = Input->GetLocalValueStruct();
		TestTrue(TEXT("Repeated reads share the cached allocation"), RetainedSharedValue.GetMemory() == Input->GetLocalValueStruct().GetMemory());
		CommittedSnapshot = FConstStructView(RetainedSharedValue);
		ExpectedRetainedValue = ExpectedValue;
		if (bGrouped)
		{
			Input->NotifyEndLocalValueChange();
		}

		TestTrue(TEXT("Canonical value changes through setter"), Fixture.HasValue(ExpectedValue));
		TestTrue(TEXT("Earlier snapshot is unchanged by commit"), RetainedSnapshot == DefaultValue);
		Type.GetScriptStruct()->CopyScriptStruct(EditedValue.GetMutableMemory(), DefaultValue.GetMemory());
		TestTrue(TEXT("Setter does not retain caller storage"), Fixture.HasValue(ExpectedValue));
		if (!Fixture.Rebuild() || !Fixture.HasValue(ExpectedValue))
		{
			return false;
		}

		if (Parameters.Contains(TEXT("Clipboard")))
		{
			Input = Fixture.FindInput();
			if (!Input)
			{
				return false;
			}

			TStrongObjectPtr<UNiagaraClipboardContent> Clipboard(NewObject<UNiagaraClipboardContent>());
			FText Message;
			TestFalse(TEXT("Empty clipboard is refused"), Input->TestCanPasteWithMessage(Clipboard.Get(), Message));
			if (!TestTrue(TEXT("Local input supports copying"), Input->TestCanCopyWithMessage(Message)))
			{
				return false;
			}

			Input->Copy(Clipboard.Get());
			if (!TestTrue(TEXT("Copied input can be pasted"), Input->TestCanPasteWithMessage(Clipboard.Get(), Message)))
			{
				return false;
			}

			if (Parameters.EndsWith(TEXT("ClipboardRefusal")))
			{
				Input->Copy(Clipboard.Get());
				Message = FText::GetEmpty();
				TestFalse(TEXT("Multiple inputs cannot be pasted onto one input"), Input->TestCanPasteWithMessage(Clipboard.Get(), Message));
				TestFalse(TEXT("Rejected paste explains the reason"), Message.IsEmpty());
				TestTrue(TEXT("Clipboard checks leave the value unchanged"), Fixture.HasValue(ExpectedValue));
			}
			else
			{
				Input->Reset();
				TestTrue(TEXT("Reset changes the destination before paste"), Fixture.HasValue(DefaultValue));
				FText Warning;
				Input->Paste(Clipboard.Get(), Warning);
				TestTrue(TEXT("Pasting the copied value produces no warning"), Warning.IsEmpty());
				TestTrue(TEXT("Paste restores the copied value"), Fixture.HasValue(ExpectedValue));
				TestNotNull(TEXT("Pasted value can rebuild"), Fixture.Rebuild());
				TestTrue(TEXT("Pasted value persists after rebuilding"), Fixture.HasValue(ExpectedValue));
			}
		}
		else if (Parameters.EndsWith(TEXT("UndoRedo")) || bGrouped)
		{
			if (!TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction()))
			{
				return false;
			}

			TestTrue(TEXT("One undo restores original value"), Fixture.HasValue(DefaultValue));
			if (!TestTrue(TEXT("Redo succeeds"), GEditor->RedoTransaction()))
			{
				return false;
			}

			TestTrue(TEXT("Redo restores committed value"), Fixture.HasValue(ExpectedValue));
		}
		else if (Parameters.EndsWith(TEXT("GarbageCollection")))
		{
			CollectGarbage(RF_NoFlags);
			TestTrue(TEXT("Owned model value survives GC"), Fixture.HasValue(ExpectedValue));
			TestTrue(TEXT("Snapshot survives GC"), RetainedSnapshot == DefaultValue);
		}
		else
		{
			Input = Fixture.FindInput();
			if (!Input || !TestTrue(TEXT("Edited input can reset"), Input->CanReset()))
			{
				return false;
			}

			Input->Reset();
			TestTrue(TEXT("Reset restores default"), Fixture.HasValue(DefaultValue));
			TestNotNull(TEXT("Reset persists through stack rebuild"), Fixture.Rebuild());
			TestTrue(TEXT("Rebuilt input retains default"), Fixture.HasValue(DefaultValue));
		}
	}

	TestTrue(TEXT("Nondefault snapshot outlives its model with its value intact"), CommittedSnapshot == ExpectedRetainedValue);
	TestTrue(TEXT("Shared value outlives its model with its value intact"),
		RetainedSharedValue.IsValid() && RetainedSharedValue.GetScriptStruct() == ExpectedRetainedValue.GetScriptStruct()
		&& ExpectedRetainedValue.GetScriptStruct()->CompareScriptStruct(RetainedSharedValue.GetMemory(), ExpectedRetainedValue.GetMemory(), 0));
	return !HasAnyErrors();
}

#endif
