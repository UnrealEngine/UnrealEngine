// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderSymbolExport.h"

#if WITH_EDITOR

#include "DerivedDataCacheInterface.h"
#include "FileUtilities/ZipArchiveReader.h"
#include "FileUtilities/ZipArchiveWriter.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "Misc/PathViews.h"
#include "ShaderCore.h"
#include "ShaderCompilerCore.h"
#include "ShaderSymbolsInfo.h"

DECLARE_LOG_CATEGORY_CLASS(LogShaderSymbolExport, Display, Display);

static TAutoConsoleVariable<bool> CVarShadersDeterministicSymbolExport(
	TEXT("r.Shaders.DeterministicSymbolExport"),
	false,
	TEXT("When enabled, FShaderCompilingManager::ProcessFinishedJob appends a content-hash suffix to\n")
	TEXT("each FShaderSymbolFile filename so that distinct content variants get distinct identities.\n")
	TEXT("On shutdown, loose files are coalesced to the lowest-hash variant per base name to ensure\n")
	TEXT("deterministic on-disk output. Note that this incurs additional I/O cost."),
	ECVF_ReadOnly);

static TAutoConsoleVariable<int32> CVarShaderSymbolsExportProgressIntervalMB(
	TEXT("r.Shaders.SymbolsExportProgressIntervalMB"),
	256,
	TEXT("Amount of exported shader symbol payload data, in megabytes, between progress log messages.\n")
	TEXT("Only applies while writing symbol payloads; info-only export does not log progress."),
	ECVF_Default);

static const TCHAR* ZipFileExtension = TEXT(".zip");
static const TCHAR* InfoFileExtension = TEXT(".info");

FShaderSymbolExport::FShaderSymbolExport(FName InShaderFormat)
	: ShaderFormat(InShaderFormat)
	, ShaderFormatStr(InShaderFormat.ToString())
{
}

FShaderSymbolExport::~FShaderSymbolExport() = default;

namespace UE::Shaders::Private
{
	static FRWLock GSymbolExportLock;
	static TMap<FName, TUniquePtr<FShaderSymbolExport>> GSymbolExports;
}

FShaderSymbolExport& FShaderSymbolExport::GetOrCreate(FName ShaderFormat)
{
	using namespace UE::Shaders::Private;

	// Fast path: read-lock lookup for the common case where the export already exists.
	{
		FRWScopeLock ReadLock(GSymbolExportLock, SLT_ReadOnly);
		if (TUniquePtr<FShaderSymbolExport>* Entry = GSymbolExports.Find(ShaderFormat))
		{
			return **Entry;
		}
	}

	// Slow path: promote to write-lock and re-check before creating.
	FRWScopeLock WriteLock(GSymbolExportLock, SLT_Write);
	TUniquePtr<FShaderSymbolExport>& Entry = GSymbolExports.FindOrAdd(ShaderFormat);
	if (!Entry)
	{
		Entry = MakeUnique<FShaderSymbolExport>(ShaderFormat);
	}
	return *Entry;
}

bool FShaderSymbolExport::IsDeterministic()
{
	return CVarShadersDeterministicSymbolExport.GetValueOnAnyThread();
}

// Validate at engine init that deterministic export is only enabled when running with a sandboxed
// DDC. Hash-suffixed names baked into per-shader and shadermap DDC records would otherwise
// contaminate any shared cache and be visible to other users.
FDelayedAutoRegisterHelper GValidateDeterministicSymbolExport(
	EDelayedRegisterRunPhase::ShaderTypesReady,
	[]
	{
		if (!FShaderSymbolExport::IsDeterministic())
		{
			return;
		}
		const FStringView GraphName = GetDerivedDataCacheRef().GetGraphName();
		if (!GraphName.Equals(TEXTVIEW("Cold"), ESearchCase::IgnoreCase) &&
			!GraphName.Equals(TEXTVIEW("Warm"), ESearchCase::IgnoreCase))
		{
			UE_LOGF(LogShaderSymbolExport, Fatal,
				"r.Shaders.DeterministicSymbolExport requires a sandboxed DDC. Re-run with -DDC=Cold or -DDC=Warm. Active graph: %.*ls",
				GraphName.Len(), GraphName.GetData());
		}
	});

void FShaderSymbolExport::Shutdown(FName ShaderFormat, const FString& MetadataDir)
{
	using namespace UE::Shaders::Private;

	TUniquePtr<FShaderSymbolExport> Export;
	{
		FRWScopeLock WriteLock(GSymbolExportLock, SLT_Write);
		GSymbolExports.RemoveAndCopyValue(ShaderFormat, Export);
	}
	if (Export)
	{
		Export->Finalize(MetadataDir);
	}
}

void FShaderSymbolExport::WaitForPendingTasks() const
{
	for (;;)
	{
		{
			FScopeLock Lock(&PendingTasks->Lock);
			if (PendingTasks->Count == 0)
			{
				return;
			}
		}
		PendingTasks->DoneEvent->Wait();
	}
}

bool FShaderSymbolExport::WasSymbolFileExported(const FString& SymbolFileName) const
{
	// Drain in-flight write tasks so ExportedShaders reflects all requested exports.
	WaitForPendingTasks();

	FRWScopeLock ReadLock(SymbolWriteLock, SLT_ReadOnly);
	return ExportedShaders.Contains(SymbolFileName);
}

void FShaderSymbolExport::ForEachExportedSymbol(TFunctionRef<void(const FString& SymbolFileName, const FString& DebugInfo)> Visitor) const
{
	WaitForPendingTasks();

	FRWScopeLock ReadLock(SymbolWriteLock, SLT_ReadOnly);
	for (const TPair<FString, FString>& Info : ShaderInfos)
	{
		Visitor(Info.Key, Info.Value);
	}
}

bool FShaderSymbolExport::IsSymbolExportConfigured(FName ShaderFormat)
{
	// Info-only mode is intentionally excluded: it only needs filenames, which already round-trip
	// via the cache record's metadata; the symbol payload bucket is not consulted.
	if (ShouldWriteShaderSymbols(ShaderFormat))
	{
		return true;
	}
	FString IgnoredPath;
	return FParse::Value(FCommandLine::Get(), TEXT("-ShaderSymbolsExport="), IgnoredPath);
}

static void DeleteExisting(IPlatformFile& PlatformFile, const FString& Directory, const FString& BaseLeafName, const TCHAR* Extension)
{
	TArray<FString> ExistingZips;
	PlatformFile.FindFiles(ExistingZips, *Directory, Extension);

	// To minimize over-deleting match the full name [BaseLeafName.]ext or the workers [BaseLeafName_]N.ext
	FString BaseLeafRoot = BaseLeafName + TEXT(".");
	FString BaseLeafWorker = BaseLeafName + TEXT("_");

	for (const FString& ZipFile : ExistingZips)
	{
		const FStringView Leaf = FPathViews::GetPathLeaf(ZipFile);
		if (Leaf.StartsWith(BaseLeafRoot) || Leaf.StartsWith(BaseLeafWorker))
		{
			PlatformFile.DeleteFile(*ZipFile);
		}
	}
}

static FString CreateNameAndDeleteOld(uint32 MultiprocessId, IPlatformFile& PlatformFile, const FString& ExportPath, const FString& BaseLeafName, const TCHAR* Extension)
{
	FString Name;
	if (MultiprocessId == 0)
	{
		DeleteExisting(PlatformFile, ExportPath, BaseLeafName, Extension);
		Name = FString::Printf(TEXT("%s%s"), *BaseLeafName, Extension);
	}
	else
	{
		Name = FString::Printf(TEXT("%s_%d%s"), *BaseLeafName, MultiprocessId, Extension);
	}
	return Name;
}

void FShaderSymbolExport::Initialize()
{
	// Passing -ShaderSymbolsExport= on the command line enables symbol export to that path.
	const bool bForceSymbols = FParse::Value(FCommandLine::Get(), TEXT("-ShaderSymbolsExport="), ExportPath);
	
	bSymbolsInfoEnabled = ShouldGenerateShaderSymbolsInfo(ShaderFormat);
	bSymbolExportEnabled = ShouldWriteShaderSymbols(ShaderFormat) || bForceSymbols;

	const bool bSymbolGenerationEnabled = ShouldGenerateShaderSymbols(ShaderFormat);

	if (bSymbolExportEnabled || bSymbolsInfoEnabled)
	{
		// if no command line path is provided, look to the cvar first
		if (ExportPath.IsEmpty())
		{
			if (GetShaderSymbolPathOverride(ExportPath, ShaderFormat))
			{
				ExportPath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*ExportPath);
			}
		}

		// if there was no path set via command line or the cvar, fall back to our default
		if (ExportPath.IsEmpty())
		{
			ExportPath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(
				*(FPaths::ProjectSavedDir() / TEXT("ShaderSymbols") / ShaderFormatStr));
		}

		// Setup ExportFileName to the default or the cvar override
		ExportFileName = TEXT("ShaderSymbols");
		GetShaderFileNameOverride(ExportFileName, TEXT("r.Shaders.SymbolFileNameOverride"), ShaderFormat, ShaderFormat);

		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		bCanExport = PlatformFile.CreateDirectoryTree(*ExportPath);

		if (!bCanExport)
		{
			UE_LOGF(LogShaderSymbolExport, Error, "Failed to create shader symbols output directory. Shader symbol export will be disabled.");
		}
		else
		{
			// setup multiproc data in case we need it
			uint32 MultiprocessId = UE::GetMultiprocessId();
			bMultiprocessOwner = MultiprocessId == 0;

			// Check if the export mode is to an uncompressed/compressed archive or loose files.
			const EWriteShaderSymbols WriteShaderSymbolsOptions = GetWriteShaderSymbolsOptions(ShaderFormat);
			const bool bExportAsZip = WriteShaderSymbolsOptions != EWriteShaderSymbols::Disable;

			if (bSymbolExportEnabled && (bExportAsZip || FParse::Param(FCommandLine::Get(), TEXT("ShaderSymbolsExportZip"))))
			{
				FString LeafName = CreateNameAndDeleteOld(MultiprocessId, PlatformFile, ExportPath, ExportFileName, ZipFileExtension);
				FString SingleFilePath = ExportPath / LeafName;

				IFileHandle* OutputZipFile = PlatformFile.OpenWrite(*SingleFilePath);
				if (!OutputZipFile)
				{
					UE_LOGF(LogShaderSymbolExport, Error, "Failed to create shader symbols output file \"%ls\". Shader symbol export will be disabled.", *SingleFilePath);
					bCanExport = false;
				}
				else
				{
					// only compress the first zip file. Other ones are going to be compress in the merging
					EZipArchiveOptions ZipOptions = (WriteShaderSymbolsOptions == EWriteShaderSymbols::Compress && bMultiprocessOwner) ? EZipArchiveOptions::Deflate : EZipArchiveOptions::None;
					ZipOptions |= EZipArchiveOptions::RemoveDuplicate;
					ZipWriter = MakeUnique<FZipArchiveWriter>(OutputZipFile, ZipOptions);
				}
			}
			
			if (bSymbolsInfoEnabled)
			{
				// if we are exporting collated shader pdb info into one file
				FString LeafName = CreateNameAndDeleteOld(MultiprocessId, PlatformFile, ExportPath, ExportFileName, InfoFileExtension);
				InfoFilePath = ExportPath / LeafName;
			}
		}
	}

	if (bSymbolGenerationEnabled || (bCanExport && (bSymbolExportEnabled || bSymbolsInfoEnabled)))
	{
		UE_LOGF(LogShaderSymbolExport, Display, "Shader symbol export settings for format %ls: symbols info %ls, symbol generation %ls, symbol export %ls%ls. Output directory: \"%ls\"",
			*ShaderFormatStr,
			bSymbolsInfoEnabled ? TEXT("ON") : TEXT("OFF"),
			bSymbolGenerationEnabled ? TEXT("ON") : TEXT("OFF"),
			bSymbolExportEnabled ? TEXT("ON") : TEXT("OFF"),
			IsDeterministic() ? TEXT(" (deterministic)") : TEXT(""), 
			*ExportPath);
			
		if (ZipWriter)
		{
			UE_LOGF(LogShaderSymbolExport, Display, "Shader symbol zip mode enabled. Shader symbols will be archived in a single (uncompressed) zip file.");
		}
	}
}

// The info manifest records the symbol file name as it is used to build the DDC cache key, so it keeps
// the real extension rather than stripping it. In deterministic export the name carries a trailing
// ".<16 hex>" content-hash suffix (added in FShaderCompilingManager::ProcessFinishedJob); drop only that
// suffix so the manifest matches the coalesced on-disk file name. Deterministic export is a debug-only mode.
// Returns Filename itself when it has no such suffix, so the common case copies nothing; otherwise the name is
// built in OutStorage.
static const FString& GetSymbolInfoName(const FString& Filename, FString& OutStorage)
{
	const FStringView Ext = FPathViews::GetExtension(Filename);
	if (Ext.Len() == 16)
	{
		bool bAllHex = true;
		for (TCHAR Ch : Ext)
		{
			if (!FChar::IsHexDigit(Ch))
			{
				bAllHex = false;
				break;
			}
		}
		if (bAllHex)
		{
			OutStorage = Filename.LeftChop(Ext.Len() + 1);
			return OutStorage;
		}
	}
	return Filename;
}

// The one order used to choose the recorded debug string, to order the groups and to order the files in a group.
// Debug strings that differ only in case are one group, since the manifest keys its groups without case.
static bool IsDebugInfoLess(const FString& A, const FString& B)
{
	return A.Compare(B, ESearchCase::CaseSensitive) < 0;
}

// A symbol file shared by several shaders is reported once per shader, in an order that varies between runs. The
// manifest keeps the smallest debug string reported, so its content does not depend on that order. An empty string
// is never recorded.
static bool ShouldReplaceDebugInfo(const FString* RecordedDebugData, const FString& DebugData)
{
	return !DebugData.IsEmpty() && (!RecordedDebugData || IsDebugInfoLess(DebugData, *RecordedDebugData));
}

// The caller holds SymbolWriteLock for writing, or is the only thread using ShaderInfos.
static void RecordSymbolInfo(TMap<FString, FString>& ShaderInfos, const FString& InfoName, const FString& DebugData)
{
	FString* RecordedDebugData = ShaderInfos.Find(InfoName);
	if (ShouldReplaceDebugInfo(RecordedDebugData, DebugData))
	{
		if (RecordedDebugData)
		{
			*RecordedDebugData = DebugData;
		}
		else
		{
			ShaderInfos.Add(InfoName, DebugData);
		}
	}
}

void FShaderSymbolExport::WriteSymbolData(const FString& Filename, const FString& DebugData, const FCompressedBuffer* Contents)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderSymbolExport::WriteSymbolData);

	if (Filename.IsEmpty())
	{
		return;
	}

	const uint64 RawSize = (Contents && !Contents->IsNull()) ? Contents->GetRawSize() : 0;
	const bool bShouldWriteSymbols = bSymbolExportEnabled && RawSize > 0;
	const bool bShouldWriteToZip = ZipWriter != nullptr;
	const bool bWriteLooseFile = bShouldWriteSymbols && !bShouldWriteToZip;
	const bool bHasSymbolInfo = bSymbolsInfoEnabled && !DebugData.IsEmpty();
	// Refers to Filename or to InfoNameStorage; empty when there is no symbol info to record.
	FString InfoNameStorage;
	const FString& InfoName = bHasSymbolInfo ? GetSymbolInfoName(Filename, InfoNameStorage) : InfoNameStorage;

	// Fast read-only check: is this shader already tracked?
	bool bAlreadySeen = false;
	bool bNeedsInfoUpdate = false;
	{
		FRWScopeLock ReadLock(SymbolWriteLock, SLT_ReadOnly);
		bAlreadySeen = ExportedShaders.Contains(Filename);
		if (bAlreadySeen && bHasSymbolInfo)
		{
			// The write lock is taken only when the recorded string would change.
			bNeedsInfoUpdate = ShouldReplaceDebugInfo(ShaderInfos.Find(InfoName), DebugData);
		}
	}

	if (bAlreadySeen)
	{
		DuplicateSymbols.fetch_add(1, std::memory_order_relaxed);
		if (bNeedsInfoUpdate)
		{
			FRWScopeLock WriteLock(SymbolWriteLock, SLT_Write);
			RecordSymbolInfo(ShaderInfos, InfoName, DebugData);
		}
	}
	else
	{
		// First encounter (tentative): acquire write lock and re-check for races.
		FRWScopeLock WriteLock(SymbolWriteLock, SLT_Write);

		bool bAlreadyInSet = false;
		ExportedShaders.Add(Filename, &bAlreadyInSet);

		if (bHasSymbolInfo)
		{
			RecordSymbolInfo(ShaderInfos, InfoName, DebugData);
		}

		if (bAlreadyInSet)
		{
			bAlreadySeen = true;
			DuplicateSymbols.fetch_add(1, std::memory_order_relaxed);
		}
		else
		{
			// Size accounting and progress logging only track exported payloads, not info-only entries.
			if (bShouldWriteSymbols)
			{
				TotalSymbolDataBytes += RawSize;
				TotalSymbolData++;

				const int32 ProgressIntervalMB = CVarShaderSymbolsExportProgressIntervalMB.GetValueOnAnyThread();
				const uint64 ProgressIntervalBytes = uint64(ProgressIntervalMB > 0 ? ProgressIntervalMB : 1) * 1024 * 1024;
				if ((TotalSymbolDataBytes - LastReportBytes) >= ProgressIntervalBytes)
				{
					UE_LOGF(LogShaderSymbolExport, Display, "%ls shader symbols export size: %.2f MB, count: %llu",
						*ShaderFormatStr,
						double(TotalSymbolDataBytes) / (1024.0 * 1024.0), TotalSymbolData);
					LastReportBytes = TotalSymbolDataBytes;
				}

				if (bShouldWriteToZip)
				{
					FSharedBuffer Decompressed = Contents->Decompress();
					ZipWriter->AddFile(Filename, MakeArrayView(reinterpret_cast<const uint8*>(Decompressed.GetData()), static_cast<int32>(Decompressed.GetSize())), FDateTime::Now());
				}
			}
		}
	}

	// Loose file write (outside lock scope). When deterministic export is on, the hash suffix
	// is already baked into Filename upstream by compile job processing, so distinct variants
	// produce distinct names and bAlreadySeen stays false for each — no extra branching needed.
	if (bWriteLooseFile && !bAlreadySeen)
	{
		FSharedBuffer Decompressed = Contents->Decompress();
		WriteFile(Filename, MakeArrayView(reinterpret_cast<const uint8*>(Decompressed.GetData()), static_cast<int32>(Decompressed.GetSize())));
	}
}

void FShaderSymbolExport::WriteFile(const FString& Filename, const TConstArrayView<uint8>& Contents)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderSymbolExport::WriteFile);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	const FString OutputPath = ExportPath / Filename;
	const FString Directory = FPaths::GetPath(OutputPath);

	// Filename could contain extra folders, so we need to make sure they exist first.
	if (!PlatformFile.CreateDirectoryTree(*Directory))
	{
		UE_LOGF(LogShaderSymbolExport, Error, "Failed to create shader symbol directory \"%ls\".", *Directory);
		return;
	}

	// Write to a unique temp file (pid_tid suffix), then rename to target.
	// Handles concurrent writes from multiple processes: if another process
	// already wrote the target, the rename fails and we clean up silently.
	const FString TempPath = FString::Printf(TEXT("%s.tmp_%u_%u"), *OutputPath,
		FPlatformProcess::GetCurrentProcessId(), FPlatformTLS::GetCurrentThreadId());

	{
		TUniquePtr<IFileHandle> File(PlatformFile.OpenWrite(*TempPath));
		if (!File)
		{
			UE_LOGF(LogShaderSymbolExport, Error, "Failed to create temp shader symbols file \"%ls\".", *TempPath);
			return;
		}
		if (!File->Write(Contents.GetData(), Contents.Num()))
		{
			UE_LOGF(LogShaderSymbolExport, Error, "Failed to write shader symbols \"%ls\".", *TempPath);
			File.Reset();
			PlatformFile.DeleteFile(*TempPath);
			return;
		}
	}

	if (!PlatformFile.MoveFile(*OutputPath, *TempPath))
	{
		// Another process already wrote this file; clean up our temp copy.
		PlatformFile.DeleteFile(*TempPath);
	}
}

void FShaderSymbolExport::CoalesceDeterministicSymbols()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderSymbolExport::CoalesceDeterministicSymbols);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// Single-pass scan: for each hash-suffixed file, keep only the lowest-hash variant per
	// base path. Higher-hash files and superseded files are deleted immediately during iteration.
	struct FBestFile
	{
		uint64 Hash;
		FString FullPath;
	};
	TMap<FString, FBestFile> BestPerBasePath;

	PlatformFile.IterateDirectoryRecursively(*ExportPath,
		[&BestPerBasePath, &PlatformFile](const TCHAR* FilenameOrDirectory, bool bIsDirectory) -> bool
		{
			if (bIsDirectory)
			{
				return true;
			}

			// Hash-suffixed files have the form: OriginalName.ext.XXXXXXXXXXXXXXXX
			// where the appended extension is exactly 16 hex characters.
			FStringView FullPath(FilenameOrDirectory);
			FStringView Ext = FPathViews::GetExtension(FullPath);
			if (Ext.Len() != 16)
			{
				return true;
			}

			for (TCHAR Ch : Ext)
			{
				if (!FChar::IsHexDigit(Ch))
				{
					return true;
				}
			}

			uint64 Hash = FParse::HexNumber64(Ext);
			FString BasePath(FullPath.Left(FullPath.Len() - 17)); // strip ".XXXXXXXXXXXXXXXX"

			FBestFile* Existing = BestPerBasePath.Find(BasePath);
			if (!Existing)
			{
				BestPerBasePath.Add(MoveTemp(BasePath), { Hash, FString(FullPath) });
			}
			else if (Hash < Existing->Hash)
			{
				// New file has lower hash; delete the previous best and replace it.
				PlatformFile.DeleteFile(*Existing->FullPath);
				Existing->Hash = Hash;
				Existing->FullPath = FString(FullPath);
			}
			else
			{
				// Higher or equal hash; delete this file.
				PlatformFile.DeleteFile(FilenameOrDirectory);
			}

			return true;
		});

	// Rename each surviving file to its base path (the final non-suffixed name).
	for (auto& Pair : BestPerBasePath)
	{
		const FString& BasePath = Pair.Key;
		const FString& BestFile = Pair.Value.FullPath;

		PlatformFile.DeleteFile(*BasePath);
		if (!PlatformFile.MoveFile(*BasePath, *BestFile))
		{
			UE_LOGF(LogShaderSymbolExport, Warning, "Failed to rename deterministic symbol file to \"%ls\".", *BasePath);
		}
	}

	if (BestPerBasePath.Num() > 0)
	{
		UE_LOGF(LogShaderSymbolExport, Display, "Coalesced %d deterministic %ls shader symbol files to lowest-hash variants.", BestPerBasePath.Num(), *ShaderFormatStr);
	}
}

void FShaderSymbolExport::ExportSymbols(TConstArrayView<FShaderSymbolFile> SymbolFiles, const FString& DebugInfo)
{
	// Double-checked locking: atomic acquire load on the fast path, InitCs taken only on first call
	if (!bInitialized.load(std::memory_order_acquire))
	{
		FScopeLock Lock(&InitCs);
		if (!bInitialized.load(std::memory_order_relaxed))
		{
			Initialize();
			bInitialized.store(true, std::memory_order_release);
		}
	}

	if (!bCanExport)
	{
		return;
	}

	// Launch one task per file. Sync/info-only files have an invalid ContentsReady, which
	// AddPrerequisites treats as no-op so the task runs immediately; async files run only after
	// the manager populates Contents.
	for (const FShaderSymbolFile& File : SymbolFiles)
	{
		{
			FScopeLock Lock(&PendingTasks->Lock);
			if (PendingTasks->Count++ == 0)
			{
				PendingTasks->DoneEvent->Reset();
			}
		}

		UE::Tasks::Launch(TEXT("ShaderSymbolExport::WriteSymbolData"),
			[this, Pending = PendingTasks, Name = File.Name, Contents = File.Contents, DebugInfo]()
			{
				WriteSymbolData(Name, DebugInfo, Contents.Get());

				// Nothing may touch this once the count is released.
				FScopeLock Lock(&Pending->Lock);
				if (--Pending->Count == 0)
				{
					Pending->DoneEvent->Trigger();
				}
			},
			File.ContentsReady,
			UE::Tasks::ETaskPriority::BackgroundLow);
	}
}

void FShaderSymbolExport::Finalize(const FString& MetadataDir)
{
	// Wait for all in-flight write tasks to complete before finalizing artifacts.
	WaitForPendingTasks();

	// In deterministic mode, coalesce all hash-suffixed loose files to the lowest-hash variant.
	// Only the multiprocess owner coalesces (in single-process mode, this is always true).
	if (IsDeterministic() && bMultiprocessOwner)
	{
		CoalesceDeterministicSymbols();
	}

	// Used to match worker files, for example (if not overridden): [ShaderSymbols_]N.ext
	const FString WorkerName = ExportFileName + TEXT("_");

	if (ShaderInfos.Num())
	{
		if (InfoFilePath.Len())
		{
			IFileManager& FileManager = IFileManager::Get();
			if (bMultiprocessOwner)
			{
				// If we are the multiprocess owner merge in any other files we find which have the same FileName, outside of multiproc numbering
				// We do not want to delete other unrelated files in the export path, potentially from other cook jobs
				// We will chunk up the worker files into {Hash, Data} pairs, dedupe them with ours, and sort them all
				IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
				TArray<FString> FilesToMergeIn;
				PlatformFile.FindFiles(FilesToMergeIn, *ExportPath, InfoFileExtension);
				FilesToMergeIn.RemoveAll([&WorkerName](const FString& FileName)
					{
						return !FPathViews::GetPathLeaf(FileName).StartsWith(WorkerName);
					});

				for (const FString& InfoFile : FilesToMergeIn)
				{
					TUniquePtr<FArchive> Reader = TUniquePtr<FArchive>(FileManager.CreateFileReader(*InfoFile));
					if (!Reader.IsValid())
					{
						continue;
					}
					int64 Size = Reader->TotalSize();
					TArray<uint8> RawData;
					// Warn on Size too big, silently ignore Size == 0
					if (Size > MAX_int32)
					{
						UE_LOGF(LogShaderSymbolExport, Warning,
							"CookWorker Shader file too large to merge: \"%ls\" has size %" INT64_FMT "MB.",
							*InfoFile, Size/1'000'000);
					}
					else if (Size > 0)
					{
						RawData.AddUninitialized(Size);
						Reader->Serialize(RawData.GetData(), Size);
					}
					Reader->Close();
					if (RawData.Num() > 0)
					{
						auto RawDataStrCast = StringCast<TCHAR>(
							reinterpret_cast<const ANSICHAR*>(RawData.GetData()), RawData.Num() / sizeof(ANSICHAR));
						FStringView WorkerContents(RawDataStrCast.Get(), RawDataStrCast.Length());
						TArray<UE::Shaders::Internal::FShaderSymbolInfoEntry> WorkerEntries;
						UE::Shaders::Internal::ParseShaderSymbolsInfo(WorkerContents, WorkerEntries);

						for (const UE::Shaders::Internal::FShaderSymbolInfoEntry& WorkerEntry : WorkerEntries)
						{
							bool bAlreadyInSet = false;
							ExportedShaders.Add(WorkerEntry.FileName, &bAlreadyInSet);
							if (bAlreadyInSet)
							{
								// The multiproc owner has already seen this hash
								DuplicateSymbols++;
							}
							RecordSymbolInfo(ShaderInfos, WorkerEntry.FileName, WorkerEntry.DebugInfo);
						}
					}
					PlatformFile.DeleteFile(*InfoFile);
				}
			}

			// Group the symbol files by their shared debug string so each string is written once.
			TMap<FString, TArray<FString>> FilesByDebugInfo;
			for (const TPair<FString, FString>& Info : ShaderInfos)
			{
				FilesByDebugInfo.FindOrAdd(Info.Value).Add(Info.Key);
			}

			// Sort for deterministic output: groups by debug string, files within each group.
			FilesByDebugInfo.KeySort(&IsDebugInfoLess);

			TArray<uint8> Output;

			auto AppendLine = [&Output](FStringView Line)
			{
				auto Ansi = StringCast<ANSICHAR>(Line.GetData(), Line.Len());
				Output.Append((const uint8*)Ansi.Get(), Ansi.Length());
				Output.Add('\n');
			};

			// Header line records the shader format so readers can infer it from the manifest alone.
			{
				const FString HeaderLine = UE::Shaders::Internal::MakeShaderSymbolsInfoHeader(ShaderFormatStr);
				auto HeaderAnsi = StringCast<ANSICHAR>(*HeaderLine);
				Output.Append((const uint8*)HeaderAnsi.Get(), HeaderAnsi.Length());
			}

			for (TPair<FString, TArray<FString>>& Group : FilesByDebugInfo)
			{
				Group.Value.Sort(&IsDebugInfoLess);
				AppendLine(Group.Key);
				for (const FString& SymbolFile : Group.Value)
				{
					AppendLine(FString(UE::Shaders::Internal::ShaderSymbolsInfoFileIndent) + SymbolFile);
				}
			}

			TUniquePtr<FArchive> Writer = TUniquePtr<FArchive>(FileManager.CreateFileWriter(*InfoFilePath));
			if (Writer.IsValid())
			{
				Writer->Serialize(Output.GetData(), Output.Num());
				Writer->Close();
				UE_LOGF(LogShaderSymbolExport, Display, "Wrote %d records into shader symbols info output file \"%ls\".", ShaderInfos.Num(), *InfoFilePath);
				const uint32 NumDuplicates = DuplicateSymbols.load(std::memory_order_relaxed);
				const uint32 TotalShaders = ShaderInfos.Num() + NumDuplicates;
				UE_LOGF(LogShaderSymbolExport, Display, "%ls %d total shaders, %d shaders after platform deduplication. %d duplicates (%4.1f%%).",
					*ShaderFormatStr,
					TotalShaders, TotalShaders - NumDuplicates, NumDuplicates, (float)NumDuplicates / TotalShaders * 100.0f);

				// Mirror the merged manifest into the cooked metadata tree
				// Only the multiprocess owner holds the fully merged manifest; worker partials are skipped
				if (bMultiprocessOwner && !MetadataDir.IsEmpty())
				{
					const FString MetadataInfoPath = MetadataDir / TEXT("ShaderSymbols") / ShaderFormatStr / FPaths::GetCleanFilename(InfoFilePath);
					if (FileManager.Copy(*MetadataInfoPath, *InfoFilePath) == COPY_OK)
					{
						UE_LOGF(LogShaderSymbolExport, Display, "Mirrored shader symbols info manifest into cooked metadata \"%ls\".", *MetadataInfoPath);
					}
					else
					{
						UE_LOGF(LogShaderSymbolExport, Error, "Failed to mirror shader symbols info manifest into cooked metadata \"%ls\".", *MetadataInfoPath);
					}
				}
			}
			else
			{
				UE_LOGF(LogShaderSymbolExport, Error, "Failed to create shader symbols output file \"%ls\".", *InfoFilePath);
			}
		}
	}

	if (ZipWriter && bMultiprocessOwner)
	{
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		TArray<FString> ZipsToMergeIn;
		PlatformFile.FindFiles(ZipsToMergeIn, *ExportPath, ZipFileExtension);
		ZipsToMergeIn.RemoveAll([&WorkerName](const FString& FileName)
			{
				return !FPathViews::GetPathLeaf(FileName).StartsWith(WorkerName);
			});

		for (const FString& ZipFile : ZipsToMergeIn)
		{
			{
				FZipArchiveReader Reader(PlatformFile.OpenRead(*ZipFile));
				bool bAllValid = false;
				if (Reader.IsValid())
				{
					bAllValid = true;
					for (const FString& EmbeddedFileName : Reader.GetFileNames())
					{
						TArray<uint8> Contents;
						if (!Reader.TryReadFile(EmbeddedFileName, Contents))
						{
							bAllValid = false;
							continue;
						}
						ZipWriter->AddFile(EmbeddedFileName, Contents, FDateTime::Now());
					}
				}
				if (!bAllValid)
				{
					UE_LOGF(LogShaderSymbolExport, Error,
						"Failed to read from CookWorker shader symbols output file \"%ls\". Some shader symbols will be missing.",
						*ZipFile);
				}
			}
			PlatformFile.DeleteFile(*ZipFile);
		}
	}
	ZipWriter.Reset();
}

#endif // WITH_EDITOR
