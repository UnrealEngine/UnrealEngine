// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/LoreRuntime.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformProcess.h"
#include "Logging/SubmitToolLog.h"
#include "Misc/OutputDeviceFile.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

#if WITH_LORE
extern "C" {
#include "lore.h"
}
#endif // WITH_LORE

namespace LoreRuntimePrivate
{
	FCriticalSection Mutex;
	bool bAttempted = false;
	bool bInitialized = false;
	bool bAbandonedOperation = false;
	int32 RunningOperations = 0;
	FString InitError;
	void* DllHandle = nullptr;

#if WITH_LORE
	// Lore and UE take alignment and size in opposite order.
	void* Allocate(size_t Alignment, size_t Size)
	{
		return FMemory::Malloc(Size, Alignment);
	}

	void* AllocateZeroed(size_t Alignment, size_t Size)
	{
		return FMemory::MallocZeroed(Size, Alignment);
	}

	void* Reallocate(void* Pointer, size_t Alignment, size_t Size)
	{
		return FMemory::Realloc(Pointer, Size, Alignment);
	}

	void Dealloc(void* Pointer)
	{
		FMemory::Free(Pointer);
	}

	void BackupLogFiles(const FString& InLogDirectory, const FString& InLogFileName)
	{
		TArray<FString> LogFiles;
		IFileManager::Get().FindFiles(LogFiles, *FString::Printf(TEXT("%s/%s*.log"), *InLogDirectory, *InLogFileName), true, false);
		for (const FString& LogFile : LogFiles)
		{
			const FString FullPath = FPaths::Combine(InLogDirectory, LogFile);
			if (!FOutputDeviceFile::IsBackupCopy(*FullPath))
			{
				FOutputDeviceFile::CreateBackupCopy(*FullPath);
				IFileManager::Get().Delete(*FullPath, false, false, true);
			}
		}
	}

	bool InitializeLocked(FString& OutError)
	{
		const FString LibraryName = FLoreRuntime::GetLibraryName();
		const FString LogFileName = TEXT("Lore");
		const FString LogDirectory = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*FPaths::GetPath(FPlatformOutputDevices::GetAbsoluteLogFilename()));
		BackupLogFiles(LogDirectory, LogFileName);
		FPlatformMisc::SetEnvironmentVar(TEXT("LORE_LOG_DIRECTORY"), *LogDirectory);
		FPlatformMisc::SetEnvironmentVar(TEXT("LORE_LOG_INTERVAL"), TEXT("infinite"));

		// On Windows the library is delay-loaded: this explicit load is what makes a missing or blocked
		// lore.dll an error here rather than a fault on the first Lore call.
		DllHandle = FPlatformProcess::GetDllHandle(*LibraryName);
		if (DllHandle == nullptr)
		{
			OutError = FString::Printf(TEXT("the Lore library '%s' could not be loaded (it is installed with SubmitTool; error %u). Reinstall SubmitTool, or use -provider perforce for a Perforce workspace."),
				*LibraryName, FPlatformMisc::GetLastError());
			return false;
		}

		// Before any other call: once the library has allocated, the allocator can no longer change.
		if (lore_set_allocator(&Allocate, &AllocateZeroed, &Reallocate, &Dealloc) != 0)
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: the SDK had already allocated, so its allocations are not routed through the engine allocator.");
		}

		const FString BinaryVersion = UTF8_TO_TCHAR(lore_version());
		OutError = FLoreRuntime::EvaluateVersion(BinaryVersion, TEXT(LORE_INTERFACE_VERSION));
		if (!OutError.IsEmpty())
		{
			OutError = FString::Printf(TEXT("the Lore library '%s' does not match this build: %s"), *LibraryName, *OutError);
			return false;
		}

		const int32 NumThreads = FMath::Min(64, FPlatformMisc::NumberOfWorkerThreadsToSpawn());
		if (lore_set_thread_limit(static_cast<uintptr_t>(NumThreads)) != 0)
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: the SDK runtime was already running; its thread limit is not set.");
		}

		if (!LogDirectory.IsEmpty())
		{
			const FTCHARToUTF8 DirectoryUtf8(*LogDirectory);
			const FTCHARToUTF8 PrefixUtf8(*LogFileName);
			lore_log_config_t SdkLogConfig = {};
			SdkLogConfig.file = 1;
			SdkLogConfig.file_rolling = 0;
			SdkLogConfig.level = LORE_LOG_LEVEL_DEBUG;
			SdkLogConfig.file_path = lore_string_t{ DirectoryUtf8.Get(), static_cast<uintptr_t>(DirectoryUtf8.Length()) };
			SdkLogConfig.file_prefix = lore_string_t{ PrefixUtf8.Get(), static_cast<uintptr_t>(PrefixUtf8.Length()) };
			if (lore_log_configure(&SdkLogConfig) != 0)
			{
				UE_LOGF(LogSubmitToolDebug, Warning, "Lore: the SDK log could not be routed to %ls.", *LogDirectory);
			}
		}

		UE_LOGF(LogSubmitToolDebug, Display, "Lore: initialized the Lore SDK %ls from %ls.", *BinaryVersion, *LibraryName);
		return true;
	}
#endif // WITH_LORE
}

bool FLoreRuntime::Initialize(FString& OutError)
{
	using namespace LoreRuntimePrivate;
	FScopeLock Lock(&Mutex);
	if (!bAttempted)
	{
		bAttempted = true;
#if WITH_LORE
		bInitialized = InitializeLocked(InitError);
#else
		InitError = TEXT("this build has no Lore support (the Lore SDK was not compiled in)");
#endif // WITH_LORE
		if (!bInitialized)
		{
			UE_LOGF(LogSubmitTool, Error, "Lore: %ls", *InitError);
		}
	}
	OutError = InitError;
	return bInitialized;
}

bool FLoreRuntime::IsInitialized()
{
	FScopeLock Lock(&LoreRuntimePrivate::Mutex);
	return LoreRuntimePrivate::bInitialized;
}

void FLoreRuntime::Shutdown()
{
	using namespace LoreRuntimePrivate;
	FScopeLock Lock(&Mutex);
#if WITH_LORE
	if (bInitialized && (bAbandonedOperation || RunningOperations > 0))
	{
		UE_LOGF(LogSubmitToolDebug, Warning, "Lore: an operation is still running; the Lore SDK is not shut down.");
	}
	else if (bInitialized)
	{
		lore_shutdown();
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: shut down the Lore SDK.");
	}
#endif // WITH_LORE
	bInitialized = false;
	// The library stays mapped: LoreCore objects destroyed later may still reference it.
}

void FLoreRuntime::NoteAbandonedOperation()
{
	FScopeLock Lock(&LoreRuntimePrivate::Mutex);
	LoreRuntimePrivate::bAbandonedOperation = true;
}

bool FLoreRuntime::TryBeginOperation()
{
	FScopeLock Lock(&LoreRuntimePrivate::Mutex);
	if (!LoreRuntimePrivate::bInitialized)
	{
		return false;
	}
	++LoreRuntimePrivate::RunningOperations;
	return true;
}

void FLoreRuntime::EndOperation()
{
	FScopeLock Lock(&LoreRuntimePrivate::Mutex);
	--LoreRuntimePrivate::RunningOperations;
}

bool FLoreRuntime::IsCompiledIn()
{
	return WITH_LORE != 0;
}

FString FLoreRuntime::GetLibraryName()
{
#if WITH_LORE
	return TEXT(LORE_LIBRARY_NAME);
#else
	return FString();
#endif // WITH_LORE
}

FString FLoreRuntime::EvaluateVersion(const FString& InBinaryVersion, const FString& InHeaderVersion)
{
	// lore_version is the interface version, then "+" and the build name.
	if (InBinaryVersion.IsEmpty())
	{
		return FString::Printf(TEXT("it reports no version, expected '%s'"), *InHeaderVersion);
	}
	if (InBinaryVersion != InHeaderVersion && !InBinaryVersion.StartsWith(InHeaderVersion + TEXT("+"), ESearchCase::CaseSensitive))
	{
		return FString::Printf(TEXT("it is version '%s', expected '%s'"), *InBinaryVersion, *InHeaderVersion);
	}
	return FString();
}
