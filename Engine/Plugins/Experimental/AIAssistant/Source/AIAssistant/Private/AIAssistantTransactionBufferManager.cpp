// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantTransactionBufferManager.h"

#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"

#include "AIAssistantLog.h"

namespace
{
	// Encapsulates all mutable state for the transaction buffer manager.
	struct FTransactionBufferManagerState
	{
		// The original global transaction buffer.
		TObjectPtr<UTransactor> SavedGlobalBuffer;

		// Whether SetOverrideBuffer added the GC root on SavedGlobalBuffer. A
		// buffer that was already rooted (e.g. one owned by this registry) must
		// keep its root when the override is restored.
		bool bSavedGlobalBufferRootAdded = false;

		// Whether an override is currently active.
		bool bIsOverrideActive = false;

		// Registry of plugin-created transaction buffers.
		TMap<FName, TObjectPtr<UTransBuffer>> BufferRegistry;

		// Reset all state to initial values.
		void Reset()
		{
			SavedGlobalBuffer = nullptr;
			bSavedGlobalBufferRootAdded = false;
			bIsOverrideActive = false;
			BufferRegistry.Empty();
		}
	};

	static FTransactionBufferManagerState TransactionBufferManagerState;
}  // namespace

namespace UE::AIAssistant
{

static constexpr int32 DefaultUndoBufferSizeMb = 256;

// Buffer size used for every plugin-owned transaction buffer. This replicates
// the behavior of the global undo buffer initialization found in
// UEditorEngine::CreateTrans().
static SIZE_T GetConfiguredUndoBufferMaxBytes()
{
	check(GConfig);
	int32 UndoBufferSize = -1;
	if (!GConfig->GetInt(TEXT("Undo"), TEXT("UndoBufferSize"),
		UndoBufferSize, GEditorPerProjectIni) || UndoBufferSize < 0)
	{
		UndoBufferSize = DefaultUndoBufferSizeMb;
	}
	return static_cast<SIZE_T>(UndoBufferSize) * 1024 * 1024;
}

TObjectPtr<UTransBuffer> FTransactionBufferManager::GetTransactionBuffer(FName BufferName)
{
	check(IsInGameThread());

	if (TObjectPtr<UTransBuffer>* Result =
		TransactionBufferManagerState.BufferRegistry.Find(BufferName))
	{
		return *Result;
	}
	return nullptr;
}

TObjectPtr<UTransBuffer> FTransactionBufferManager::GetOrCreateTransactionBuffer(
	FName BufferName)
{
	check(IsInGameThread());
	check(GConfig);

	if (TObjectPtr<UTransBuffer> ExistingBuffer = GetTransactionBuffer(BufferName))
	{
		return ExistingBuffer;
	}

	TObjectPtr<UTransBuffer> NewBuffer = NewObject<UTransBuffer>();
	check(NewBuffer);

	NewBuffer->AddToRoot();
	NewBuffer->Initialize(GetConfiguredUndoBufferMaxBytes());
	TransactionBufferManagerState.BufferRegistry.Add(BufferName, NewBuffer);
	return NewBuffer;
}

bool FTransactionBufferManager::RegisterTransactionBuffer(FName BufferName, UTransBuffer* Buffer)
{
	check(IsInGameThread());
	check(GConfig);

	if (!Buffer)
	{
		UE_LOGF(LogAIAssistant, Warning, "RegisterTransactionBuffer: buffer is null");
		return false;
	}
	if (TransactionBufferManagerState.BufferRegistry.Contains(BufferName))
	{
		UE_LOGF(
			LogAIAssistant, Warning,
			"RegisterTransactionBuffer: a buffer named '%ls' already exists",
			*BufferName.ToString());
		return false;
	}
	// One buffer under two names would double-Initialize it and let one name's
	// destroy unroot the other's still-registered entry.
	for (const TPair<FName, TObjectPtr<UTransBuffer>>& Registered :
		TransactionBufferManagerState.BufferRegistry)
	{
		if (Registered.Value.Get() == Buffer)
		{
			UE_LOGF(
				LogAIAssistant, Warning,
				"RegisterTransactionBuffer: this buffer is already registered as '%ls'",
				*Registered.Key.ToString());
			return false;
		}
	}

	Buffer->AddToRoot();
	Buffer->Initialize(GetConfiguredUndoBufferMaxBytes());
	TransactionBufferManagerState.BufferRegistry.Add(BufferName, Buffer);
	return true;
}

bool FTransactionBufferManager::DestroyTransactionBuffer(FName BufferName)
{
	check(IsInGameThread());
	check(GEditor);

	TObjectPtr<UTransBuffer>* BufferPtr =
		TransactionBufferManagerState.BufferRegistry.Find(BufferName);
	if (!BufferPtr)
	{
		return false;
	}

	UTransBuffer* Buffer = BufferPtr->Get();

	// Cannot destroy a buffer that is currently the active override
	if (GEditor->Trans == Buffer)
	{
		UE_LOGF(
			LogAIAssistant, Warning,
			"Cannot destroy transaction buffer '%ls' while it is active as override",
			*BufferName.ToString());
		return false;
	}

	// Cannot destroy the saved global buffer while an override is active
	if (TransactionBufferManagerState.SavedGlobalBuffer == Buffer)
	{
		UE_LOGF(
			LogAIAssistant, Warning,
			"Cannot destroy transaction buffer '%ls' while it is saved as the global buffer",
			*BufferName.ToString());
		return false;
	}

	// Remove from root to allow garbage collection
	if (Buffer)
	{
		Buffer->RemoveFromRoot();
	}

	TransactionBufferManagerState.BufferRegistry.Remove(BufferName);
	return true;
}

void FTransactionBufferManager::Shutdown()
{
	check(IsInGameThread());

	// Restore override back to original global buffer if active
	if (TransactionBufferManagerState.bIsOverrideActive)
	{
		RestoreGlobalBuffer();
	}

	// Remove all buffers from root and clear registry
	for (auto& Pair : TransactionBufferManagerState.BufferRegistry)
	{
		if (Pair.Value)
		{
			Pair.Value->RemoveFromRoot();
		}
	}
	TransactionBufferManagerState.Reset();
}

bool FTransactionBufferManager::SetOverrideBuffer(UTransactor* InOverrideBuffer)
{
	check(IsInGameThread());
	check(GEditor);

	if (!InOverrideBuffer)
	{
		UE_LOGF(
			LogAIAssistant, Warning,
			"SetOverrideBuffer: OverrideBuffer is null, use RestoreGlobalBuffer() to restore");
		return false;
	}

	if (TransactionBufferManagerState.bIsOverrideActive)
	{
		UE_LOGF(
			LogAIAssistant, Warning,
			"SetOverrideBuffer: Cannot set override while another override is active. "
				 "Call RestoreGlobalBuffer() first.");
		return false;
	}

	TransactionBufferManagerState.SavedGlobalBuffer = GEditor->Trans;
	// While the override is active, nothing GC-visible references the saved
	// buffer (GEditor->Trans points at the override and this state is a bare
	// static); root it or any GC during the window collects it. Roots are a
	// flag, not a count, so only add (and later remove) the root if the buffer
	// was not already rooted by someone else.
	TransactionBufferManagerState.bSavedGlobalBufferRootAdded = false;
	if (TransactionBufferManagerState.SavedGlobalBuffer
		&& !TransactionBufferManagerState.SavedGlobalBuffer->IsRooted())
	{
		TransactionBufferManagerState.SavedGlobalBuffer->AddToRoot();
		TransactionBufferManagerState.bSavedGlobalBufferRootAdded = true;
	}
	TransactionBufferManagerState.bIsOverrideActive = true;
	GEditor->Trans = InOverrideBuffer;
	return true;
}

void FTransactionBufferManager::RestoreGlobalBuffer()
{
	check(IsInGameThread());
	check(GEditor);

	if (!TransactionBufferManagerState.bIsOverrideActive)
	{
		UE_LOGF(
			LogAIAssistant, Warning,
			"RestoreGlobalBuffer: No override active (global buffer was never saved)");
		return;
	}

	UTransactor* SavedBuffer = TransactionBufferManagerState.SavedGlobalBuffer;
	if (SavedBuffer && !IsValid(SavedBuffer))
	{
		// The editor is left with the override as its transaction buffer; if
		// that is an agent capture buffer, user undo/redo stays refused.
		UE_LOGF(
			LogAIAssistant, Error,
			"RestoreGlobalBuffer: Saved global buffer was invalid, keeping current buffer");
	}
	else
	{
		GEditor->Trans = SavedBuffer;
	}

	if (SavedBuffer && TransactionBufferManagerState.bSavedGlobalBufferRootAdded)
	{
		SavedBuffer->RemoveFromRoot();
	}
	TransactionBufferManagerState.bSavedGlobalBufferRootAdded = false;
	TransactionBufferManagerState.SavedGlobalBuffer = nullptr;
	TransactionBufferManagerState.bIsOverrideActive = false;
}

bool FTransactionBufferManager::IsOverrideActive()
{
	check(IsInGameThread());

	return TransactionBufferManagerState.bIsOverrideActive;
}

TSet<FString> FTransactionBufferManager::GetFilenamesFromUndoStack(
	const UTransBuffer* UndoStack, int32 StartIndex)
{
	TSet<FString> Filenames;
	if (!UndoStack)
	{
		return Filenames;
	}

	// Only look at transactions that haven't been undone (active transactions),
	// beginning at StartIndex (used to skip everything at/below a saved anchor).
	const int32 ActiveTransactionCount = UndoStack->GetQueueLength() - UndoStack->GetUndoCount();
	for (int32 Index = FMath::Max(0, StartIndex); Index < ActiveTransactionCount; ++Index)
	{
		const FTransaction* Transaction = UndoStack->GetTransaction(Index);
		if (Transaction)
		{
			// Get all objects that were part of this transaction.
			TArray<UObject*> TransactionObjects;
			Transaction->GetTransactionObjects(TransactionObjects);

			for (UObject* Object : TransactionObjects)
			{
				// Get the package that contains this object.
				UPackage* Package = Object ? Object->GetOutermost() : nullptr;
				if (Package)
				{
					FString PackagePath = Package->GetPathName();
					Filenames.Add(MoveTemp(PackagePath));
				}
			}
		}
	}

	return Filenames;
}

}  // namespace UE::AIAssistant

// Console commands for testing and debugging
namespace
{

void SetTransactionBufferOverrideCommand(const TArray<FString>& Args)
{
	using UE::AIAssistant::FTransactionBufferManager;

	if (Args.Num() < 1)
	{
		UE_LOGF(LogAIAssistant, Warning, "Usage: TransactionBuffer.SetOverride <BufferName>");
		return;
	}
	const FString& BufferName = Args[0];
	UTransBuffer* Buffer =
		FTransactionBufferManager::GetOrCreateTransactionBuffer(FName(*BufferName));
	if (Buffer && FTransactionBufferManager::SetOverrideBuffer(Buffer))
	{
		UE_LOGF(
			LogAIAssistant, Log,
			"Set transaction buffer override to '%ls'", *BufferName);
	}
	else
	{
		UE_LOGF(LogAIAssistant, Error,
			"Failed to set transaction buffer override to '%ls'", *BufferName);
	}
}

void RestoreTransactionBufferCommand()
{
	UE::AIAssistant::FTransactionBufferManager::RestoreGlobalBuffer();
	UE_LOGF(LogAIAssistant, Log, "Restored global transaction buffer");
}

void DestroyTransactionBufferCommand(const TArray<FString>& Args)
{
	using UE::AIAssistant::FTransactionBufferManager;

	if (Args.Num() < 1)
	{
		UE_LOGF(LogAIAssistant, Warning, "Usage: TransactionBuffer.Destroy <BufferName>");
		return;
	}

	const FString& BufferName = Args[0];
	if (FTransactionBufferManager::DestroyTransactionBuffer(FName(*BufferName)))
	{
		UE_LOGF(
			LogAIAssistant, Log,
			"Destroyed transaction buffer '%ls'", *BufferName);
	}
	else
	{
		UE_LOGF(
			LogAIAssistant, Error,
			"Failed to destroy transaction buffer '%ls'", *BufferName);
	}
}

FAutoConsoleCommand CCmdSetTransactionBufferOverride(
	TEXT("TransactionBuffer.SetOverride"),
	TEXT("Set an existing transaction buffer as the active override.)")
	TEXT("Usage: TransactionBuffer.SetOverride <BufferName>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&SetTransactionBufferOverrideCommand)
);

FAutoConsoleCommand CCmdRestoreTransactionBuffer(
	TEXT("TransactionBuffer.Restore"),
	TEXT("Restore the global transaction buffer."),
	FConsoleCommandDelegate::CreateStatic(&RestoreTransactionBufferCommand)
);

FAutoConsoleCommand CCmdDestroyTransactionBuffer(
	TEXT("TransactionBuffer.Destroy"),
	TEXT("Destroy a transaction buffer. Usage: TransactionBuffer.Destroy <BufferName>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&DestroyTransactionBufferCommand)
);

} // anonymous namespace
