// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

/** One running SubmitTool GUI instance. WindowHandle is 0 while the instance has claimed its key but has no window yet. */
struct FSubmitToolInstanceEntry
{
	FString Key;
	uint32 ProcessId = 0;
	uint64 WindowHandle = 0;
};

/** Per-user list of open SubmitTool windows, keyed by P4 server, client and changelist, shared by every install through %LOCALAPPDATA%. */
class FSubmitToolInstanceRegistry
{
public:
	using FIsEntryAlive = TFunction<bool(const FSubmitToolInstanceEntry&)>;

	explicit FSubmitToolInstanceRegistry(FString InFilePath, FIsEntryAlive InIsEntryAlive = &FSubmitToolInstanceRegistry::IsEntryAlive);

	/** Lower-cased, trimmed server and client plus the changelist in canonical decimal, joined with '|'. Empty when the changelist is not a positive number or the server or client is empty. */
	static FString MakeKey(const FString& InServer, const FString& InClient, const FString& InChangelist);
	static FString GetDefaultFilePath();
	static constexpr bool IsSupported()
	{
		return PLATFORM_WINDOWS != 0;
	}
	/** Windows: window belongs to the PID, or (no window) the PID runs this executable. Elsewhere: the PID runs. */
	static bool IsEntryAlive(const FSubmitToolInstanceEntry& InEntry);
	/** Windows: AllowSetForegroundWindow, restore if minimized, SetForegroundWindow. False when the window is gone or off Windows. */
	static bool BringToFront(const FSubmitToolInstanceEntry& InEntry);

	/** Under the lock: drops dead entries; returns the live entry for InKey owned by another process (one with a window first); when none, adds or replaces the entry of InProcessId with InKey and no window, and returns an unset value. */
	TOptional<FSubmitToolInstanceEntry> FindOrClaim(const FString& InKey, uint32 InProcessId);
	/** Read only: the live entry for InKey owned by another process, one with a window first. */
	TOptional<FSubmitToolInstanceEntry> Find(const FString& InKey, uint32 InProcessId) const;
	/** Under the lock: drops dead entries, then adds or replaces the entry with the same ProcessId. False when the file could not be written. */
	bool Register(const FSubmitToolInstanceEntry& InEntry);
	/** Under the lock: removes the entry of InProcessId and dead entries. */
	void Unregister(uint32 InProcessId);
	/** Entries on disk; empty when the file is missing or corrupt. */
	TArray<FSubmitToolInstanceEntry> LoadEntries() const;

private:
	bool SaveEntries(const TArray<FSubmitToolInstanceEntry>& InEntries);
	TOptional<FSubmitToolInstanceEntry> FindLiveEntry(const TArray<FSubmitToolInstanceEntry>& InEntries, const FString& InKey, uint32 InProcessId) const;
	void RemoveDeadEntries(TArray<FSubmitToolInstanceEntry>& InOutEntries) const;

	FString FilePath;
	FIsEntryAlive IsEntryAliveFunc;
	bool bLoggedSaveFailure = false;
};
