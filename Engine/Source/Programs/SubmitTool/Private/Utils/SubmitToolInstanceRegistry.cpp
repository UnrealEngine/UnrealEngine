// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubmitToolInstanceRegistry.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformProcess.h"
#include "Logging/SubmitToolLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SubmitToolCoreUtils.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace UE::SubmitTool::InstanceRegistry::Private
{
#if PLATFORM_WINDOWS
	// A session-local name is enough: the registry file is per user, and one user does not run SubmitTool
	// in two Windows sessions at once. A Global\ name would need extra privileges for no practical gain.
	const TCHAR* const LockName = TEXT("SubmitToolInstanceRegistry");
	constexpr uint64 LockTimeoutNanoseconds = 2'000'000'000ull;
#endif
	constexpr int32 FileVersion = 1;

	/** Serializes read-modify-write of the registry file across processes. A timeout or a missing lock object only logs: losing the lock risks a corrupt file, which reads as empty. */
	class FScopedInstanceRegistryLock
	{
	public:
		FScopedInstanceRegistryLock()
		{
#if PLATFORM_WINDOWS
			Semaphore = FPlatformProcess::NewInterprocessSynchObject(LockName, true, 1);
			if (Semaphore == nullptr)
			{
				UE_LOGF(LogSubmitTool, Warning, "Could not create the open instance registry lock; continuing without it.");
				return;
			}

			bLocked = Semaphore->TryLock(LockTimeoutNanoseconds);
			if (!bLocked)
			{
				UE_LOGF(LogSubmitTool, Warning, "Timed out waiting for the open instance registry lock; continuing without it.");
			}
#endif
		}

		~FScopedInstanceRegistryLock()
		{
#if PLATFORM_WINDOWS
			if (Semaphore != nullptr)
			{
				if (bLocked)
				{
					Semaphore->Unlock();
				}
				FPlatformProcess::DeleteInterprocessSynchObject(Semaphore);
			}
#endif
		}

		FScopedInstanceRegistryLock(const FScopedInstanceRegistryLock&) = delete;
		FScopedInstanceRegistryLock& operator=(const FScopedInstanceRegistryLock&) = delete;

	private:
#if PLATFORM_WINDOWS
		FPlatformProcess::FSemaphore* Semaphore = nullptr;
		bool bLocked = false;
#endif
	};
}

FSubmitToolInstanceRegistry::FSubmitToolInstanceRegistry(FString InFilePath, FIsEntryAlive InIsEntryAlive)
	: FilePath(MoveTemp(InFilePath))
	, IsEntryAliveFunc(MoveTemp(InIsEntryAlive))
{
}

FString FSubmitToolInstanceRegistry::MakeKey(const FString& InServer, const FString& InClient, const FString& InChangelist)
{
	// Server and client compare case-insensitively: P4V and scripts pass the same names with different casing,
	// and Perforce client names are case-insensitive on our servers. A case-sensitive key would miss real matches.
	const FString Server = InServer.TrimStartAndEnd().ToLower();
	const FString Client = InClient.TrimStartAndEnd().ToLower();
	const FString Changelist = InChangelist.TrimStartAndEnd();
	if (Server.IsEmpty() || Client.IsEmpty() || Changelist.IsEmpty())
	{
		return FString();
	}

	// IsNumeric accepts a sign and a decimal point; a changelist is digits only.
	for (const TCHAR Character : Changelist)
	{
		if (!FChar::IsDigit(Character))
		{
			return FString();
		}
	}

	const int64 ChangelistNumber = FCString::Atoi64(*Changelist);
	if (ChangelistNumber <= 0)
	{
		return FString();
	}

	return FString::Printf(TEXT("%s|%s|%s"), *Server, *Client, *LexToString(ChangelistNumber));
}

FString FSubmitToolInstanceRegistry::GetDefaultFilePath()
{
	return FPaths::Combine(FSubmitToolCoreUtils::GetLocalAppDataPath(), TEXT("SubmitTool"), TEXT("OpenInstances.json"));
}

bool FSubmitToolInstanceRegistry::IsEntryAlive(const FSubmitToolInstanceEntry& InEntry)
{
	if (InEntry.ProcessId == 0)
	{
		return false;
	}

#if PLATFORM_WINDOWS
	if (InEntry.WindowHandle != 0)
	{
		// HWND ownership guards against a reused PID.
		const HWND WindowHandle = reinterpret_cast<HWND>(static_cast<UPTRINT>(InEntry.WindowHandle));
		if (!::IsWindow(WindowHandle))
		{
			return false;
		}

		DWORD WindowProcessId = 0;
		::GetWindowThreadProcessId(WindowHandle, &WindowProcessId);
		return WindowProcessId == InEntry.ProcessId;
	}

	if (!FPlatformProcess::IsApplicationRunning(InEntry.ProcessId))
	{
		return false;
	}

	// A pending entry has no window to check, so a reused PID is told apart by its executable.
	const FString ApplicationName = FPaths::GetBaseFilename(FPlatformProcess::GetApplicationName(InEntry.ProcessId));
	return ApplicationName.Equals(FPlatformProcess::ExecutableName(true), ESearchCase::IgnoreCase);
#else
	return FPlatformProcess::IsApplicationRunning(InEntry.ProcessId);
#endif
}

bool FSubmitToolInstanceRegistry::BringToFront(const FSubmitToolInstanceEntry& InEntry)
{
#if PLATFORM_WINDOWS
	const HWND WindowHandle = reinterpret_cast<HWND>(static_cast<UPTRINT>(InEntry.WindowHandle));
	if (InEntry.WindowHandle == 0 || !::IsWindow(WindowHandle))
	{
		return false;
	}

	::AllowSetForegroundWindow(static_cast<DWORD>(InEntry.ProcessId));
	if (::IsIconic(WindowHandle))
	{
		::ShowWindow(WindowHandle, SW_RESTORE);
	}

	if (!::SetForegroundWindow(WindowHandle))
	{
		UE_LOGF(LogSubmitTool, Warning, "Windows refused to bring the SubmitTool window of process %u to the front; its taskbar button flashes instead.", InEntry.ProcessId);
	}
	return true;
#else
	return false;
#endif
}

TOptional<FSubmitToolInstanceEntry> FSubmitToolInstanceRegistry::FindOrClaim(const FString& InKey, uint32 InProcessId)
{
	using namespace UE::SubmitTool::InstanceRegistry::Private;
	FScopedInstanceRegistryLock Lock;

	TArray<FSubmitToolInstanceEntry> Entries = LoadEntries();
	RemoveDeadEntries(Entries);

	TOptional<FSubmitToolInstanceEntry> Found = FindLiveEntry(Entries, InKey, InProcessId);
	if (!Found.IsSet())
	{
		Entries.RemoveAll([InProcessId](const FSubmitToolInstanceEntry& InEntry) { return InEntry.ProcessId == InProcessId; });
		Entries.Add({ InKey, InProcessId, 0 });
	}

	SaveEntries(Entries);
	return Found;
}

TOptional<FSubmitToolInstanceEntry> FSubmitToolInstanceRegistry::Find(const FString& InKey, uint32 InProcessId) const
{
	using namespace UE::SubmitTool::InstanceRegistry::Private;
	// Writers truncate and rewrite the file in place; an unlocked read can see it empty mid-write.
	FScopedInstanceRegistryLock Lock;

	return FindLiveEntry(LoadEntries(), InKey, InProcessId);
}

bool FSubmitToolInstanceRegistry::Register(const FSubmitToolInstanceEntry& InEntry)
{
	using namespace UE::SubmitTool::InstanceRegistry::Private;
	FScopedInstanceRegistryLock Lock;

	TArray<FSubmitToolInstanceEntry> Entries = LoadEntries();
	const uint32 ProcessId = InEntry.ProcessId;
	// Entries are unique per process, not per key. Two live processes can hold the same key by design:
	// a -cl=default launch that learns its changelist late, and a -from-editor or -enablelocks launch that never forwards.
	// Forwarding picks any live entry for the key, so a duplicate still focuses a valid window.
	Entries.RemoveAll([ProcessId](const FSubmitToolInstanceEntry& InExisting) { return InExisting.ProcessId == ProcessId; });
	RemoveDeadEntries(Entries);
	Entries.Add(InEntry);

	return SaveEntries(Entries);
}

void FSubmitToolInstanceRegistry::Unregister(uint32 InProcessId)
{
	using namespace UE::SubmitTool::InstanceRegistry::Private;
	FScopedInstanceRegistryLock Lock;

	TArray<FSubmitToolInstanceEntry> Entries = LoadEntries();
	Entries.RemoveAll([InProcessId](const FSubmitToolInstanceEntry& InEntry) { return InEntry.ProcessId == InProcessId; });
	RemoveDeadEntries(Entries);

	SaveEntries(Entries);
}

TArray<FSubmitToolInstanceEntry> FSubmitToolInstanceRegistry::LoadEntries() const
{
	TArray<FSubmitToolInstanceEntry> Entries;

	FString FileContent;
	if (!FFileHelper::LoadFileToString(FileContent, *FilePath))
	{
		return Entries;
	}

	TSharedPtr<FJsonObject> RootObject;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContent);
	const TArray<TSharedPtr<FJsonValue>>* Instances = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid() || !RootObject->TryGetArrayField(TEXT("Instances"), Instances))
	{
		UE_LOGF(LogSubmitTool, Verbose, "Open instance registry %ls is not valid; treating it as empty.", *FilePath);
		return Entries;
	}

	for (const TSharedPtr<FJsonValue>& Value : *Instances)
	{
		const TSharedPtr<FJsonObject>* InstanceObject = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(InstanceObject))
		{
			continue;
		}

		FSubmitToolInstanceEntry Entry;
		FString WindowText;
		(*InstanceObject)->TryGetStringField(TEXT("Key"), Entry.Key);
		(*InstanceObject)->TryGetNumberField(TEXT("ProcessId"), Entry.ProcessId);
		if ((*InstanceObject)->TryGetStringField(TEXT("Window"), WindowText))
		{
			LexFromString(Entry.WindowHandle, *WindowText);
		}

		if (!Entry.Key.IsEmpty() && Entry.ProcessId != 0)
		{
			Entries.Add(MoveTemp(Entry));
		}
	}

	return Entries;
}

bool FSubmitToolInstanceRegistry::SaveEntries(const TArray<FSubmitToolInstanceEntry>& InEntries)
{
	using namespace UE::SubmitTool::InstanceRegistry::Private;

	TArray<TSharedPtr<FJsonValue>> Instances;
	Instances.Reserve(InEntries.Num());
	for (const FSubmitToolInstanceEntry& Entry : InEntries)
	{
		TSharedRef<FJsonObject> InstanceObject = MakeShared<FJsonObject>();
		InstanceObject->SetStringField(TEXT("Key"), Entry.Key);
		InstanceObject->SetNumberField(TEXT("ProcessId"), Entry.ProcessId);
		// A JSON number loses precision above 2^53, so the 64-bit handle is stored as text.
		InstanceObject->SetStringField(TEXT("Window"), LexToString(Entry.WindowHandle));
		Instances.Add(MakeShared<FJsonValueObject>(MoveTemp(InstanceObject)));
	}

	TSharedRef<FJsonObject> RootObject = MakeShared<FJsonObject>();
	RootObject->SetNumberField(TEXT("Version"), FileVersion);
	RootObject->SetArrayField(TEXT("Instances"), MoveTemp(Instances));

	FString FileContent;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&FileContent);
	if (!FJsonSerializer::Serialize(RootObject, Writer))
	{
		UE_LOGF(LogSubmitTool, Warning, "Could not serialize the open instance registry.");
		return false;
	}

	if (!FFileHelper::SaveStringToFile(FileContent, *FilePath))
	{
		// Callers retry every tick, so only the first failure is a Warning.
		UE_CLOGF(!bLoggedSaveFailure, LogSubmitTool, Warning, "Could not write the open instance registry %ls.", *FilePath);
		UE_CLOGF(bLoggedSaveFailure, LogSubmitTool, Verbose, "Could not write the open instance registry %ls.", *FilePath);
		bLoggedSaveFailure = true;
		return false;
	}

	bLoggedSaveFailure = false;
	return true;
}

TOptional<FSubmitToolInstanceEntry> FSubmitToolInstanceRegistry::FindLiveEntry(const TArray<FSubmitToolInstanceEntry>& InEntries, const FString& InKey, uint32 InProcessId) const
{
	TOptional<FSubmitToolInstanceEntry> PendingEntry;
	for (const FSubmitToolInstanceEntry& Entry : InEntries)
	{
		if (Entry.ProcessId == InProcessId || !Entry.Key.Equals(InKey, ESearchCase::CaseSensitive) || !IsEntryAliveFunc(Entry))
		{
			continue;
		}

		if (Entry.WindowHandle != 0)
		{
			return Entry;
		}

		if (!PendingEntry.IsSet())
		{
			PendingEntry = Entry;
		}
	}

	return PendingEntry;
}

void FSubmitToolInstanceRegistry::RemoveDeadEntries(TArray<FSubmitToolInstanceEntry>& InOutEntries) const
{
	InOutEntries.RemoveAll([this](const FSubmitToolInstanceEntry& InEntry) { return !IsEntryAliveFunc(InEntry); });
}
