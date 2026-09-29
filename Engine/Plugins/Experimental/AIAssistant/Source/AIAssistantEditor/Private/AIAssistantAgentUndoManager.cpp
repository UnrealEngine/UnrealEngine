// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantAgentUndoManager.h"

#include "BlueprintCompilationManager.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/Package.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectGlobals.h"

#include "AIAssistantAgentCaptureTransaction.h"
#include "AIAssistantAgentTransBuffer.h"
#include "AIAssistantLog.h"
#include "AIAssistantTransactionBufferManager.h"

namespace UE::AIAssistant
{
	namespace AgentUndoManager
	{
		static constexpr const TCHAR* BufferNamePrefix = TEXT("AIAssistantAgentUndo");
		static constexpr const TCHAR* TransactionContext = TEXT("AIAssistantAgentUndo");
		static constexpr int32 DefaultMaxQueuedMb = 64;

		static SIZE_T GetConfiguredMaxQueuedBytes()
		{
			int32 MaxQueuedMb = -1;
			if (!GConfig
				|| !GConfig->GetInt(TEXT("AIAssistant"), TEXT("AgentUndoQueueMaxMB"),
					MaxQueuedMb, GEditorPerProjectIni)
				|| MaxQueuedMb < 0)
			{
				MaxQueuedMb = DefaultMaxQueuedMb;
			}
			return static_cast<SIZE_T>(MaxQueuedMb) * 1024 * 1024;
		}
	}

	FAgentUndoManager::FAgentUndoManager()
		: MaxQueuedBytes(AgentUndoManager::GetConfiguredMaxQueuedBytes())
	{
		check(IsInGameThread());

		// A per-instance name so coexisting managers (or a leaked registration
		// from an earlier one) can never share a buffer whose registration - its
		// only GC root - another instance releases. The serial rides in the FName
		// number part, so the string part is hashed once and reused.
		static int32 NextBufferSerial = 0;
		BufferName = FName(AgentUndoManager::BufferNamePrefix, ++NextBufferSerial);
		Buffer = NewObject<UAIAssistantAgentTransBuffer>();
		if (!FTransactionBufferManager::RegisterTransactionBuffer(BufferName, Buffer))
		{
			// An unregistered buffer has no GC root and could be collected
			// mid-window, so refuse to use it at all; OpenCaptureWindow
			// reports capture as unavailable.
			UE_LOGF(LogAIAssistant, Error,
				"Agent undo: failed to register transaction buffer '%ls'; "
				"agent capture windows will be unavailable", *BufferName.ToString());
			Buffer = nullptr;
		}

		ObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(
			this, &FAgentUndoManager::HandleObjectsReinstanced);
		PreBeginPIEHandle = UE::Editor::PIE::OnPreBegin.AddRaw(
			this, &FAgentUndoManager::HandlePreBeginPIE);
		MapChangeHandle = FEditorDelegates::MapChange.AddRaw(
			this, &FAgentUndoManager::HandleMapChange);
		MapOpenedHandle = FEditorDelegates::OnMapOpened.AddRaw(
			this, &FAgentUndoManager::HandleMapOpened);
		PackageReloadedHandle = FCoreUObjectDelegates::OnPackageReloaded.AddRaw(
			this, &FAgentUndoManager::HandlePackageReloaded);
	}

	FAgentUndoManager::~FAgentUndoManager()
	{
		check(IsInGameThread());

		FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ObjectsReinstancedHandle);
		UE::Editor::PIE::OnPreBegin.Remove(PreBeginPIEHandle);
		FEditorDelegates::MapChange.Remove(MapChangeHandle);
		FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
		FCoreUObjectDelegates::OnPackageReloaded.Remove(PackageReloadedHandle);

		// Owner teardown: DropAll must not call back into a client that may
		// itself be mid-destruction.
		OnEntriesChanged = nullptr;
		DropAll(TEXT("agent undo manager shutting down"));
		if (Buffer)
		{
			(void)FTransactionBufferManager::DestroyTransactionBuffer(BufferName);
		}
	}

	TValueOrError<void, FString> FAgentUndoManager::OpenCaptureWindow(
		const FString& ConversationId, const FString& ToolCallName)
	{
		check(IsInGameThread());

		if (OpenWindow)
		{
			return MakeError(FString::Printf(
				TEXT("A capture window is already open for tool call '%s'"),
				*OpenWindow->ToolCallName));
		}
		if (GIsTransacting)
		{
			return MakeError(FString(
				TEXT("Cannot capture while an undo or redo is being applied")));
		}
		if (GEditor && GEditor->Trans && GEditor->Trans->IsActive())
		{
			return MakeError(FString(
				TEXT("Cannot capture while another transaction is active")));
		}

		// Stale assets resolved by the tool would otherwise compile-on-load and
		// reinstance inside the window; drain that work first.
		FBlueprintCompilationManager::FlushCompilationQueueAndReinstance();

		if (!Buffer)
		{
			return MakeError(FString(TEXT("Agent transaction buffer unavailable")));
		}
		OpenWindow = MakeUnique<FOpenWindow>();
		OpenWindow->CaptureOverride.Emplace(Buffer);
		if (!OpenWindow->CaptureOverride->IsActive())
		{
			OpenWindow.Reset();
			return MakeError(FString(
				TEXT("Failed to override the global transaction buffer")));
		}
		OpenWindow->ConversationId = ConversationId;
		OpenWindow->ToolCallName = ToolCallName;
		OpenWindow->Store = MakeUnique<FAgentUndoRecordStore>();
		Buffer->SetRecordStore(OpenWindow->Store.Get());
		(void)Buffer->Begin(
			AgentUndoManager::TransactionContext, FText::FromString(ToolCallName));
		OpenWindow->Tracker = MakeUnique<FAgentCreatedObjectTracker>();
		return MakeValue();
	}

	void FAgentUndoManager::CommitCaptureWindow()
	{
		check(IsInGameThread());
		if (!OpenWindow)
		{
			return;
		}

		const FString ConversationId = OpenWindow->ConversationId;
		const FString ToolCallName = OpenWindow->ToolCallName;
		TUniquePtr<FAgentUndoRecordStore> Store = CloseCaptureWindow();
		if (!Store || Store->IsEmpty())
		{
			return;
		}
		TUniquePtr<FAgentUndoEntry> Entry = MakeUnique<FAgentUndoEntry>();
		Entry->ConversationId = ConversationId;
		Entry->ToolCallName = ToolCallName;
		Entry->Records = MoveTemp(Store);
		Entries.Add(MoveTemp(Entry));
		EnforceQueueBudget();
		NotifyEntriesChanged({ConversationId});
	}

	TArray<FAgentRecordRestoreReport> FAgentUndoManager::AbortCaptureWindow()
	{
		check(IsInGameThread());
		if (!OpenWindow)
		{
			return {};
		}

		TUniquePtr<FAgentUndoRecordStore> Store = CloseCaptureWindow();
		if (!Store)
		{
			return {};
		}
		return Store->RestoreAll();
	}

	void FAgentUndoManager::DiscardCaptureWindow()
	{
		check(IsInGameThread());
		if (!OpenWindow)
		{
			return;
		}
		UE_LOGF(LogAIAssistant, Verbose,
			"Agent undo: discarding the capture window for tool call '%ls'",
			*OpenWindow->ToolCallName);
		TUniquePtr<FAgentUndoRecordStore> Store = CloseCaptureWindow();
		// Discarding keeps the window's changes for good, the same bargain
		// DropConversation makes, so the entries must be told before the store
		// goes. This window captured after every one of them, so none may
		// restore over it.
		if (Store)
		{
			TSet<const UObject*> Kept;
			Store->AppendRecordedObjects(Kept);
			for (const TUniquePtr<FAgentUndoEntry>& Entry : Entries)
			{
				Entry->Records->BlockSupersededRestores(Kept);
			}
		}
	}

	bool FAgentUndoManager::IsCaptureWindowOpen() const
	{
		check(IsInGameThread());
		return OpenWindow.IsValid();
	}

	TOptional<TArray<FAgentRecordRestoreReport>> FAgentUndoManager::UndoLastEntry(
		const FString& ConversationId)
	{
		check(IsInGameThread());
		for (int32 EntryIndex = Entries.Num() - 1; EntryIndex >= 0; --EntryIndex)
		{
			if (Entries[EntryIndex]->ConversationId != ConversationId)
			{
				continue;
			}
			const TSet<const UObject*> HeldLater = CollectObjectsHeldAfter(EntryIndex);
			TUniquePtr<FAgentUndoEntry> Entry = MoveTemp(Entries[EntryIndex]);
			Entries.RemoveAt(EntryIndex);
			Entry->Records->BlockSupersededRestores(HeldLater);
			TArray<FAgentRecordRestoreReport> Reports = Entry->Records->RestoreAll();
			NotifyEntriesChanged({ConversationId});
			return Reports;
		}
		return {};
	}

	TArray<FAgentRecordRestoreReport> FAgentUndoManager::UndoAllEntries(
		const FString& ConversationId)
	{
		check(IsInGameThread());
		TArray<FAgentRecordRestoreReport> Reports;
		bool bUndidAnyEntry = false;
		for (int32 EntryIndex = Entries.Num() - 1; EntryIndex >= 0; --EntryIndex)
		{
			if (Entries[EntryIndex]->ConversationId != ConversationId)
			{
				continue;
			}
			// Walked newest first, so this conversation's later entries are
			// already restored and gone; whatever is still queued past here
			// belongs to another conversation and outranks this record.
			const TSet<const UObject*> HeldLater = CollectObjectsHeldAfter(EntryIndex);
			TUniquePtr<FAgentUndoEntry> Entry = MoveTemp(Entries[EntryIndex]);
			Entries.RemoveAt(EntryIndex);
			Entry->Records->BlockSupersededRestores(HeldLater);
			Reports.Append(Entry->Records->RestoreAll());
			bUndidAnyEntry = true;
		}
		if (bUndidAnyEntry)
		{
			NotifyEntriesChanged({ConversationId});
		}
		return Reports;
	}

	TSet<FString> FAgentUndoManager::GetTouchedPackageNames(const FString& ConversationId) const
	{
		TSet<FString> PackageNames;
		for (const TUniquePtr<FAgentUndoEntry>& Entry : Entries)
		{
			if (Entry->ConversationId == ConversationId)
			{
				PackageNames.Append(Entry->Records->GetTouchedPackageNames());
			}
		}
		return PackageNames;
	}

	void FAgentUndoManager::SetOnEntriesChanged(
		TFunction<void(const TArray<FString>&)> InOnEntriesChanged)
	{
		OnEntriesChanged = MoveTemp(InOnEntriesChanged);
	}

	int32 FAgentUndoManager::GetEntryCount(const FString& ConversationId) const
	{
		int32 Count = 0;
		for (const TUniquePtr<FAgentUndoEntry>& Entry : Entries)
		{
			if (Entry->ConversationId == ConversationId)
			{
				++Count;
			}
		}
		return Count;
	}

	void FAgentUndoManager::DropConversation(const FString& ConversationId)
	{
		check(IsInGameThread());
		bool bDroppedAnyEntry = false;
		for (int32 EntryIndex = Entries.Num() - 1; EntryIndex >= 0; --EntryIndex)
		{
			if (Entries[EntryIndex]->ConversationId != ConversationId)
			{
				continue;
			}
			// Dropping keeps this entry's changes for good, so no earlier entry
			// may restore over them. Once the entry leaves the queue nothing
			// records that it ever held these objects, so the entries behind it
			// have to be told while it is still here. Only those behind it: an
			// entry queued later captured its own pre-state on top of this work
			// and still has to put that back.
			TSet<const UObject*> Kept;
			Entries[EntryIndex]->Records->AppendRecordedObjects(Kept);
			for (int32 EarlierIndex = 0; EarlierIndex < EntryIndex; ++EarlierIndex)
			{
				Entries[EarlierIndex]->Records->BlockSupersededRestores(Kept);
			}
			Entries.RemoveAt(EntryIndex);
			bDroppedAnyEntry = true;
		}
		if (bDroppedAnyEntry)
		{
			NotifyEntriesChanged({ConversationId});
		}
	}

	void FAgentUndoManager::DropAll(const FString& Reason)
	{
		check(IsInGameThread());
		if (OpenWindow)
		{
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo: discarding the open capture window for tool call '%ls' (%ls); "
				"its changes can no longer be rolled back",
				*OpenWindow->ToolCallName, *Reason);
			// Never restore into a world that is changing underneath us; just
			// close the capture machinery and discard the records.
			(void)CloseCaptureWindow();
		}
		if (!Entries.IsEmpty())
		{
			UE_LOGF(LogAIAssistant, Log,
				"Agent undo: dropping %d queued entr%ls (%ls)",
				Entries.Num(), Entries.Num() == 1 ? TEXT("y") : TEXT("ies"), *Reason);
			TArray<FString> AffectedConversations;
			for (const TUniquePtr<FAgentUndoEntry>& Entry : Entries)
			{
				AffectedConversations.AddUnique(Entry->ConversationId);
			}
			Entries.Reset();
			NotifyEntriesChanged(AffectedConversations);
		}
	}

	TUniquePtr<FAgentUndoRecordStore> FAgentUndoManager::CloseCaptureWindow()
	{
		if (!OpenWindow)
		{
			return nullptr;
		}

		TUniquePtr<FOpenWindow> Window = MoveTemp(OpenWindow);
		OpenWindow.Reset();

		if (Window->Tracker && Window->Store)
		{
			Window->Tracker->FlushTo(*Window->Store);
		}
		Window->Tracker.Reset();

		if (Buffer)
		{
			(void)Buffer->End();
			Buffer->SetRecordStore(nullptr);
		}
		return MoveTemp(Window->Store);
	}

	// TODO: a record blocked by this set is never restored, so the edit being
	// rejected stays applied for good, whether a later entry or the open window
	// holds it.
	TSet<const UObject*> FAgentUndoManager::CollectObjectsHeldAfter(int32 EntryIndex)
	{
		TSet<const UObject*> Objects;
		for (int32 Index = EntryIndex + 1; Index < Entries.Num(); ++Index)
		{
			Entries[Index]->Records->AppendRecordedObjects(Objects);
		}
		// An open window outranks every queued entry - only one is ever open, and
		// it started after all of them - so its captures supersede this one too.
		if (OpenWindow && OpenWindow->Store)
		{
			// What it has created so far waits in the tracker until the window
			// closes, and that is held every bit as much as what it captured.
			// Flushing now is what closing would do, and the tracker empties
			// itself, so the flush at close still sees only what came later.
			if (OpenWindow->Tracker)
			{
				OpenWindow->Tracker->FlushTo(*OpenWindow->Store);
			}
			OpenWindow->Store->AppendRecordedObjects(Objects);
		}
		return Objects;
	}

	void FAgentUndoManager::EnforceQueueBudget()
	{
		SIZE_T TotalBytes = 0;
		for (const TUniquePtr<FAgentUndoEntry>& Entry : Entries)
		{
			TotalBytes += Entry->Records->GetApproximateSizeBytes();
		}
		TArray<FString> AffectedConversations;
		// Never evict the newest entry: dropping the change just committed
		// would silently turn its reject into a no-op. The budget still bounds
		// steady state - an oversized entry is evicted by the next commit.
		while (TotalBytes > MaxQueuedBytes && Entries.Num() > 1)
		{
			UE_LOGF(LogAIAssistant, Log,
				"Agent undo: dropping the oldest entry ('%ls') to stay within the %llu MB budget",
				*Entries[0]->ToolCallName,
				static_cast<uint64>(MaxQueuedBytes / (1024 * 1024)));
			TotalBytes -= Entries[0]->Records->GetApproximateSizeBytes();
			AffectedConversations.AddUnique(Entries[0]->ConversationId);
			Entries.RemoveAt(0);
		}
		if (TotalBytes > MaxQueuedBytes && !Entries.IsEmpty())
		{
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo: the newest entry ('%ls', %llu bytes) alone exceeds the %llu MB "
				"budget; keeping it so the tool call can still be rejected",
				*Entries.Last()->ToolCallName,
				static_cast<uint64>(Entries.Last()->Records->GetApproximateSizeBytes()),
				static_cast<uint64>(MaxQueuedBytes / (1024 * 1024)));
		}
		NotifyEntriesChanged(AffectedConversations);
	}

	void FAgentUndoManager::NotifyEntriesChanged(const TArray<FString>& ConversationIds)
	{
		if (OnEntriesChanged && !ConversationIds.IsEmpty())
		{
			OnEntriesChanged(ConversationIds);
		}
	}

	void FAgentUndoManager::HandleObjectsReinstanced(
		const TMap<UObject*, UObject*>& OldToNewInstances)
	{
		// Mirrors UTransBuffer::OnObjectsReinstanced: skip loading-thread
		// callbacks; loaded objects cannot be in a live capture.
		if (!IsInGameThread() || OldToNewInstances.IsEmpty())
		{
			return;
		}

		int32 NumRemapped = 0;
		if (OpenWindow)
		{
			if (OpenWindow->Store)
			{
				NumRemapped += OpenWindow->Store->RemapReinstancedObjects(OldToNewInstances);
			}
			if (OpenWindow->Tracker)
			{
				OpenWindow->Tracker->HandleObjectsReinstanced(OldToNewInstances);
			}
		}
		for (const TUniquePtr<FAgentUndoEntry>& Entry : Entries)
		{
			NumRemapped += Entry->Records->RemapReinstancedObjects(OldToNewInstances);
		}
		if (NumRemapped > 0)
		{
			UE_LOGF(LogAIAssistant, Verbose,
				"Agent undo: remapped %d record(s) to reinstanced objects", NumRemapped);
		}
	}

	void FAgentUndoManager::HandlePreBeginPIE(const bool bIsSimulating)
	{
		DropAll(TEXT("PIE is starting"));
	}

	void FAgentUndoManager::HandleMapChange(uint32 MapChangeFlags)
	{
		DropAll(TEXT("the map is changing"));
	}

	void FAgentUndoManager::HandleMapOpened(const FString& Filename, bool bAsTemplate)
	{
		DropAll(TEXT("a map was opened"));
	}

	void FAgentUndoManager::HandlePackageReloaded(
		EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
	{
		if (Phase == EPackageReloadPhase::PostPackageFixup)
		{
			DropAll(TEXT("a package was reloaded"));
		}
	}

} // namespace UE::AIAssistant
