// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "CoreTypes.h"
#include "Misc/Build.h"
#include "Templates/FunctionFwd.h"

/**
 * Clang keeps PGO instrumentation counters and the profile runtime (libclang_rt.profile) per linked binary, so a target
 * whose modules span several binaries, such as a merged-modules build with one shared library per plugin root, holds one
 * independent profile runtime per binary. A call to __llvm_profile_write_file from the main executable only writes the
 * main executable's counters. Every binary registers the entry points of its own runtime through the platform's
 * UE_PGI_PER_BINARY_BOILERPLATE (see NintendoPlatformMisc.h, XboxCommonPlatformMisc.h), and WriteProfiles writes them all.
 * Unix keeps a registry of its own with start/stop collection semantics, see FUnixPlatformMisc::RegisterPGIRuntime.
 */
#define UE_PGO_PER_BINARY_PROFILES (ENABLE_PGO_PROFILE && PLATFORM_COMPILER_CLANG)

#if UE_PGO_PER_BINARY_PROFILES

extern "C"
{
	void __llvm_profile_reset_counters(void);
	int __llvm_profile_write_file(void);
	void __llvm_profile_set_filename(const char* FilenamePattern);
}

namespace UE::PGO
{
	/** Entry points of one binary's profile runtime. */
	struct FInstrumentedBinary
	{
		/** Module whose translation unit registered the binary, for logging only */
		const TCHAR* ModuleName = nullptr;
		void (*ResetCounters)(void) = nullptr;
		int (*WriteFile)(void) = nullptr;
		void (*SetFilename)(const char* FilenamePattern) = nullptr;
	};

	/** Keeps a binary registered for the lifetime of the registrant, one static instance per binary (see UE_PGI_PER_BINARY_BOILERPLATE). */
	class FInstrumentedBinaryRegistrant
	{
	public:
		CORE_API explicit FInstrumentedBinaryRegistrant(const FInstrumentedBinary& InBinary);
		CORE_API ~FInstrumentedBinaryRegistrant();

		FInstrumentedBinaryRegistrant(const FInstrumentedBinaryRegistrant&) = delete;
		FInstrumentedBinaryRegistrant& operator=(const FInstrumentedBinaryRegistrant&) = delete;

	private:
		FInstrumentedBinary Binary;
	};

	/**
	 * Writes the counters of every loaded instrumented binary, each to the file name MakeFilename returns for it, and
	 * resets the counters of each binary written so a later call does not count the same data twice.
	 * @return True when at least one binary is registered and every registered binary wrote its profile.
	 */
	CORE_API bool WriteProfiles(TFunctionRef<FString()> MakeFilename);
}

#endif // UE_PGO_PER_BINARY_PROFILES
