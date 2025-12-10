// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Templates/UnrealTemplate.h"
#include "Types/RepositoryChangedEvent.h"

namespace UE::FileSandboxCore
{
class ISandboxInstance;
}

template<typename OptionalType> struct TOptional;

namespace UE::SandboxedEditing
{
struct FCreateSandboxArgs;
struct FSandboxInfo;
	
/**
 * View model for creating, loading, and querying the active sandbox.
 * 
 * Bridges the sandbox system without exposing it directly.
 * Members added here should have direct corresponding UI elements.
 */
class FSandboxSystemModel : public FNoncopyable
{
public:
	
	FSandboxSystemModel();
	~FSandboxSystemModel();

	/** Creates a new sandbox with the given name. */
	bool CreateNewSandbox(const FCreateSandboxArgs& InArgs);
	/** @return Whether it is valid to call CreateNewSandbox. */
	bool CanCreateNewSandbox(const FString& InName, FText* Reason = nullptr);

	/** Loads the specified sandbox. */
	bool LoadSandbox(const FString& InRootDirectory);
	/** @return Whether the user can join this sandbox (i.e. not yet in this sandbox) */
	bool CanLoadSandbox(const FString& InRootDirectory);
	/** @return Whether this is the active sandbox. */
	bool IsActiveSandbox(const FString& InRootDirectory) const;

	/** Leaves the current sandbox. */
	void LeaveSandbox() const;
	/** @return Whether the sandbox can be left (false if there is no active one). */
	bool CanLeaveSandbox() const { return CanLeaveSandbox(nullptr); }
	/** @return Whether the sandbox can be left (false if there is no active one). */
	bool CanLeaveSandbox(FText* OutReason) const;
	
	/** Deletes the sandbox. */
	void DeleteSandbox(const FString& InSandboxRoot) const;
	/** @return Whether the sandbox can be deleted. */
	bool CanDeleteSandbox(const FString& InSandboxRoot, FText* OutReason = nullptr) const;

	/** Persists all changes */
	void PersistAllChanges() const;
	/** @return Whether all changes can be persisted */
	bool CanPersistAllChanges() const;

	/** Discards all changes */
	void DiscardAllChanges() const;
	/** @return Whether all changes can be discarded */
	bool CanDiscardAllChanges() const; 

	/** @return Path to the root directory of the active sandbox. Empty if none is active. */
	FString GetActiveSandboxPath() const;
	/** @return Name of the currently active sandbox. Empty if none active. */
	FString GetActiveSandboxName() const;
	/** @return Whether there is an active sandbox */
	bool HasActiveSandbox() const;

	/** Enumerates all known sandboxes. */
	void ForEachSandbox(TFunctionRef<void(const FSandboxInfo& InRoot)> InProcess) const;
	/** @return The sandboxes we know of. */
	TArray<FSandboxInfo> GetKnownSandboxes() const;
	
	/** @return Info about the sandbox. Unset if sandbox does not exist. */
	TOptional<FSandboxInfo> GetSandboxInfo(const FString& InSandboxRoot) const;
	/** Sets the sandbox description. */
	void SetDescription(const FString& InSandboxRoot, const FString& InDescription) const;
	
	/** Invoked when the result of GetKnownSandboxes may have changed. */
	FSimpleMulticastDelegate& OnKnownSandboxesChanged() { return OnKnownSandboxesChangedDelegate; }
	
	/** Invoked when the a new sandbox is loaded. */
	FSimpleMulticastDelegate& OnLoadSandbox() { return OnLoadSandboxDelegate; }
	/** Invoked when the current sandbox is left. */
	FSimpleMulticastDelegate& OnLeaveSandbox() { return OnLeaveSandboxDelegate; }
		
private:
	
	/** Invoked when the result of GetKnownSandboxes may have changed. */
	FSimpleMulticastDelegate OnKnownSandboxesChangedDelegate;
	
	/** Invoked when the a new sandbox is loaded. */
	FSimpleMulticastDelegate OnLoadSandboxDelegate;
	/** Invoked when the current sandbox is left. */
	FSimpleMulticastDelegate OnLeaveSandboxDelegate;
	
	void OnSandboxesChanged(const FileSandboxCore::FRepositoryChangedEvent&) const { OnKnownSandboxesChangedDelegate.Broadcast(); }
	void OnMetaDataChanged(const FString&) const { OnKnownSandboxesChangedDelegate.Broadcast(); }
	
	void BroadcastOnLoadSandbox(FileSandboxCore::ISandboxInstance&) { OnLoadSandboxDelegate.Broadcast(); }
	void BroadcastOnLeaveSandbox() { OnLeaveSandboxDelegate.Broadcast(); }
};
}

