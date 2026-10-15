// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantAgentUndoManager.h"

#include "BlueprintCompilationManager.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorSupportDelegates.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/Package.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectGlobals.h"

#include "AIAssistantAgentCaptureTransaction.h"
#include "AIAssistantAgentTransBuffer.h"
#include "AIAssistantLog.h"

namespace UE::AIAssistant
{
	namespace AgentUndoManager
	{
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

		ObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(
			this, &FAgentUndoManager::HandleObjectsReinstanced);
		PreBeginPIEHandle = UE::Editor::PIE::OnPreBegin.AddRaw(
			this, &FAgentUndoManager::HandlePreBeginPIE);
		PrepareToCleanseHandle = FEditorSupportDelegates::PrepareToCleanseEditorObject.AddRaw(
			this, &FAgentUndoManager::HandlePrepareToCleanse);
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
		FEditorSupportDelegates::PrepareToCleanseEditorObject.Remove(PrepareToCleanseHandle);
		FEditorDelegates::MapChange.Remove(MapChangeHandle);
		FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
		FCoreUObjectDelegates::OnPackageReloaded.Remove(PackageReloadedHandle);

		// Owner teardown: DropAll must not call back into a client that may
		// itself be mid-destruction.
		OnEntriesChanged = nullptr;

		DropAll(TEXT("agent undo manager shutting down"));
	}

	TValueOrError<void, FString> FAgentUndoManager::BeginToolCall(
		const FString& ToolCallId,
		const FString& ConversationId,
		const FString& ToolCallName)
	{
		check(IsInGameThread());

		if (ToolCallId.IsEmpty())
		{
			return MakeError(FString(TEXT("A tool call id is required to capture")));
		}
		if (ToolCallCaptures.Contains(ToolCallId))
		{
			return MakeError(FString::Printf(
				TEXT("Tool call '%s' is already capturing"), *ToolCallId));
		}
		if (GIsTransacting)
		{
			return MakeError(FString(
				TEXT("Cannot capture while an undo or redo is being applied")));
		}
		if (IsEditorsOwnTransactionActive())
		{
			return MakeError(FString(
				TEXT("Cannot capture while another transaction is active")));
		}

		// Stale assets resolved by the tool would otherwise compile-on-load and
		// reinstance inside this call; drain that work first. Whichever buffer
		// is installed now takes the drained work, so a call beginning inside
		// another call's span drains into that call.
		FBlueprintCompilationManager::FlushCompilationQueueAndReinstance();

		TUniquePtr<FToolCallCapture> Capture = MakeUnique<FToolCallCapture>();
		Capture->ConversationId = ConversationId;
		Capture->ToolCallName = ToolCallName;

		// One buffer per call, so a creation can be attributed by which buffer
		// is installed and one call's edits cannot land in another's store. Its
		// engine-side records exist only to make Modify() fire; the rollback
		// records live in the store below.
		Capture->Buffer.Reset(NewObject<UAIAssistantAgentTransBuffer>());
		Capture->Store = MakeShared<FAgentUndoRecordStore>();

		// Wired before any span installs the buffer, so the first span's
		// transaction begins with the store already in place.
		Capture->Buffer->SetRecordStore(Capture->Store);
		Capture->Tracker = MakeUnique<FAgentCreatedObjectTracker>(Capture->Buffer.Get());

		ToolCallCaptures.Add(ToolCallId, MoveTemp(Capture));
		return MakeValue();
	}

	void FAgentUndoManager::FinalizeToolCall(const FString& ToolCallId)
	{
		check(IsInGameThread());
		const TUniquePtr<FToolCallCapture>* Capture = ToolCallCaptures.Find(ToolCallId);
		if (!Capture)
		{
			return;
		}

		const FString ConversationId = (*Capture)->ConversationId;
		const FString ToolCallName = (*Capture)->ToolCallName;
		TSharedPtr<FAgentUndoRecordStore> Store = CloseToolCall(ToolCallId);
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

	TArray<FAgentRecordRestoreReport> FAgentUndoManager::AbortToolCall(const FString& ToolCallId)
	{
		check(IsInGameThread());
		TSharedPtr<FAgentUndoRecordStore> Store = CloseToolCall(ToolCallId);
		if (!Store)
		{
			return {};
		}
		return Store->RestoreAll();
	}

	void FAgentUndoManager::DiscardToolCall(const FString& ToolCallId)
	{
		check(IsInGameThread());
		const TUniquePtr<FToolCallCapture>* Capture = ToolCallCaptures.Find(ToolCallId);
		if (!Capture)
		{
			return;
		}
		UE_LOGF(LogAIAssistant, Verbose,
			"Agent undo: discarding the capture for tool call '%ls'",
			*(*Capture)->ToolCallName);
		TSharedPtr<FAgentUndoRecordStore> Store = CloseToolCall(ToolCallId);
		// Discarding keeps the call's changes for good, the same bargain
		// DropConversation makes, so the entries must be told before the store
		// goes. Every entry is blocked from the objects this call held, which
		// with overlapping calls blocks more than strictly captured later.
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

	bool FAgentUndoManager::IsToolCallOpen(const FString& ToolCallId) const
	{
		check(IsInGameThread());
		return ToolCallCaptures.Contains(ToolCallId);
	}

	TWeakObjectPtr<UTransactor> FAgentUndoManager::GetCaptureBuffer(
		const FString& ToolCallId) const
	{
		check(IsInGameThread());
		const TUniquePtr<FToolCallCapture>* Capture = ToolCallCaptures.Find(ToolCallId);
		return Capture ? (*Capture)->Buffer.Get() : nullptr;
	}

	bool FAgentUndoManager::IsAnyToolCallOpen() const
	{
		check(IsInGameThread());
		return !ToolCallCaptures.IsEmpty();
	}

	bool FAgentUndoManager::IsConversationCapturing(const FString& ConversationId) const
	{
		check(IsInGameThread());
		for (const TPair<FString, TUniquePtr<FToolCallCapture>>& Pair : ToolCallCaptures)
		{
			if (Pair.Value->ConversationId == ConversationId)
			{
				return true;
			}
		}
		return false;
	}

	bool FAgentUndoManager::IsEditorsOwnTransactionActive() const
	{
		if (!GEditor || !GEditor->Trans || !GEditor->Trans->IsActive())
		{
			return false;
		}

		// A span of another call has its buffer installed, and that call's
		// transaction is no reason to refuse this one.
		for (const TPair<FString, TUniquePtr<FToolCallCapture>>& Pair : ToolCallCaptures)
		{
			if (GEditor->Trans == Pair.Value->Buffer.Get())
			{
				return false;
			}
		}
		return true;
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
		TArray<FString> CapturingIds;
		ToolCallCaptures.GetKeys(CapturingIds);
		for (const FString& CapturingId : CapturingIds)
		{
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo: discarding the capture for tool call '%ls' (%ls); "
				"its changes can no longer be rolled back",
				*ToolCallCaptures[CapturingId]->ToolCallName, *Reason);
			// Never restore into a world that is changing underneath us; just
			// close the capture machinery and discard the records.
			(void)CloseToolCall(CapturingId);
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

	TSharedPtr<FAgentUndoRecordStore> FAgentUndoManager::CloseToolCall(const FString& ToolCallId)
	{
		TUniquePtr<FToolCallCapture>* Found = ToolCallCaptures.Find(ToolCallId);
		if (!Found)
		{
			return nullptr;
		}
		TUniquePtr<FToolCallCapture> Capture = MoveTemp(*Found);
		ToolCallCaptures.Remove(ToolCallId);

		if (Capture->Tracker && Capture->Store)
		{
			Capture->Tracker->FlushTo(*Capture->Store);
		}
		Capture->Tracker.Reset();

		// Unwired rather than ended: the transaction belongs to whichever span
		// installed the buffer, and a span still running would otherwise go on
		// recording into a call that has finished.
		if (UAIAssistantAgentTransBuffer* Buffer = Capture->Buffer.Get())
		{
			Buffer->SetRecordStore({});
			if (GEditor && GEditor->Trans == Buffer)
			{
				// A span still has it installed, so its override ends the
				// transaction and drops the last reference. Until a collection
				// takes it, handles copied into tool call contexts still
				// resolve, and a later span can reinstall it and record into no
				// store.
				Capture->Buffer.Reset();
			}
			else
			{
				// Handles handed out by GetCaptureBuffer were copied into tool
				// call contexts, so a released buffer stops resolving here
				// rather than lingering until a collection. Any transaction
				// left on it is left too: Cancel acts on GUndo, and nothing
				// here can prove GUndo is this buffer's rather than whoever
				// displaced it.
				Capture->Buffer.Reset();
				Buffer->MarkAsGarbage();
			}
		}
		return MoveTemp(Capture->Store);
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
		// A capturing call may still be editing objects this entry holds, so
		// what it has taken so far supersedes this one.
		for (const TPair<FString, TUniquePtr<FToolCallCapture>>& Pair : ToolCallCaptures)
		{
			const TUniquePtr<FToolCallCapture>& Capture = Pair.Value;
			if (!Capture->Store)
			{
				continue;
			}
			// What a call has created so far waits in its tracker until it
			// closes, and that is held every bit as much as what it captured.
			// Flushing now is what closing would do, and the tracker empties
			// itself, so the flush at close still sees only what came later.
			if (Capture->Tracker)
			{
				Capture->Tracker->FlushTo(*Capture->Store);
			}
			Capture->Store->AppendRecordedObjects(Objects);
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
		for (const TPair<FString, TUniquePtr<FToolCallCapture>>& Pair : ToolCallCaptures)
		{
			const TUniquePtr<FToolCallCapture>& Capture = Pair.Value;
			if (Capture->Store)
			{
				NumRemapped += Capture->Store->RemapReinstancedObjects(OldToNewInstances);
			}
			if (Capture->Tracker)
			{
				Capture->Tracker->HandleObjectsReinstanced(OldToNewInstances);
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

	void FAgentUndoManager::HandlePrepareToCleanse(UObject* Object)
	{
		// Broadcast before the old world is destroyed and garbage collected, so
		// the records must let go of it here: MapChange fires only after the new
		// map has loaded, past the engine's world-leak check. The engine also
		// broadcasts a ULevel when a single sublevel is removed, which leaves the
		// edited world in place.
		if (Object && Object->IsA<UWorld>())
		{
			DropAll(TEXT("the editor is cleansing the outgoing world"));
		}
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
