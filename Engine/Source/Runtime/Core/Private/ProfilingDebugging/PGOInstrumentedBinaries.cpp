// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProfilingDebugging/PGOInstrumentedBinaries.h"

#if UE_PGO_PER_BINARY_PROFILES

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeLock.h"
#include "Templates/Function.h"

// Platform PGO writers each define a static LogPGO; a second definition with another verbosity is fatal at startup.
DEFINE_LOG_CATEGORY_STATIC(LogPGOInstrumentedBinaries, Log, Log)

namespace UE::PGO::Private
{
	struct FRegistry
	{
		FCriticalSection Lock;
		TArray<FInstrumentedBinary> Binaries;
	};

	// Registrants run during the static initialization of every binary, before any namespace-scope global of this file
	// would be constructed, and a library unloaded at exit may unregister after Core's statics are destroyed.
	static FRegistry& GetRegistry()
	{
		static FRegistry* Registry = new FRegistry();
		return *Registry;
	}

	static int32 FindBinary(const TArray<FInstrumentedBinary>& Binaries, const FInstrumentedBinary& Binary)
	{
		// The write function is hidden in each binary, so its address identifies the binary.
		return Binaries.IndexOfByPredicate([&Binary](const FInstrumentedBinary& Registered)
		{
			return Registered.WriteFile == Binary.WriteFile;
		});
	}
}

namespace UE::PGO
{
	FInstrumentedBinaryRegistrant::FInstrumentedBinaryRegistrant(const FInstrumentedBinary& InBinary)
		: Binary(InBinary)
	{
		Private::FRegistry& Registry = Private::GetRegistry();
		FScopeLock Lock(&Registry.Lock);
		if (Private::FindBinary(Registry.Binaries, Binary) == INDEX_NONE)
		{
			Registry.Binaries.Add(Binary);
		}
	}

	FInstrumentedBinaryRegistrant::~FInstrumentedBinaryRegistrant()
	{
		Private::FRegistry& Registry = Private::GetRegistry();
		FScopeLock Lock(&Registry.Lock);
		const int32 Index = Private::FindBinary(Registry.Binaries, Binary);
		if (Index != INDEX_NONE)
		{
			Registry.Binaries.RemoveAtSwap(Index);
		}
	}

	bool WriteProfiles(TFunctionRef<FString()> MakeFilename)
	{
		Private::FRegistry& Registry = Private::GetRegistry();
		FScopeLock Lock(&Registry.Lock);
		if (Registry.Binaries.IsEmpty())
		{
			UE_LOGF(LogPGOInstrumentedBinaries, Error, "No instrumented binary is registered, no profiling data to save.");
			return false;
		}

		bool bAllWritten = true;
		for (const FInstrumentedBinary& Binary : Registry.Binaries)
		{
			const FString Filename = MakeFilename();
			UE_LOGF(LogPGOInstrumentedBinaries, Display, "Saving profiling data of the binary containing %ls to %ls.", Binary.ModuleName, *Filename);

			// The runtime keeps its own copy of the name.
			Binary.SetFilename(TCHAR_TO_UTF8(*Filename));
			if (Binary.WriteFile() == 0)
			{
				Binary.ResetCounters();
			}
			else
			{
				// Keep the counters so a later call can still save them.
				UE_LOGF(LogPGOInstrumentedBinaries, Error, "Failed to write profiling data to %ls.", *Filename);
				bAllWritten = false;
			}
		}

		return bAllWritten;
	}
}

#endif // UE_PGO_PER_BINARY_PROFILES
