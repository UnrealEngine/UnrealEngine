// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Tasks/Task.h"
#include "Compression/CompressedBuffer.h"
#include "CoreTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainersFwd.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/ScopeLock.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>

class FZipArchiveWriter;
struct FShaderSymbolFile;

class FShaderSymbolExport
{
public:
	FShaderSymbolExport() = delete;
	RENDERCORE_API FShaderSymbolExport(FName InShaderFormat);
	RENDERCORE_API ~FShaderSymbolExport();

	/** Returns the FShaderSymbolExport for the given shader format, lazily creating on first access. */
	static RENDERCORE_API FShaderSymbolExport& GetOrCreate(FName ShaderFormat);

	/** True iff full symbol export is configured for the given format (via cvar or -ShaderSymbolsExport=
	 *  cmdline). Info-only mode is excluded. */
	static RENDERCORE_API bool IsSymbolExportConfigured(FName ShaderFormat);

	/** Drains the export's pending write tasks, finalizes artifacts, and destroys the instance.
	 *  Call once per format at cook shutdown, after all shader compilation callbacks have drained.
	 *  Safe to call on formats that were never created.
	 *  When MetadataDir is non-empty the info manifest is also mirrored into that cooked metadata tree.
	 */
	static RENDERCORE_API void Shutdown(FName ShaderFormat, const FString& MetadataDir = FString());

	/** Returns true if a symbol file with the given name has been exported. Safe to call before Shutdown. */
	RENDERCORE_API bool WasSymbolFileExported(const FString& SymbolFileName) const;

	/** Visits every (symbol file name, debug group) pair recorded by this export. Safe to call before Shutdown. */
	RENDERCORE_API void ForEachExportedSymbol(TFunctionRef<void(const FString& SymbolFileName, const FString& DebugInfo)> Visitor) const;

	/** Iterates the symbol files and writes each one's decompressed contents to the export. */
	RENDERCORE_API void ExportSymbols(TConstArrayView<FShaderSymbolFile> SymbolFiles, const FString& DebugInfo = FString());

	/** Called at the end of a cook to free resources and finalize artifacts created during the cook.
	 *  When MetadataDir is non-empty the info manifest is also mirrored into that cooked metadata tree. */
	RENDERCORE_API void Finalize(const FString& MetadataDir = FString());

	/**
	 * Returns true if deterministic symbol export is enabled (driven by the r.Shaders.DeterministicSymbolExport cvar).
	 * When enabled, distinct content variants get distinct filenames via a hash suffix appended on compile job completion;
	 * on shutdown the multiprocess owner coalesces hash-suffixed loose files to the lowest-hash variant per base name.
	 */
	static RENDERCORE_API bool IsDeterministic();

private:
	RENDERCORE_API void Initialize();
	RENDERCORE_API void WriteSymbolData(const FString& Filename, const FString& DebugInfo, const FCompressedBuffer* Contents);
	void WriteFile(const FString& Filename, const TConstArrayView<uint8>& Contents);
	void CoalesceDeterministicSymbols();

	const FName ShaderFormat;
	const FString ShaderFormatStr;

	TUniquePtr<FZipArchiveWriter> ZipWriter;
	TSet<FString> ExportedShaders;
	FString ExportPath;
	FString InfoFilePath;
	FString ExportFileName;
	uint64 TotalSymbolDataBytes{ 0 };
	uint64 TotalSymbolData{ 0 };
	uint64 LastReportBytes{ 0 };
	bool bCanExport{ false };

	TMap<FString, FString> ShaderInfos;

	std::atomic<uint32> DuplicateSymbols{ 0 };

	/**
	 * If true, the current process is the first process in a multiprocess group, or is not in a group,
	 * and should combine artifacts produced by the other processes. Will also be false if no combination
	 * is necessary for given settings.
	 */
	bool bMultiprocessOwner{ false };

	/* Cached value set on initialize indicating whether we should export symbols to disk */
	bool bSymbolExportEnabled{ false };

	/* Cached value set on initialize indicating whether symbols info should be generated */
	bool bSymbolsInfoEnabled{ false };

	std::atomic<bool> bInitialized{ false };
	FCriticalSection InitCs;

	/** Blocks until no write task is in flight. Safe to call from several threads at once. */
	void WaitForPendingTasks() const;

	// Write task synchronization: tasks run concurrently for decompress/deserialize;
	// Count tracks in-flight tasks; DoneEvent is reset when Count leaves zero and triggered
	// when it returns to zero, both under Lock, so Finalize can drain without holding
	// references to each task. Tasks share ownership because the export can be destroyed
	// as soon as a waiter observes a Count of zero.
	struct FPendingTasks
	{
		FCriticalSection Lock;
		int32 Count = 0;
		FEventRef DoneEvent{ EEventMode::ManualReset };
	};

	mutable FRWLock SymbolWriteLock;
	TSharedRef<FPendingTasks> PendingTasks = MakeShared<FPendingTasks>();
};

#endif // WITH_EDITOR
