// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantAgentUndoManager.h"

#include "BlueprintCompilationManager.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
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

		// The editor's global transaction buffer, or null when there is no
		// GEditor (or its transactor is not a UTransBuffer).
		static const UTransBuffer* GetGlobalTransBuffer()
		{
			return GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
		}
	}

	FAgentUndoManager::FAgentUndoManager(EAgentUndoMode InMode)
		: Mode(InMode)
		, MaxQueuedBytes(AgentUndoManager::GetConfiguredMaxQueuedBytes())
	{
		check(IsInGameThread());

		// The isolated capture buffer exists only in per-agent mode; global-stack
		// mode records tool edits directly on the editor's own GEditor->Trans.
		if (Mode == EAgentUndoMode::PerAgentStack)
		{
			// A per-instance name so coexisting managers (or a leaked
			// registration from an earlier one) can never share a buffer whose
			// registration - its only GC root - another instance releases. The
			// serial rides in the FName number part, so the string part is
			// hashed once and reused.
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
		}

		ObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(
			this, &FAgentUndoManager::HandleObjectsReinstanced);
		PreBeginPIEHandle = FEditorDelegates::PreBeginPIE.AddRaw(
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
		FEditorDelegates::PreBeginPIE.Remove(PreBeginPIEHandle);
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
		// reinstance inside the window; drain that work first. In global-stack
		// mode this also keeps compile-on-load reinstances out of the anchored range.
		FBlueprintCompilationManager::FlushCompilationQueueAndReinstance();

		if (Mode == EAgentUndoMode::GlobalStack)
		{
			if (!GEditor)
			{
				return MakeError(FString(TEXT("Editor unavailable for global undo capture")));
			}
			// Single anchor: established by the first tool call and left in place
			// across later calls until a decision (accept/reject) or a lifecycle drop.
			if (!GlobalAnchor.Mark.IsSet())
			{
				GlobalAnchor.Mark = TakeGlobalStackMark();
				GlobalAnchor.OwnerConversationId = ConversationId;
				GlobalAnchor.bReinstancedSinceAnchor = false;
			}
			OpenWindow = MakeUnique<FOpenWindow>();
			OpenWindow->ConversationId = ConversationId;
			OpenWindow->ToolCallName = ToolCallName;
			OpenWindow->WindowStartMark = TakeGlobalStackMark();
			// The tool's edits group into one native undo step the user can Ctrl+Z.
			(void)GEditor->BeginTransaction(
				AgentUndoManager::TransactionContext, FText::FromString(ToolCallName), nullptr);
			return MakeValue();
		}

		// Per-agent stack (default): capture into an isolated override buffer.
		if (!Buffer)
		{
			return MakeError(FString(TEXT("Agent transaction buffer unavailable")));
		}
		if (!FTransactionBufferManager::SetOverrideBuffer(Buffer))
		{
			return MakeError(FString(
				TEXT("Failed to override the global transaction buffer")));
		}

		OpenWindow = MakeUnique<FOpenWindow>();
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

		if (Mode == EAgentUndoMode::GlobalStack)
		{
			// End the native transaction; the tool's edits remain on the editor's
			// undo stack as one step. The anchor persists until a decision or drop.
			const FString WindowConversationId = OpenWindow->ConversationId;
			(void)CloseCaptureWindow();
			// The committing conversation's view changed; so did the anchor
			// owner's when it is a different conversation, because its
			// rejectable range absorbed this window's edits.
			TArray<FString> AffectedConversations;
			AffectedConversations.AddUnique(WindowConversationId);
			AffectedConversations.AddUnique(GlobalAnchor.OwnerConversationId);
			NotifyEntriesChanged(AffectedConversations);
			return;
		}

		const FString ConversationId = OpenWindow->ConversationId;
		const FString ToolCallName = OpenWindow->ToolCallName;
		TUniquePtr<FAgentUndoRecordStore> Store = CloseCaptureWindow();
		if (!Store || Store->IsEmpty())
		{
			return;
		}
		Store->CapturePostStates();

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

		if (Mode == EAgentUndoMode::GlobalStack)
		{
			// Roll back only this failed tool call's transaction, guarded against
			// flipping a poisoned record. The anchor (earlier windows) is
			// untouched, and only a reinstance inside this window poisons its
			// transaction - one before it gates the reject, not this abort.
			const FGlobalStackMark WindowStart = OpenWindow->WindowStartMark;
			const bool bWindowReinstanced = OpenWindow->bReinstancedSinceOpen;
			(void)CloseCaptureWindow();
			if (const TOptional<int32> Target = ResolveGlobalStackMark(WindowStart))
			{
				(void)UndoGlobalTransactionsToIndex(*Target, bWindowReinstanced);
			}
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
		(void)CloseCaptureWindow();
	}

	bool FAgentUndoManager::IsCaptureWindowOpen() const
	{
		return OpenWindow.IsValid();
	}

	TOptional<TArray<FAgentRecordRestoreReport>> FAgentUndoManager::UndoLastEntry(
		const FString& ConversationId)
	{
		check(IsInGameThread());
		if (Mode == EAgentUndoMode::GlobalStack)
		{
			// No per-entry granularity on the shared stack: undo to the anchor.
			if (!GlobalAnchor.Mark.IsSet()
				|| GlobalAnchor.OwnerConversationId != ConversationId)
			{
				return {};
			}
			if (const TOptional<int32> Target = ResolveGlobalStackMark(*GlobalAnchor.Mark))
			{
				(void)UndoGlobalTransactionsToIndex(
					*Target, GlobalAnchor.bReinstancedSinceAnchor);
			}
			GlobalAnchor.Clear();
			NotifyEntriesChanged({ConversationId});
			return TArray<FAgentRecordRestoreReport>{};
		}
		for (int32 EntryIndex = Entries.Num() - 1; EntryIndex >= 0; --EntryIndex)
		{
			if (Entries[EntryIndex]->ConversationId != ConversationId)
			{
				continue;
			}
			TUniquePtr<FAgentUndoEntry> Entry = MoveTemp(Entries[EntryIndex]);
			Entries.RemoveAt(EntryIndex);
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
		if (Mode == EAgentUndoMode::GlobalStack)
		{
			if (GlobalAnchor.Mark.IsSet()
				&& GlobalAnchor.OwnerConversationId == ConversationId)
			{
				if (const TOptional<int32> Target = ResolveGlobalStackMark(*GlobalAnchor.Mark))
				{
					(void)UndoGlobalTransactionsToIndex(
						*Target, GlobalAnchor.bReinstancedSinceAnchor);
				}
				GlobalAnchor.Clear();
				NotifyEntriesChanged({ConversationId});
			}
			return {};
		}
		TArray<FAgentRecordRestoreReport> Reports;
		bool bUndidAnyEntry = false;
		for (int32 EntryIndex = Entries.Num() - 1; EntryIndex >= 0; --EntryIndex)
		{
			if (Entries[EntryIndex]->ConversationId != ConversationId)
			{
				continue;
			}
			TUniquePtr<FAgentUndoEntry> Entry = MoveTemp(Entries[EntryIndex]);
			Entries.RemoveAt(EntryIndex);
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
		if (Mode == EAgentUndoMode::GlobalStack)
		{
			if (GlobalAnchor.Mark.IsSet()
				&& GlobalAnchor.OwnerConversationId == ConversationId)
			{
				// Packages touched by the shared-stack transactions above the
				// anchor. Resolution fails without an editor buffer, so the
				// inner call always has one.
				if (const TOptional<int32> Target = ResolveGlobalStackMark(*GlobalAnchor.Mark))
				{
					return FTransactionBufferManager::GetFilenamesFromUndoStack(
						AgentUndoManager::GetGlobalTransBuffer(), *Target);
				}
			}
			return {};
		}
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
		if (Mode == EAgentUndoMode::GlobalStack)
		{
			// Accept: stop tracking without undoing; the edits remain on the
			// editor's undo stack as ordinary history.
			if (GlobalAnchor.Mark.IsSet()
				&& GlobalAnchor.OwnerConversationId == ConversationId)
			{
				GlobalAnchor.Clear();
				NotifyEntriesChanged({ConversationId});
			}
			return;
		}
		const int32 NumRemoved =
			Entries.RemoveAll([&ConversationId](const TUniquePtr<FAgentUndoEntry>& Entry)
				{
					return Entry->ConversationId == ConversationId;
				});
		if (NumRemoved > 0)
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
		if (Mode == EAgentUndoMode::GlobalStack && GlobalAnchor.Mark.IsSet())
		{
			// The editor undo buffer is being reset/changed underneath us; the
			// anchor is no longer meaningful. Drop tracking (edits stay).
			const FString Owner = GlobalAnchor.OwnerConversationId;
			GlobalAnchor.Clear();
			NotifyEntriesChanged({Owner});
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

		if (Mode == EAgentUndoMode::GlobalStack)
		{
			OpenWindow.Reset();
			// End the native transaction we opened; the tool's edits stay on
			// GEditor->Trans. No override buffer or record store is involved.
			if (GEditor && GEditor->Trans && GEditor->Trans->IsActive())
			{
				GEditor->EndTransaction();
			}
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
		if (FTransactionBufferManager::IsOverrideActive())
		{
			FTransactionBufferManager::RestoreGlobalBuffer();
		}
		return MoveTemp(Window->Store);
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

		if (Mode == EAgentUndoMode::GlobalStack)
		{
			// No record stores to remap; just note that a reinstance happened so
			// a later undo of a range spanning it refuses rather than flipping a
			// poisoned record. Anchor and open window are flagged separately: a
			// window opened after the reinstance stays cleanly abortable.
			if (GlobalAnchor.Mark.IsSet())
			{
				GlobalAnchor.bReinstancedSinceAnchor = true;
			}
			if (OpenWindow)
			{
				OpenWindow->bReinstancedSinceOpen = true;
			}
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

	int32 FAgentUndoManager::GetGlobalActiveTransactionCount()
	{
		// Active == committed transactions not currently undone.
		const UTransBuffer* TransBuffer = AgentUndoManager::GetGlobalTransBuffer();
		return TransBuffer ? TransBuffer->GetQueueLength() - TransBuffer->GetUndoCount() : 0;
	}

	FAgentUndoManager::FGlobalStackMark FAgentUndoManager::TakeGlobalStackMark()
	{
		FGlobalStackMark Mark;
		const UTransBuffer* TransBuffer = AgentUndoManager::GetGlobalTransBuffer();
		if (!TransBuffer)
		{
			return Mark;
		}
		const int32 ActiveCount = TransBuffer->GetQueueLength() - TransBuffer->GetUndoCount();
		if (ActiveCount > 0)
		{
			if (const FTransaction* Newest = TransBuffer->GetTransaction(ActiveCount - 1))
			{
				Mark.NewestActiveTransactionId = Newest->GetContext().TransactionId;
			}
		}
		return Mark;
	}

	TOptional<int32> FAgentUndoManager::ResolveGlobalStackMark(const FGlobalStackMark& Mark)
	{
		// No editor buffer to resolve against: nothing a resolved index could
		// be applied to, so report the mark unresolvable up front.
		const UTransBuffer* TransBuffer = AgentUndoManager::GetGlobalTransBuffer();
		if (!TransBuffer)
		{
			return {};
		}
		if (!Mark.NewestActiveTransactionId.IsSet())
		{
			// The stack was empty at mark time, so everything active is above
			// the mark (any transactions trimmed since are gone regardless).
			return 0;
		}
		const int32 ActiveCount = TransBuffer->GetQueueLength() - TransBuffer->GetUndoCount();
		// Scan the whole queue: the mark sits in the undone (redo) region if
		// the user manually undid past it.
		for (int32 Index = TransBuffer->GetQueueLength() - 1; Index >= 0; --Index)
		{
			const FTransaction* Transaction = TransBuffer->GetTransaction(Index);
			if (Transaction
				&& Transaction->GetContext().TransactionId == *Mark.NewestActiveTransactionId)
			{
				// Undo down to just above the marked transaction; if the user
				// already undid below it, nothing above it is still active.
				return FMath::Min(Index + 1, ActiveCount);
			}
		}
		// Trimmed for memory, or discarded with the redo region after a manual
		// undo: either way the buffer's contents no longer correspond to the
		// range the mark spanned, so refuse rather than undo unrelated work.
		UE_LOGF(LogAIAssistant, Warning,
			"Agent undo (global stack): the marked transaction is no longer in the editor's "
			"undo buffer (trimmed for memory, or discarded with the redo history); refusing "
			"to undo an unbounded range. Changes are left in place.");
		return {};
	}

	bool FAgentUndoManager::UndoGlobalTransactionsToIndex(
		int32 TargetActiveCount, bool bReinstancedInRange)
	{
		check(IsInGameThread());

		if (bReinstancedInRange)
		{
			// Refuse rather than flip: a Blueprint reinstance inside the range
			// being undone may have poisoned a transaction record, and applying
			// it could crash. The changes are left in place (the user can still
			// undo manually).
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo (global stack): refusing to undo because a Blueprint reinstance "
				"occurred within the range being undone; flipping a poisoned transaction "
				"could crash. The changes are left in place.");
			return false;
		}
		if (!GEditor)
		{
			return false;
		}

		int32 Active = GetGlobalActiveTransactionCount();
		// Bound the loop by the number of steps to undo so a stalled undo cannot spin.
		int32 SafetyBudget = Active - TargetActiveCount;
		while (Active > TargetActiveCount && SafetyBudget-- > 0)
		{
			if (!GEditor->UndoTransaction())
			{
				UE_LOGF(LogAIAssistant, Warning,
					"Agent undo (global stack): editor undo returned false before reaching the "
					"anchor; stopping with %d transaction(s) still applied",
					Active - TargetActiveCount);
				return false;
			}
			const int32 NewActive = GetGlobalActiveTransactionCount();
			if (NewActive >= Active)
			{
				UE_LOGF(LogAIAssistant, Warning,
					"Agent undo (global stack): undo stalled at index %d; stopping", NewActive);
				return false;
			}
			Active = NewActive;
		}
		return Active <= TargetActiveCount;
	}

} // namespace UE::AIAssistant
