// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Editor/TransBuffer.h"

namespace UE::AIAssistant
{

// Manager for creating and managing multiple independent transaction buffers.
// Allows for the creation of separate undo buffers that temporarily override the global buffer.
class FTransactionBufferManager
{
public:
	// Get an existing transaction buffer by name.
	//
	// @param BufferName Name of the transaction buffer to retrieve
	// @return The transaction buffer if found, nullptr otherwise
	static TObjectPtr<UTransBuffer> GetTransactionBuffer(const FString& BufferName);

	// Create a new transaction buffer with the given name.
	// If a buffer with this name already exists, returns the existing buffer.
	//
	// @param BufferName Unique name for the transaction buffer
	// @return The created or existing transaction buffer
	static TObjectPtr<UTransBuffer> GetOrCreateTransactionBuffer(const FString& BufferName);

	// Register an externally constructed transaction buffer (e.g. a UTransBuffer
	// subclass) under a name. The buffer is rooted and initialized with the same
	// size as GetOrCreateTransactionBuffer results and is then managed like a
	// created buffer. Callers must not have called Initialize() on it themselves.
	//
	// @param BufferName Unique name for the transaction buffer
	// @param Buffer Uninitialized buffer to register
	// @return True if registered; false for null buffers, taken names, or a
	//         buffer that is already registered under another name
	static bool RegisterTransactionBuffer(const FString& BufferName, UTransBuffer* Buffer);
	
	// Destroy a transaction buffer by name.
	// Removes it from the registry and releases the root reference.
	// Cannot destroy a buffer that is currently active as an override.
	//
	// @param BufferName Name of the transaction buffer to destroy
	// @return True if the buffer was destroyed, false if not found or currently active
	static bool DestroyTransactionBuffer(const FString& BufferName);

	// Shutdown and cleanup all transaction buffers.
	// Should be called during module shutdown.
	// Restores any active overrides and clears all registered buffers.
	static void Shutdown();

	// Override the global undo buffer with the provided buffer.
	// The original global undo buffer is saved on first call and can be restored at any time.
	//
	// @param OverrideBuffer The transaction buffer to use as override.
	// @return True if the override was set successfully, false otherwise.
	static bool SetOverrideBuffer(UTransactor* OverrideBuffer);

	// Clears the current override and restores the global undo buffer that was saved when
	// SetOverrideBuffer was first called.
	static void RestoreGlobalBuffer();

	// Check if there is currently an override buffer active.
	//
	// @return True if an override buffer is active, false otherwise
	static bool IsOverrideActive();

	// Extract all package path names from an undo stack.
	// Iterates through active transactions (those that haven't been undone) starting at
	// StartIndex and collects the package paths of all objects that were modified.
	//
	// @param UndoStack The transaction buffer to extract filenames from
	// @param StartIndex First active-transaction index to include (clamped to >= 0). Use this
	//        to read only the transactions added after a saved anchor index.
	// @return Set of package path names for all modified objects
	static TSet<FString> GetFilenamesFromUndoStack(
		const UTransBuffer* UndoStack, int32 StartIndex = 0);
};

}  // namespace UE::AIAssistant
