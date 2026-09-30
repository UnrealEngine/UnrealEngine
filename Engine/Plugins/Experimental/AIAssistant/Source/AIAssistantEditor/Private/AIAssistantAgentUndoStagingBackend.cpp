// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantAgentUndoStagingBackend.h"

#include "Containers/Set.h"
#include "Misc/Optional.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "AIAssistantAgentUndoManager.h"
#include "AIAssistantConversationTypes.h"
#include "AIAssistantLog.h"
#include "AIAssistantPendingFile.h"

namespace UE::AIAssistant
{
	namespace AgentUndoStagingBackend
	{
		// Append files whose FullPath is not already present.
		static void AppendUniqueFiles(
			TArray<FPendingFileMetadata>& InOutFiles,
			const TArray<FPendingFileMetadata>& FilesToAdd)
		{
			for (const FPendingFileMetadata& File : FilesToAdd)
			{
				const bool bAlreadyListed = InOutFiles.ContainsByPredicate(
					[&File](const FPendingFileMetadata& Existing)
					{
						return Existing.FullPath == File.FullPath;
					});
				if (!bAlreadyListed)
				{
					InOutFiles.Add(File);
				}
			}
		}

		// Number of reports whose outcome actually reverted an object's state: a
		// pre-state applied or a creation destroyed. Every skipped record is
		// left out, so a count short of the total means records went unapplied.
		static int32 CountRolledBack(const TArray<FAgentRecordRestoreReport>& Reports)
		{
			int32 NumRolledBack = 0;
			for (const FAgentRecordRestoreReport& Report : Reports)
			{
				if (Report.Outcome == EAgentRecordRestoreOutcome::Restored
					|| Report.Outcome == EAgentRecordRestoreOutcome::DestroyedCreated)
				{
					++NumRolledBack;
				}
			}
			return NumRolledBack;
		}
	}

// Tool-call scope pairing a capture window with the wrapped backend's scope.
// Holds the backend weakly: a tool call can outlive the web application's
// teardown, in which case the window is already gone and only the inner scope
// still needs its lifecycle calls.
class FAgentUndoStagingBackend::FScope final : public IToolCallScope
{
public:
	FScope(
		TWeakPtr<FAgentUndoStagingBackend> InBackend,
		TUniquePtr<IToolCallScope> InInnerScope,
		bool bInWindowOpen,
		TWeakObjectPtr<UTransactor> InCaptureBuffer)
		: Backend(MoveTemp(InBackend))
		, InnerScope(MoveTemp(InInnerScope))
		, bWindowOpen(bInWindowOpen)
		, CaptureBuffer(MoveTemp(InCaptureBuffer))
	{
	}

	virtual ~FScope() override
	{
		// Destroyed without Complete or Abort: discard the window without
		// restoring, matching the interface contract.
		if (bWindowOpen)
		{
			if (TSharedPtr<FAgentUndoStagingBackend> PinnedBackend = Backend.Pin())
			{
				PinnedBackend->GetUndoManager().DiscardCaptureWindow();
			}
		}
	}

	// TODO: Complete, Abort and the destructor act on whichever window the manager
	// has open, not this scope's, so a DropAll followed by another tool call means
	// the wrong window is committed or discarded. Per-tool-call windows key by id
	// and close it.
	virtual void Complete() override
	{
		if (bWindowOpen)
		{
			if (TSharedPtr<FAgentUndoStagingBackend> PinnedBackend = Backend.Pin())
			{
				PinnedBackend->GetUndoManager().CommitCaptureWindow();
			}
			bWindowOpen = false;
			// Dropped here rather than left to the manager marking the buffer
			// garbage: a close that cannot unregister the buffer leaves it alive,
			// and this call is over either way.
			CaptureBuffer.Reset();
		}
		if (InnerScope)
		{
			InnerScope->Complete();
		}
	}

	virtual void Abort() override
	{
		if (bWindowOpen)
		{
			if (TSharedPtr<FAgentUndoStagingBackend> PinnedBackend = Backend.Pin())
			{
				const TArray<FAgentRecordRestoreReport> Reports =
					PinnedBackend->GetUndoManager().AbortCaptureWindow();
				if (!Reports.IsEmpty())
				{
					UE_LOGF(LogAIAssistant, Log,
						"Agent undo: rolled back %d of %d change(s) from a failed tool call",
						AgentUndoStagingBackend::CountRolledBack(Reports), Reports.Num());
				}
			}
			bWindowOpen = false;
			CaptureBuffer.Reset();
		}
		if (InnerScope)
		{
			InnerScope->Abort();
		}
	}

	virtual TWeakObjectPtr<UTransactor> GetCaptureBuffer() const override
	{
		return CaptureBuffer;
	}

private:
	TWeakPtr<FAgentUndoStagingBackend> Backend;
	TUniquePtr<IToolCallScope> InnerScope;
	bool bWindowOpen = false;

	/** Buffer this call's edits are captured into; dropped when the call ends. */
	TWeakObjectPtr<UTransactor> CaptureBuffer;
};

FAgentUndoStagingBackend::FAgentUndoStagingBackend(
	TSharedPtr<IAgentStagingBackend> InInnerBackend)
	: InnerBackend(MoveTemp(InInnerBackend))
	, UndoManager(MakeUnique<FAgentUndoManager>())
{
	// Raw capture is safe: this backend owns the manager, the manager clears
	// the callback in its own destructor, and it is declared last so any
	// teardown notification would still see live members.
	UndoManager->SetOnEntriesChanged(
		[this](const TArray<FString>& ConversationIds)
		{
			for (const FString& ConversationId : ConversationIds)
			{
				EmitPendingFileList(ConversationId);
			}
		});

	// Raw is safe: the hook requires the game thread, as does this object's
	// destruction, so Remove below can never race a broadcast in flight.
	PreSavePackageHandle = UPackage::PreSavePackageWithContextEvent.AddRaw(
		this, &FAgentUndoStagingBackend::HandlePackagePreSave);
}

FAgentUndoStagingBackend::~FAgentUndoStagingBackend()
{
	UPackage::PreSavePackageWithContextEvent.Remove(PreSavePackageHandle);
}

FAgentUndoManager& FAgentUndoStagingBackend::GetUndoManager()
{
	return *UndoManager;
}

FName FAgentUndoStagingBackend::GetBackendName() const
{
	return FName(TEXT("AgentUndo"));
}

TValueOrError<TUniquePtr<IToolCallScope>, FString> FAgentUndoStagingBackend::BeginToolCall(
	const FString& ToolCallName,
	const TOptional<FString>& ToolCallId,
	const FString& ConversationId)
{
	bool bWindowOpen = false;
	{
		TValueOrError<void, FString> WindowResult =
			UndoManager->OpenCaptureWindow(ConversationId, ToolCallName);
		if (WindowResult.HasError())
		{
			// The undo queue must never block a tool; run without rollback.
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo: capture unavailable for tool call '%ls' (%ls); "
				"the call runs without rollback support",
				*ToolCallName, *WindowResult.GetError());
		}
		else
		{
			bWindowOpen = true;
		}
	}

	TUniquePtr<IToolCallScope> InnerScope;
	if (InnerBackend)
	{
		TValueOrError<TUniquePtr<IToolCallScope>, FString> InnerResult =
			InnerBackend->BeginToolCall(ToolCallName, ToolCallId, ConversationId);
		if (InnerResult.HasError())
		{
			// The tool will not run; nothing was captured yet.
			if (bWindowOpen)
			{
				UndoManager->DiscardCaptureWindow();
			}
			return MakeError(InnerResult.StealError());
		}
		InnerScope = InnerResult.StealValue();
	}

	// Read now, while this call's window is the open one. Asking later would
	// answer for whatever window is open then, which need not be this call's.
	TWeakObjectPtr<UTransactor> CaptureBuffer;
	if (bWindowOpen)
	{
		CaptureBuffer = UndoManager->GetCaptureBuffer();
	}

	return MakeValue(TUniquePtr<IToolCallScope>(MakeUnique<FScope>(
		AsWeak(), MoveTemp(InnerScope), bWindowOpen, MoveTemp(CaptureBuffer))));
}

void FAgentUndoStagingBackend::OnPendingFileDecision(const FOnPendingFileDecisionOptions& Options)
{
	const FString& ConversationId = Options.ConversationId.Id;
	const TSet<FString> DecidedPackageNames = UndoManager->GetTouchedPackageNames(ConversationId);
	for (auto It = PackagesCreatedByAgent.CreateIterator(); It; ++It)
	{
		// A package that has since been discarded can never name a row again,
		// so drop it here rather than letting stale entries accumulate.
		const UPackage* Package = It->Get();
		if (!Package || DecidedPackageNames.Contains(Package->GetName()))
		{
			It.RemoveCurrent();
		}
	}
	if (Options.bAccepted || InnerBackend)
	{
		// Accept keeps the work. On reject with a file-level backend wrapped,
		// that backend owns rollback (disk state is authoritative); replaying
		// our in-memory records on top of its revert would fight it.
		UndoManager->DropConversation(ConversationId);
	}
	else
	{
		// No file-level backend: the undo queue is the rollback mechanism.
		const TArray<FAgentRecordRestoreReport> Reports =
			UndoManager->UndoAllEntries(ConversationId);
		UE_LOGF(LogAIAssistant, Log,
			"Agent undo: rejected conversation '%ls'; rolled back %d of %d change(s)",
			*ConversationId, AgentUndoStagingBackend::CountRolledBack(Reports), Reports.Num());
	}

	if (InnerBackend)
	{
		InnerBackend->OnPendingFileDecision(Options);
	}
}

void FAgentUndoStagingBackend::SetOnUpdatePendingFileList(
	FOnUpdatePendingFileList InOnUpdatePendingFileList)
{
	OnUpdatePendingFileList = MoveTemp(InOnUpdatePendingFileList);
	if (!InnerBackend)
	{
		return;
	}
	if (!OnUpdatePendingFileList)
	{
		InnerBackend->SetOnUpdatePendingFileList(nullptr);
		return;
	}
	// Route the inner backend's updates through the merge so both layers'
	// files stay visible in every emission.
	InnerBackend->SetOnUpdatePendingFileList(
		[WeakThis = AsWeak()](FUpdatePendingFileListOptions Options)
		{
			TSharedPtr<FAgentUndoStagingBackend> This = WeakThis.Pin();
			if (!This || !This->OnUpdatePendingFileList)
			{
				return;
			}
			if (Options.ConversationId.IsSet())
			{
				AgentUndoStagingBackend::AppendUniqueFiles(
					Options.Files,
					This->GetOwnPendingFiles(Options.ConversationId->Id));
			}
			This->OnUpdatePendingFileList(MoveTemp(Options));
		});
}

TArray<FPendingFileMetadata> FAgentUndoStagingBackend::GetPendingFiles(
	const FString& ConversationId) const
{
	TArray<FPendingFileMetadata> Files;
	if (InnerBackend)
	{
		// The file-level backend's metadata is authoritative for shared files.
		Files = InnerBackend->GetPendingFiles(ConversationId);
	}
	AgentUndoStagingBackend::AppendUniqueFiles(Files, GetOwnPendingFiles(ConversationId));
	return Files;
}

void FAgentUndoStagingBackend::Reset()
{
	UndoManager->DropAll(TEXT("staging backend reset"));
	PackagesCreatedByAgent.Reset();
	if (InnerBackend)
	{
		InnerBackend->Reset();
	}
}

TArray<FPendingFileMetadata> FAgentUndoStagingBackend::GetOwnPendingFiles(
	const FString& ConversationId) const
{
	TArray<FPendingFileMetadata> Files;
	for (const FString& PackageName : UndoManager->GetTouchedPackageNames(ConversationId))
	{
		TOptional<EPendingFileStatus> KnownStatus;
		if (WasPackageCreatedByAgent(PackageName))
		{
			KnownStatus = EPendingFileStatus::Added;
		}
		if (TOptional<FPendingFileMetadata> File =
				MakePendingFileForPackage(PackageName, KnownStatus))
		{
			Files.Add(MoveTemp(*File));
		}
	}
	return Files;
}

void FAgentUndoStagingBackend::RecordPackageCreatedByAgent(UPackage& Package)
{
	PackagesCreatedByAgent.Add(&Package);
}

bool FAgentUndoStagingBackend::WasPackageCreatedByAgent(const FString& LongPackageName) const
{
	// Enforced rather than only documented: FindPackage is fatal while garbage
	// collection holds the UObject hash tables or while package data is being
	// serialized, so reaching this from inside a save is the easy mistake.
	check(IsInGameThread());

	UPackage* Package = FindPackage(nullptr, *LongPackageName);
	return Package && PackagesCreatedByAgent.Contains(Package);
}

void FAgentUndoStagingBackend::HandlePackagePreSave(
	UPackage* Package, FObjectPreSaveContext Context)
{
	// The undo manager, the created-package set, and this object's own
	// destruction all belong to the game thread. A save raised on a worker
	// cannot be served here, so the package reports Modified rather than
	// Added; ensure rather than check because the engine's only broadcaster
	// is documented game-thread-only and this is not known to happen.
	if (!ensure(IsInGameThread()))
	{
		return;
	}

	// A procedural save carries no user or agent edit, so it should not be
	// treated as an agent edit.
	if (!Package
		|| Context.IsProceduralSave()
		|| !UndoManager->IsCaptureWindowOpen()
		|| !Package->HasAnyPackageFlags(PKG_NewlyCreated))
	{
		return;
	}
	RecordPackageCreatedByAgent(*Package);
}

void FAgentUndoStagingBackend::EmitPendingFileList(const FString& ConversationId)
{
	if (!OnUpdatePendingFileList)
	{
		return;
	}
	FUpdatePendingFileListOptions Options;
	Options.ConversationId.Emplace(MakeConversationId(ConversationId));
	Options.Files = GetPendingFiles(ConversationId);
	OnUpdatePendingFileList(MoveTemp(Options));
}

} // namespace UE::AIAssistant
