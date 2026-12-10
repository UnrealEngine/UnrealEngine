// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "Customizations/NiagaraFunctionCallNodeDetails.h"
#include "Editor.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraVersionMetaData.h"
#include "ScopedTransaction.h"
#include "Toolkits/NiagaraScriptToolkit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

TEST_CLASS_WITH_FLAGS(NiagaraScriptVersioningTests, "Niagara.Editor.Scripts.Versioning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	// UE-254384
	TEST_METHOD(ChangeVisibilityOfVersionNotOpenInGraph_IsUnappliedChangeAndUndoable)
	{
		ASSERT_THAT(IsNotNull(GEditor));
		FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer Transactions;

		TStrongObjectPtr<UNiagaraScript> OriginalScript(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transactional));
		OriginalScript->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptSource* ScriptSource = NewObject<UNiagaraScriptSource>(OriginalScript.Get(), NAME_None, RF_Transactional);
		ScriptSource->NodeGraph = NewObject<UNiagaraGraph>(ScriptSource, NAME_None, RF_Transactional);
		OriginalScript->SetSource(ScriptSource, FGuid());
		OriginalScript->EnableVersioning();
		const FGuid HiddenVersion = OriginalScript->AddNewVersion(1, 1);
		ASSERT_THAT(IsTrue(OriginalScript->GetExposedVersion().VersionGuid != HiddenVersion, TEXT("The edited version should not be the exposed one the toolkit opens in the graph.")));

		// Mirrors the transient copy FNiagaraScriptToolkit::Initialize makes for editing.
		TStrongObjectPtr<UNiagaraScript> EditedScript(Cast<UNiagaraScript>(StaticDuplicateObject(OriginalScript.Get(), GetTransientPackage(), NAME_None, ~RF_Standalone, UNiagaraScript::StaticClass())));
		ASSERT_THAT(IsNotNull(EditedScript.Get()));
		EditedScript->SetFlags(RF_Transactional);
		Transactions.Reset();

		ASSERT_THAT(IsFalse(FNiagaraScriptToolkit::HasUnappliedChanges(*OriginalScript, *EditedScript), TEXT("A fresh edit copy should have no unapplied changes.")));

		TSharedPtr<FNiagaraVersionDataAccessor> VersionData = EditedScript->GetVersionDataAccessor(HiddenVersion);
		ASSERT_THAT(IsTrue(VersionData.IsValid()));
		ASSERT_THAT(IsTrue(VersionData->GetObjectVersion().bIsVisibleInVersionSelector));

		// The same edit SNiagaraVersionWidget::NotifyPostChange and the script toolkit's OnVersionDataChanged handler make.
		{
			FScopedTransaction Transaction(FText::FromString(TEXT("Change version visibility")));
			EditedScript->Modify();
			VersionData->GetObjectVersion().bIsVisibleInVersionSelector = false;
			FPropertyChangedEvent ChangeEvent(FindFProperty<FProperty>(UNiagaraVersionMetaData::StaticClass(), GET_MEMBER_NAME_CHECKED(UNiagaraVersionMetaData, bIsVisibleInVersionSelector)));
			EditedScript->PostEditChangeVersionedProperty(ChangeEvent, HiddenVersion);
		}

		ASSERT_THAT(IsTrue(FNiagaraScriptToolkit::HasUnappliedChanges(*OriginalScript, *EditedScript), TEXT("Changing a version's visibility should leave changes to apply and save.")));

		ASSERT_THAT(IsTrue(Transactions.Undo(), TEXT("Failed to undo the visibility change.")));
		const FNiagaraAssetVersion* UndoneVersion = EditedScript->FindVersionData(HiddenVersion);
		ASSERT_THAT(IsNotNull(UndoneVersion));
		ASSERT_THAT(IsTrue(UndoneVersion->bIsVisibleInVersionSelector, TEXT("Undo should restore the version's visibility.")));
		ASSERT_THAT(IsFalse(FNiagaraScriptToolkit::HasUnappliedChanges(*OriginalScript, *EditedScript), TEXT("Undo should leave no unapplied changes.")));
	}

	// UE-354333
	TEST_METHOD(FunctionCallDetails_SelectedVersionRemoved_ShowsMissingVersion)
	{
		FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer Transactions;

		TStrongObjectPtr<UNiagaraScript> CalledScript(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transactional));
		CalledScript->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptSource* ScriptSource = NewObject<UNiagaraScriptSource>(CalledScript.Get(), NAME_None, RF_Transactional);
		ScriptSource->NodeGraph = NewObject<UNiagaraGraph>(ScriptSource, NAME_None, RF_Transactional);
		CalledScript->SetSource(ScriptSource, FGuid());
		CalledScript->EnableVersioning();
		const FGuid SelectedVersion = CalledScript->AddNewVersion(2, 3);

		UNiagaraGraph* CallingGraph = NewObject<UNiagaraGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UNiagaraNodeFunctionCall* FunctionCallNode = NewObject<UNiagaraNodeFunctionCall>(CallingGraph, NAME_None, RF_Transient);
		FunctionCallNode->FunctionScript = CalledScript.Get();
		FunctionCallNode->SelectedScriptVersion = SelectedVersion;
		ASSERT_THAT(AreEqual(FString(TEXT("2.3")), FNiagaraFunctionCallNodeDetails::GetSelectedVersionText(*FunctionCallNode).ToString()));

		// As when the script is reloaded without the version the node was saved with
		CalledScript->DeleteVersion(SelectedVersion);
		ASSERT_THAT(IsNull(FunctionCallNode->GetScriptData()));
		const FText MissingVersion = NSLOCTEXT("NiagaraFunctionCallNodeDetails", "NiagaraFunctionMissingVersion", "Missing version");
		ASSERT_THAT(AreEqual(MissingVersion.ToString(), FNiagaraFunctionCallNodeDetails::GetSelectedVersionText(*FunctionCallNode).ToString()));

		// Customizing the node's details in this state used to crash or ensure
		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		TSharedRef<IDetailsView> DetailsView = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(DetailsViewArgs);
		DetailsView->SetObject(FunctionCallNode, true);
		DetailsView->SetObject(nullptr);
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
