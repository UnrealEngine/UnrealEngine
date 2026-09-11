// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantTransactionBufferManager.h"

#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"

#include "ToolsetRegistry/TransactionBufferOverride.h"

#include "AIAssistantLog.h"

namespace
{
	// Encapsulates all mutable state for the transaction buffer manager.
	struct FTransactionBufferManagerState
	{
		// Registry of plugin-created transaction buffers.
		TMap<FName, TObjectPtr<UTransBuffer>> BufferRegistry;

		// Reset all state to initial values.
		void Reset()
		{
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

FAutoConsoleCommand CCmdDestroyTransactionBuffer(
	TEXT("TransactionBuffer.Destroy"),
	TEXT("Destroy a transaction buffer. Usage: TransactionBuffer.Destroy <BufferName>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&DestroyTransactionBufferCommand)
);

} // anonymous namespace
