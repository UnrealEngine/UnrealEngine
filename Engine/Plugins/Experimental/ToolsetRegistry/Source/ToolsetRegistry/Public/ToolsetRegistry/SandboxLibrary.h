// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Types/SandboxedFileChangeInfo.h"

namespace UE::ToolsetRegistry
{
	/** Provides static access to the globally active FileSandbox instance. */
	class TOOLSETREGISTRY_API FGlobalSandbox
	{
	public:
		/** Returns whether a sandbox is currently active. */
		static bool IsActive();

		/** Returns the name of the active sandbox, or an empty string if none is active. */
		static FString GetActiveName();

		/**
		 * Creates a new sandbox or resumes an existing one by name.
		 * If a different sandbox is already active, it is left before entering the new one.
		 *
		 * @param Name        The name of the sandbox to enter or create.
		 * @param Description Used only when creating a new sandbox; ignored if a sandbox
		 *                    with the given name already exists.
		 * @return True if the named sandbox is now active; false if leaving the current
		 *         sandbox or entering the requested sandbox failed.
		 */
		static bool Enter(const FString& Name, const FString& Description);

		/**
		 * Leaves the active sandbox without deleting it. The sandbox's files are preserved.
		 *
		 * @return True if no sandbox is active after the call.
		 */
		static bool Leave();

		/**
		 * Returns the list of files changed in the active sandbox.
		 * Returns an empty array if no sandbox is active.
		 */
		static TArray<UE::FileSandboxCore::FSandboxedFileChangeInfo> GetChanges();

		/**
		 * Persists sandbox changes to the real filesystem.
		 *
		 * @param Files Files to persist. If empty, all changes are persisted.
		 * @return True on success.
		 */
		static bool Persist(const TArray<FString>& Files);

		/**
		 * Discards all changes in the active sandbox.
		 * The sandbox remains active after the call; call Leave() to exit it.
		 *
		 * @return True on success.
		 */
		static bool Discard();

		/**
		 * Discards only the specified files in the active sandbox.
		 * To discard all changes, call Discard() instead.
		 *
		 * @param Files The files to discard. Must be non-empty; passing an empty list
		 *              is treated as a caller error and returns false to avoid silently
		 *              discarding all sandbox changes.
		 * @return True if the files were reverted; false if no sandbox is active or
		 *         Files is empty.
		 */
		static bool DiscardFiles(const TArray<FString>& Files);
	};
}
