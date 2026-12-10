// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


/*=============================================================================================
	UnixPlatformMisc.h: Unix platform misc functions
==============================================================================================*/

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "Misc/Build.h"

#define UE_DEBUG_BREAK_IMPL() FUnixPlatformMisc::UngrabAllInput(); PLATFORM_BREAK()

class Error;
struct FGenericCrashContext;

/**
 * Unix implementation of the misc OS functions
 */
struct FUnixPlatformMisc : public FGenericPlatformMisc
{
	static CORE_API void PlatformPreInit();
	static CORE_API void PlatformInit();
	static CORE_API void PlatformTearDown();
	static CORE_API void SetGracefulTerminationHandler();
	static CORE_API int32 GetMaxPathLength();

	static CORE_API FString GetEnvironmentVariable(const TCHAR* VariableName);
	static CORE_API void SetEnvironmentVar(const TCHAR* VariableName, const TCHAR* Value);
	static CORE_API TArray<uint8> GetMacAddress();
	static CORE_API bool IsRunningOnBattery();

#if !UE_BUILD_SHIPPING
	static CORE_API bool IsDebuggerPresent();
#endif // !UE_BUILD_SHIPPING

	static CORE_API void LowLevelOutputDebugString(const TCHAR *Message);

	static CORE_API void RequestExit(bool Force, const TCHAR* CallSite = nullptr);
	static CORE_API void RequestExitWithStatus(bool Force, uint8 ReturnCode, const TCHAR* CallSite = nullptr);
	static CORE_API const TCHAR* GetSystemErrorMessage(TCHAR* OutBuffer, int32 BufferCount, int32 Error);
	static CORE_API uint32 GetLastError();
	static CORE_API void SetLastError(uint32 ErrorCode);

	static CORE_API void NormalizePath(FString& InPath);
	static CORE_API void NormalizePath(FStringBuilderBase& InPath);

	static const TCHAR* GetPathVarDelimiter()
	{
		return TEXT(":");
	}

	static CORE_API EAppReturnType::Type MessageBoxExt(EAppMsgType::Type MsgType, const TCHAR* Text, const TCHAR* Caption);

	UE_FORCEINLINE_HINT static void MemoryBarrier()
	{
		__sync_synchronize();
	}

	static CORE_API int32 NumberOfCores();
	static CORE_API int32 NumberOfCoresIncludingHyperthreads();
	static CORE_API FString GetOperatingSystemId();
	static CORE_API bool GetDiskTotalAndFreeSpace(const FString& InPath, uint64& TotalNumberOfBytes, uint64& NumberOfFreeBytes);
	static CORE_API bool GetPageFaultStats(FPageFaultStats& OutStats, EPageFaultFlags Flags=EPageFaultFlags::All);
	static CORE_API bool GetBlockingIOStats(FProcessIOStats& OutStats, EInputOutputFlags Flags=EInputOutputFlags::All);
	static CORE_API bool GetContextSwitchStats(FContextSwitchStats& OutStats, EContextSwitchFlags Flags=EContextSwitchFlags::All);

	/**
	 * Determines the shader format for the platform
	 *
	 * @return	Returns the shader format to be used by that platform
	 */
	static CORE_API const TCHAR* GetNullRHIShaderFormat();

	static CORE_API bool HasCPUIDInstruction();
	static CORE_API FString GetCPUVendor();
	static CORE_API FString GetCPUBrand();
	static CORE_API uint32 GetCPUModelID();
	static CORE_API uint32 GetCPUMicrocodeRevision();

	/**
	 * Uses cpuid instruction to get the vendor string
	 *
	 * @return	CPU info bitfield
	 *
	 *			Bits 0-3	Stepping ID
	 *			Bits 4-7	Model
	 *			Bits 8-11	Family
	 *			Bits 12-13	Processor type (Intel) / Reserved (AMD)
	 *			Bits 14-15	Reserved
	 *			Bits 16-19	Extended model
	 *			Bits 20-27	Extended family
	 *			Bits 28-31	Reserved
	 */
	static CORE_API uint32 GetCPUInfo();

	static CORE_API FString GetPrimaryGPUBrand();

	/**
	 * Ungrabs input (useful before breaking into debugging)
	 */
	static CORE_API void UngrabAllInput();

	/**
	 * Returns whether the program has been started remotely (e.g. over SSH)
	 */
	static CORE_API bool HasBeenStartedRemotely();

#if ENABLE_PGO_PROFILE
	/**
	 * Entry points for one binary's private LLVM profile runtime and counters. Take these addresses inside the binary
	 * so they refer to its hidden runtime symbols. See UE_PGI_PER_BINARY_BOILERPLATE.
	 */
	struct FPGIRuntimeEntryPoints
	{
		void (*ResetCounters)(void) = nullptr;
		int (*WriteFile)(void) = nullptr;
		void (*SetFilename)(const char* FilenamePattern) = nullptr;
	};

	/**
	 * Makes one binary's profile runtime part of PGO collections. Safe to call during static initialization. A binary
	 * that registers while a collection is active joins it. Registering the same entry points twice has no effect.
	 */
	static CORE_API void RegisterPGIRuntime(const FPGIRuntimeEntryPoints& EntryPoints);

	/** Removes a binary's runtime before unloading, writing its active profile unless the process is exiting. */
	static CORE_API void UnregisterPGIRuntime(const FPGIRuntimeEntryPoints& EntryPoints);

	/**
	 * Starts a collection in every registered binary. Each binary writes its own file, named after AbsoluteFileName with
	 * the binary's name inserted before the extension. Monolithic builds write one file.
	 */
	static CORE_API bool StartNewPGOCollection(const FString& AbsoluteFileName);
	static CORE_API bool IsPGIActive();
	static CORE_API bool StopPGOCollectionAndCloseFile();

	/** Writes every registered binary's profile. Returns true if a collection was under way, even if no file could be written. */
	static CORE_API bool StopPGOCollectionAndCloseFile(TArray<FString>& OutWrittenFiles);
#endif

	/**
	 * Determines if return code has been overriden and returns it.
	 *
	 * @param OverriddenReturnCodeToUsePtr pointer to an variable that will hold an overriden return code, if any. Can be null.
	 *
	 * @return true if the error code has been overriden, false if not
	 */
	static CORE_API bool HasOverriddenReturnCode(uint8 * OverriddenReturnCodeToUsePtr);
	static CORE_API void GetOSVersions(FString& out_OSVersionLabel, FString& out_OSSubVersionLabel);
	AUTORTFM_OPEN static CORE_API FString GetOSVersion();
	static CORE_API FString GetLoginId();

	AUTORTFM_OPEN static CORE_API void GetSecureRandomBytes(void* Dest, SIZE_T Size);

	static CORE_API IPlatformChunkInstall* GetPlatformChunkInstall();

	static CORE_API bool SetStoredValues(const FString& InStoreId, const FString& InSectionName, const TMap<FString, FString>& InKeyValues);

	static CORE_API int32 NumberOfWorkerThreadsToSpawn();

	/* Explicitly call this function to setup syscall filters based on a file passed in from the command line
	 * -allowsyscallfilterfile=PATH_TO_FILE
	 */
	static CORE_API bool SetupSyscallFilters();
};

#if ENABLE_PGO_PROFILE

extern "C"
{
	void __llvm_profile_reset_counters(void);
	int __llvm_profile_write_file(void);
	void __llvm_profile_set_filename(const char* FilenamePattern);
}

/** Registers the profile runtime of one binary with Core for the lifetime of that binary. */
struct FUnixPGIRuntimeRegistrant
{
	explicit FUnixPGIRuntimeRegistrant(const FUnixPlatformMisc::FPGIRuntimeEntryPoints& InEntryPoints)
		: EntryPoints(InEntryPoints)
	{
		FUnixPlatformMisc::RegisterPGIRuntime(EntryPoints);
	}

	~FUnixPGIRuntimeRegistrant()
	{
		FUnixPlatformMisc::UnregisterPGIRuntime(EntryPoints);
	}

	FUnixPlatformMisc::FPGIRuntimeEntryPoints EntryPoints;
};

/**
 * Expanded exactly once per binary (PER_MODULE_BOILERPLATE, HAL/PerModuleInline.inl).
 * Defining __llvm_profile_runtime keeps the LLVM runtime from registering its own atexit() dump, so Core alone decides
 * when and where each binary's profile is written.
 * Take hidden runtime symbol addresses in this binary's static initializer. An inline function could resolve to another
 * binary's copy of the function and its runtime.
 */
#if !defined(UE_PGI_PER_BINARY_BOILERPLATE)
#define UE_PGI_PER_BINARY_BOILERPLATE \
	extern "C" { int __llvm_profile_runtime = 0; } \
	static FUnixPGIRuntimeRegistrant GUnixPGIRuntimeRegistrant(FUnixPlatformMisc::FPGIRuntimeEntryPoints{ &__llvm_profile_reset_counters, &__llvm_profile_write_file, &__llvm_profile_set_filename });
#endif

#endif // ENABLE_PGO_PROFILE
