// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackEmitterSettingsGroup.h"
#include "ViewModels/Stack/NiagaraStackEventScriptItemGroup.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackObject.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

BEGIN_DEFINE_SPEC(FNiagaraStackResetToBaseSpec, "Niagara.Editor.Stack.ResetToBase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	TSharedPtr<FNiagaraSystemViewModel> Model;
	FVersionedNiagaraEmitter Emitter;
	FGuid EmitterId;
	FGuid EventHandlerUsageId;

	void CreateModel();
	FString LastTransactionTitle() const;
	template<typename ItemType> ItemType* FindStackItem();
END_DEFINE_SPEC(FNiagaraStackResetToBaseSpec)

void FNiagaraStackResetToBaseSpec::CreateModel()
{
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	Transactions->Reset(NSLOCTEXT("NiagaraStackResetToBaseTests", "ModelReady", "Reset to base test model ready"));
}

FString FNiagaraStackResetToBaseSpec::LastTransactionTitle() const
{
	const int32 QueueLength = Transactions->GetQueueLength();
	return QueueLength > 0 ? Transactions->GetTransaction(QueueLength - 1)->GetContext().Title.ToString() : FString();
}

template<typename ItemType>
ItemType* FNiagaraStackResetToBaseSpec::FindStackItem()
{
	TArray<ItemType*> Items;
	Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Items, true);
	return Items.Num() == 1 ? Items[0] : nullptr;
}

void FNiagaraStackResetToBaseSpec::Define()
{
	BeforeEach([this]()
	{
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();

		BaseEmitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		const FVersionedNiagaraEmitter Base(BaseEmitter.Get(), BaseEmitter->GetExposedVersion().VersionGuid);
		UNiagaraScriptSource* BaseSource = CastChecked<UNiagaraScriptSource>(Base.GetEmitterData()->GraphSource);
		EventHandlerUsageId = FGuid::NewGuid();
		FNiagaraEventScriptProperties EventHandler;
		EventHandler.Script = NewObject<UNiagaraScript>(Base.Emitter, MakeUniqueObjectName(Base.Emitter, UNiagaraScript::StaticClass(), "EventScript"), RF_Transactional);
		EventHandler.Script->SetUsage(ENiagaraScriptUsage::ParticleEventScript);
		EventHandler.Script->SetUsageId(EventHandlerUsageId);
		EventHandler.Script->SetLatestSource(BaseSource);
		EventHandler.SpawnNumber = 1;
		Base.Emitter->AddEventHandler(EventHandler, Base.Version);
		FNiagaraStackGraphUtilities::ResetGraphForOutput(*BaseSource->NodeGraph, ENiagaraScriptUsage::ParticleEventScript, EventHandlerUsageId);

		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		const FNiagaraEmitterHandle& EmitterHandle = System->GetEmitterHandles()[0];
		EmitterId = EmitterHandle.GetId();
		Emitter = EmitterHandle.GetInstance();
	});

	AfterEach([this]()
	{
		if (Model)
		{
			Model->Cleanup();
			Model.Reset();
		}
		System->KillAllActiveCompilations();
		// The shared merge cache must not retain keys for transient fixture emitters after teardown.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		BaseEmitter.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Resetting emitter properties to the parent's from the stack is one undoable step", [this]()
	{
		const bool bBaseLocalSpace = BaseEmitter->GetLatestEmitterData()->bLocalSpace;
		Emitter.GetEmitterData()->bLocalSpace = !bBaseLocalSpace;
		CreateModel();
		UNiagaraStackEmitterPropertiesItem* PropertiesItem = FindStackItem<UNiagaraStackEmitterPropertiesItem>();
		FText CanResetMessage;
		if (!TestNotNull(TEXT("The stack shows the emitter properties"), PropertiesItem) || PropertiesItem == nullptr || !TestTrue(TEXT("The changed emitter properties can be reset"), PropertiesItem->TestCanResetToBaseWithMessage(CanResetMessage)))
		{
			return;
		}
		PropertiesItem->ResetToBase();
		TestTrue(TEXT("The reset restores the parent's value"), Emitter.GetEmitterData()->bLocalSpace == bBaseLocalSpace);
		TestEqual(TEXT("The reset is one undo step"), Transactions->GetQueueLength(), 1);
		TestTrue(FString::Printf(TEXT("The title '%s' names the reset"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Reset emitter properties to base")));
		TestTrue(TEXT("The reset can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the changed value"), Emitter.GetEmitterData()->bLocalSpace != bBaseLocalSpace);
		TestTrue(TEXT("The reset can be redone"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redo restores the parent's value"), Emitter.GetEmitterData()->bLocalSpace == bBaseLocalSpace);
	});

	It("Resetting an inherited event handler to the parent's from the stack is one undoable step", [this]()
	{
		FNiagaraEventScriptProperties* EventHandler = Emitter.GetEmitterData()->GetEventHandlerByIdUnsafe(EventHandlerUsageId);
		if (!TestNotNull(TEXT("The instance inherits the event handler"), EventHandler) || EventHandler == nullptr)
		{
			return;
		}
		EventHandler->SpawnNumber = 5;
		CreateModel();
		UNiagaraStackEventHandlerPropertiesItem* PropertiesItem = FindStackItem<UNiagaraStackEventHandlerPropertiesItem>();
		FText CanResetMessage;
		if (!TestNotNull(TEXT("The stack shows the event handler properties"), PropertiesItem) || PropertiesItem == nullptr || !TestTrue(TEXT("The changed event handler can be reset"), PropertiesItem->TestCanResetToBaseWithMessage(CanResetMessage)))
		{
			return;
		}
		PropertiesItem->ResetToBase();
		TestEqual(TEXT("The reset restores the parent's value"), Emitter.GetEmitterData()->GetEventHandlerByIdUnsafe(EventHandlerUsageId)->SpawnNumber, 1u);
		TestEqual(TEXT("The reset is one undo step"), Transactions->GetQueueLength(), 1);
		TestTrue(FString::Printf(TEXT("The title '%s' names the reset"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Reset event handler to base")));
		TestTrue(TEXT("The reset can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the changed value"), Emitter.GetEmitterData()->GetEventHandlerByIdUnsafe(EventHandlerUsageId)->SpawnNumber, 5u);
		TestTrue(TEXT("The reset can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo restores the parent's value"), Emitter.GetEmitterData()->GetEventHandlerByIdUnsafe(EventHandlerUsageId)->SpawnNumber, 1u);
	});

	It("A details panel edit after resetting an event handler keeps the reset values", [this]()
	{
		FNiagaraEventScriptProperties* EventHandler = Emitter.GetEmitterData()->GetEventHandlerByIdUnsafe(EventHandlerUsageId);
		if (!TestNotNull(TEXT("The instance inherits the event handler"), EventHandler) || EventHandler == nullptr)
		{
			return;
		}
		EventHandler->SpawnNumber = 5;
		CreateModel();
		UNiagaraStackEventHandlerPropertiesItem* PropertiesItem = FindStackItem<UNiagaraStackEventHandlerPropertiesItem>();
		FText CanResetMessage;
		if (!TestNotNull(TEXT("The stack shows the event handler properties"), PropertiesItem) || PropertiesItem == nullptr || !TestTrue(TEXT("The changed event handler can be reset"), PropertiesItem->TestCanResetToBaseWithMessage(CanResetMessage)))
		{
			return;
		}
		PropertiesItem->ResetToBase();

		TArray<UNiagaraStackObject*> StackObjects;
		PropertiesItem->GetUnfilteredChildrenOfType(StackObjects, false);
		UNiagaraStackEventWrapper* Wrapper = StackObjects.Num() == 1 ? Cast<UNiagaraStackEventWrapper>(StackObjects[0]->GetObject()) : nullptr;
		if (!TestNotNull(TEXT("The details panel edits an event handler copy"), Wrapper) || Wrapper == nullptr || !TestEqual(TEXT("The copy holds the emitter's one event handler"), Wrapper->EventHandlerScriptProps.Num(), 1))
		{
			return;
		}
		TestEqual(TEXT("The panel shows the reset value"), Wrapper->EventHandlerScriptProps[0].SpawnNumber, 1u);
		Wrapper->Modify();
		Wrapper->EventHandlerScriptProps[0].MaxEventsPerFrame = 3;
		FPropertyChangedEvent PanelEdit(UNiagaraStackEventWrapper::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraStackEventWrapper, EventHandlerScriptProps)), EPropertyChangeType::ValueSet);
		Wrapper->PostEditChangeProperty(PanelEdit);
		const FNiagaraEventScriptProperties* Edited = Emitter.GetEmitterData()->GetEventHandlerByIdUnsafe(EventHandlerUsageId);
		TestEqual(TEXT("The panel edit applies"), Edited->MaxEventsPerFrame, 3u);
		TestEqual(TEXT("The panel edit keeps the reset value"), Edited->SpawnNumber, 1u);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
