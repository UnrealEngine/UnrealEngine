// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraParameterPanelTypes.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraParameterPanelViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNiagaraUserParameterRenameTest, "System.Plugins.Niagara.Editor.UserParameterRename", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNiagaraUserParameterRenameTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Case : { TEXT("Editor"), TEXT("Scoped"), TEXT("Merge") })
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNiagaraUserParameterRenameTest::RunTest(const FString& Parameters)
{
	const FNiagaraVariable Original(FNiagaraTypeDefinition::GetFloatDef(), FName("User.RenameSource"));
	const FNiagaraVariable Renamed(Original.GetType(), FName("User.RenameDestination"));
	const FNiagaraVariable Unrelated(Original.GetType(), FName("User.Unrelated"));
	TStrongObjectPtr<UNiagaraEmitter> Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Source.Get()));
	FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Source, Source->GetExposedVersion().VersionGuid);
	System->GetExposedParameters().AddParameter(Original);
	System->GetExposedParameters().AddParameter(Unrelated);
	TSharedPtr<FNiagaraSystemViewModel> Model;
	TSharedPtr<FNiagaraSystemToolkitParameterPanelViewModel> Panel;
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		if (Panel.IsValid())
		{
			Panel->Cleanup();
		}
		if (Model.IsValid())
		{
			Model->Cleanup();
		}
	};

	TArray<UNiagaraScript*> Scripts{ System->GetSystemSpawnScript() };
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		Scripts.Add(Handle.GetEmitterData()->UpdateScriptProps.Script);
	}

	TArray<UNiagaraGraph*> Graphs;
	TArray<UEdGraphPin*> Reads;
	for (UNiagaraScript* Script : Scripts)
	{
		UNiagaraScriptSource* ScriptSource = Cast<UNiagaraScriptSource>(Script->GetLatestSource());
		if (!TestNotNull(TEXT("Script has an editable source"), ScriptSource))
		{
			return false;
		}

		UNiagaraGraph* Graph = ScriptSource->NodeGraph;
		UNiagaraNodeOutput* Output = Graph->FindOutputNode(Script->GetUsage());
		if (!TestNotNull(TEXT("Script has its expected output"), Output))
		{
			return false;
		}

		const FName Destination = UNiagaraScript::IsParticleScript(Script->GetUsage()) ? FName("Particles.RenameResult") : FName("System.RenameResult");
		const FNiagaraVariable Write(Original.GetType(), Destination);
		UNiagaraNodeAssignment* Assignment = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ Write }, *Output, INDEX_NONE, { TEXT("0.0") });
		if (!TestNotNull(TEXT("Stack authoring creates an assignment"), Assignment))
		{
			return false;
		}

		const FNiagaraParameterHandle Input(FName(*(FString(TEXT("Module.")) + Write.GetName().ToString())));
		const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Input, Assignment);
		UEdGraphPin& Override = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Assignment, Aliased, Original.GetType(), FGuid(), FGuid());
		FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(Override, Original, { Original });
		UEdGraphPin* Read = FNiagaraStackGraphUtilities::GetLinkedValueHandleForFunctionInput(Override);
		if (!TestNotNull(TEXT("Assignment has a connected user-parameter read"), Read))
		{
			return false;
		}

		Graph->AddParameter(Unrelated);
		Graphs.Add(Graph);
		Reads.Add(Read);
	}

	if (Parameters == TEXT("Merge"))
	{
		Graphs[1]->AddParameter(Renamed);
	}

	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	System->WaitForCompilationComplete(false, false);
	TArray<FGuid> ChangeIds;
	for (UNiagaraGraph* Graph : Graphs)
	{
		TestTrue(TEXT("Original parameter metadata exists before replacement"), Graph->HasVariable(Original));
		ChangeIds.Add(Graph->GetChangeID());
	}

	const TOptional<FNiagaraVariableMetaData> DestinationMetadata = Graphs[1]->GetMetaData(Renamed);
	if (Parameters == TEXT("Editor"))
	{
		Panel = MakeShared<FNiagaraSystemToolkitParameterPanelViewModel>(Model.ToSharedRef());
		Panel->Init({});
		FNiagaraParameterPanelItem Item;
		Item.ScriptVariable = FNiagaraEditorUtilities::UserParameters::GetScriptVariableForUserParameter(Original, *System);
		if (!TestNotNull(TEXT("User parameter has editor metadata"), Item.ScriptVariable))
		{
			return false;
		}

		Panel->RenameParameter(Item, Renamed.GetName());
	}
	else
	{
		System->GetExposedParameters().AddParameter(Renamed);
		const FNiagaraEditorUtilities::FNiagaraActionScopeConfig Scope(System->GetEmitterHandle(0).GetId());
		FNiagaraEditorUtilities::UserParameters::ReplaceUserParameterReferences(Model.ToSharedRef(), Original, Renamed, Scope);
	}

	for (int32 Index = 0; Index < Graphs.Num(); ++Index)
	{
		const bool bChanged = Parameters == TEXT("Editor") || Index == 1;
		TestEqual(TEXT("Read pin respects the requested rename scope"), Reads[Index]->PinName, bChanged ? Renamed.GetName() : Original.GetName());
		TestEqual(TEXT("Original graph metadata respects the requested rename scope"), Graphs[Index]->HasVariable(Original), !bChanged);
		TestEqual(TEXT("Destination graph metadata respects the requested rename scope"), Graphs[Index]->HasVariable(Renamed), bChanged);
		TestEqual(TEXT("Compile change ID changes only for affected graphs"), Graphs[Index]->GetChangeID() != ChangeIds[Index], bChanged);
		TestTrue(TEXT("Unrelated graph parameter is preserved"), Graphs[Index]->HasVariable(Unrelated));
	}

	if (Parameters == TEXT("Merge"))
	{
		const TOptional<FNiagaraVariableMetaData> Metadata = Graphs[1]->GetMetaData(Renamed);
		if (TestTrue(TEXT("Existing destination metadata remains available"), DestinationMetadata.IsSet() && Metadata.IsSet()))
		{
			TestEqual(TEXT("Merging preserves the destination parameter identity"), Metadata->GetVariableGuid(), DestinationMetadata->GetVariableGuid());
		}
	}

	if (Parameters == TEXT("Editor"))
	{
		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("Compilation does not restore the original user parameter"), System->GetExposedParameters().IndexOf(Original) == INDEX_NONE);
		TestTrue(TEXT("Renamed user parameter remains exposed"), System->GetExposedParameters().IndexOf(Renamed) != INDEX_NONE);
		TestTrue(TEXT("Unrelated user parameter remains exposed"), System->GetExposedParameters().IndexOf(Unrelated) != INDEX_NONE);
		TestTrue(TEXT("Undo editor rename succeeds"), GEditor->UndoTransaction());
		for (int32 Index = 0; Index < Graphs.Num(); ++Index)
		{
			TestEqual(TEXT("Undo restores each read pin"), Reads[Index]->PinName, Original.GetName());
			TestTrue(TEXT("Undo restores original graph metadata"), Graphs[Index]->HasVariable(Original));
			TestFalse(TEXT("Undo removes renamed graph metadata"), Graphs[Index]->HasVariable(Renamed));
		}

		TestTrue(TEXT("Redo editor rename succeeds"), GEditor->RedoTransaction());
		for (int32 Index = 0; Index < Graphs.Num(); ++Index)
		{
			TestEqual(TEXT("Redo restores each renamed read pin"), Reads[Index]->PinName, Renamed.GetName());
			TestFalse(TEXT("Redo removes original graph metadata"), Graphs[Index]->HasVariable(Original));
			TestTrue(TEXT("Redo restores renamed graph metadata"), Graphs[Index]->HasVariable(Renamed));
		}
	}

	return !HasAnyErrors();
}

#endif
