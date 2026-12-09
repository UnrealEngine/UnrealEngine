// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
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
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraParameterPanelViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNiagaraUserParameterRenameTest, "Niagara.Editor.UserParameterRename", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNiagaraUserParameterRenameTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Case : { TEXT("Editor"), TEXT("Scoped"), TEXT("Merge"), TEXT("Native"), TEXT("NativeNoTransaction"), TEXT("NativeComposed"), TEXT("NativeRemove"), TEXT("NativeRemoveComposed") })
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNiagaraUserParameterRenameTest::RunTest(const FString& Parameters)
{
	FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer Transactions;
	const bool bStartRenameTransaction = Parameters == TEXT("Native");
	const bool bComposeRename = Parameters == TEXT("NativeComposed");
	const bool bNativeRename = bStartRenameTransaction || bComposeRename || Parameters == TEXT("NativeNoTransaction");
	const bool bRenameAll = Parameters == TEXT("Editor") || bNativeRename;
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

	if (Parameters == TEXT("NativeRemove") || Parameters == TEXT("NativeRemoveComposed"))
	{
		const bool bCompose = Parameters == TEXT("NativeRemoveComposed");
		const int32 TransactionCount = Transactions.GetQueueLength();
		{
			const FScopedTransaction Outer(NSLOCTEXT("NiagaraUserParameterRenameTests", "RemoveUser", "Remove user parameter"), bCompose);
			TestTrue(TEXT("Native removal succeeds"), FNiagaraEditorUtilities::UserParameters::RemoveUserParameterFromSystem(*System, Original, false));
		}
		TestEqual(TEXT("Only the requested outer transaction is created"), Transactions.GetQueueLength(), TransactionCount + (bCompose ? 1 : 0));
		TestEqual(TEXT("Parameter removed"), System->GetExposedParameters().IndexOf(Original), INDEX_NONE);
		FNiagaraEditorUtilities::FNiagaraActionScopeConfig Config;
		Config.bIncludeSystem = true;
		Config.bIncludeEmitters = true;
		TestTrue(TEXT("Linked graph reads were repaired"), FNiagaraEditorUtilities::UserParameters::GetParameterMapGetNodesWithUserParameter(Model.ToSharedRef(), Original, Config).IsEmpty());
		if (bCompose)
		{
			TestTrue(TEXT("Undo composed removal"), Transactions.Undo());
			TestTrue(TEXT("Undo restores parameter"), System->GetExposedParameters().IndexOf(Original) != INDEX_NONE);
			TestEqual(TEXT("Undo restores all graph reads"), FNiagaraEditorUtilities::UserParameters::GetParameterMapGetNodesWithUserParameter(Model.ToSharedRef(), Original, Config).Num(), Graphs.Num());
		}
		return !HasAnyErrors();
	}

	const TOptional<FNiagaraVariableMetaData> DestinationMetadata = Graphs[1]->GetMetaData(Renamed);
	if (bNativeRename)
	{
		const int32 TransactionCount = Transactions.GetQueueLength();
		{
			const FScopedTransaction Outer(NSLOCTEXT("NiagaraUserParameterRenameTests", "RenameUser", "Rename user parameter"), bComposeRename);
			TestTrue(TEXT("Native rename succeeds"), FNiagaraEditorUtilities::UserParameters::RenameUserParameterForSystem(*System, Original, Renamed, bStartRenameTransaction));
		}
		const int32 ExpectedEntries = bStartRenameTransaction || bComposeRename ? 1 : 0;
		TestEqual(TEXT("Linked graph rename honors the requested undo policy"), Transactions.GetQueueLength(), TransactionCount + ExpectedEntries);
	}
	else if (Parameters == TEXT("Editor"))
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
		const bool bChanged = bRenameAll || Index == 1;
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

	if (bRenameAll)
	{
		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("Compilation does not restore the original user parameter"), System->GetExposedParameters().IndexOf(Original) == INDEX_NONE);
		TestTrue(TEXT("Renamed user parameter remains exposed"), System->GetExposedParameters().IndexOf(Renamed) != INDEX_NONE);
		TestTrue(TEXT("Unrelated user parameter remains exposed"), System->GetExposedParameters().IndexOf(Unrelated) != INDEX_NONE);
		if (Parameters == TEXT("NativeNoTransaction"))
		{
			return !HasAnyErrors();
		}
		TestTrue(TEXT("Undo editor rename succeeds"), Transactions.Undo());
		TestTrue(TEXT("Undo restores the expected exposed name"), System->GetExposedParameters().IndexOf(Original) != INDEX_NONE);
		TestEqual(TEXT("Undo clears the replaced exposed name"), System->GetExposedParameters().IndexOf(Renamed), INDEX_NONE);
		for (int32 Index = 0; Index < Graphs.Num(); ++Index)
		{
			TestEqual(TEXT("Undo restores each read pin"), Reads[Index]->PinName, Original.GetName());
			TestTrue(TEXT("Undo restores original graph metadata"), Graphs[Index]->HasVariable(Original));
			TestFalse(TEXT("Undo removes renamed graph metadata"), Graphs[Index]->HasVariable(Renamed));
		}

		TestTrue(TEXT("Redo editor rename succeeds"), Transactions.Redo());
		TestTrue(TEXT("Redo restores the expected exposed name"), System->GetExposedParameters().IndexOf(Renamed) != INDEX_NONE);
		TestEqual(TEXT("Redo clears the replaced exposed name"), System->GetExposedParameters().IndexOf(Original), INDEX_NONE);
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
