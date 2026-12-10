// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// ShaderSymbolTool retrieves shader symbol blobs from the DDC ShaderSymbols bucket using the given project's 
// DDC configuration.
//
// Given a ShaderSymbols.info manifest and a set of symbol hashes, it resolves each hash to its symbol
// file(s) in the manifest, derives the DDC key per file (the shader format comes from the manifest header),
// fetches the payloads, and writes them to the output directory. Hashes that miss in DDC are reported,
// either to a manifest file or the console, and produce a non-zero exit code.

#include "CoreMinimal.h"

#include "Compression/CompressedBuffer.h"
#include "Containers/Set.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IO/IoHash.h"
#include "Memory/SharedBuffer.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "ProjectUtilities.h"
#include "ShaderSymbolsCache.h"
#include "ShaderSymbolsInfo.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

// Not defined by UBT for an engine-module program (bTreatAsEngineModule=true).
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_PROGRAM_MODULE(ShaderSymbolTool, "ShaderSymbolTool");

DEFINE_LOG_CATEGORY_STATIC(LogShaderSymbolTool, Log, All);

namespace
{
	/** A symbol file to fetch, and the requested hash (extensionless base name) it resolved from. */
	struct FSymbolTarget
	{
		FString FileName;
		FString Hash;
	};

	/** Writes a buffer to Path, creating parent directories as needed. */
	bool WriteBufferToFile(const FSharedBuffer& Buffer, const FString& Path)
	{
		IFileManager& FileManager = IFileManager::Get();
		FileManager.MakeDirectory(*FPaths::GetPath(Path), /*Tree*/ true);

		TUniquePtr<FArchive> Writer(FileManager.CreateFileWriter(*Path));
		if (!Writer)
		{
			UE_LOGF(LogShaderSymbolTool, Error, "Failed to open '%ls' for writing.", *Path);
			return false;
		}

		Writer->Serialize(const_cast<void*>(Buffer.GetData()), static_cast<int64>(Buffer.GetSize()));
		return Writer->Close();
	}
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	using namespace UE::DerivedData;
	using namespace UE::Shaders::Internal;

	const double StartTime = FPlatformTime::Seconds();

	// Accept a project argument so project-specific DDC config (the cache graph) is used.
	UE::ProjectUtilities::ParseProjectDirFromCommandline(ArgC, ArgV);

	using namespace UE::MainLoop;

	FContext Context(ArgC, ArgV);
	FLoop Loop(Context);
	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}

	ON_SCOPE_EXIT
	{
		// Drain DDC async work before exiting
		UE::DerivedData::GetCache().SetShuttingDown();
		UE::DerivedData::GetCache().WaitForIdle();

		RequestEngineExit(TEXT("ShaderSymbolTool Exiting"));
	};

	const TCHAR* CmdLine = FCommandLine::Get();

	FString InfoFilePath;
	FString OutputDir;
	FString HashesArg;
	FString HashesFilePath;
	FString MissesFilePath;
	FParse::Value(CmdLine, TEXT("-infofile="), InfoFilePath);
	FParse::Value(CmdLine, TEXT("-outputdir="), OutputDir);
	FParse::Value(CmdLine, TEXT("-hashes="), HashesArg, /*bShouldStopOnSeparator*/ false);
	FParse::Value(CmdLine, TEXT("-hashesfile="), HashesFilePath);
	FParse::Value(CmdLine, TEXT("-missesfile="), MissesFilePath);
	const bool bDryRun = FParse::Param(CmdLine, TEXT("dryrun"));

	if (InfoFilePath.IsEmpty() || OutputDir.IsEmpty() || (HashesArg.IsEmpty() && HashesFilePath.IsEmpty()))
	{
		UE_LOGF(LogShaderSymbolTool, Error,
			"Usage: ShaderSymbolTool [project.uproject] -infofile=<path> -outputdir=<path> "
			"(-hashes=<h1,h2,...> | -hashesfile=<path>) [-missesfile=<path>] [-dryrun]");
		return 1;
	}

	// Gather the requested hashes from the inline list and/or a file, one per line.
	TArray<FString> RequestedHashes;
	if (!HashesArg.IsEmpty())
	{
		HashesArg.ParseIntoArray(RequestedHashes, TEXT(","));
	}
	if (!HashesFilePath.IsEmpty())
	{
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *HashesFilePath))
		{
			UE_LOGF(LogShaderSymbolTool, Error, "Failed to read hashes file '%ls'.", *HashesFilePath);
			return 1;
		}
		for (FString& Line : Lines)
		{
			Line.TrimStartAndEndInline();
			if (!Line.IsEmpty())
			{
				RequestedHashes.Add(Line);
			}
		}
	}
	const TSet<FString> RequestedSet(RequestedHashes);

	// Parse the manifest and resolve each requested hash to the symbol file(s) that share its base name.
	FString InfoContents;
	if (!FFileHelper::LoadFileToString(InfoContents, *InfoFilePath))
	{
		UE_LOGF(LogShaderSymbolTool, Error, "Failed to read info file '%ls'.", *InfoFilePath);
		return 1;
	}
	FString ShaderFormat;
	TArray<FShaderSymbolInfoEntry> Entries;
	ParseShaderSymbolsInfo(InfoContents, Entries, &ShaderFormat);
	if (ShaderFormat.IsEmpty())
	{
		UE_LOGF(LogShaderSymbolTool, Error, "Info file '%ls' has no shader format header.", *InfoFilePath);
		return 1;
	}

	TArray<FSymbolTarget> Targets;
	TSet<FString> MatchedHashes;
	for (const FShaderSymbolInfoEntry& Entry : Entries)
	{
		const FString BaseName = FPaths::GetBaseFilename(Entry.FileName);
		if (RequestedSet.Contains(BaseName))
		{
			Targets.Add({ Entry.FileName, BaseName });
			MatchedHashes.Add(BaseName);
		}
	}
	for (const FString& Hash : RequestedSet)
	{
		if (!MatchedHashes.Contains(Hash))
		{
			UE_LOGF(LogShaderSymbolTool, Warning, "No manifest entry found for hash '%ls'.", *Hash);
		}
	}
	if (Targets.IsEmpty())
	{
		UE_LOGF(LogShaderSymbolTool, Error, "No symbol files in the manifest matched the requested hashes.");
		return 1;
	}

	const FName ShaderFormatName(*ShaderFormat);

	// Build one DDC request per target.
	TArray<FCacheGetRequest> Requests;
	Requests.Reserve(Targets.Num());
	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		const FIoHash Key = BuildShaderSymbolCacheKey(ShaderFormatName, Targets[Index].FileName);
		if (bDryRun)
		{
			UE_LOGF(LogShaderSymbolTool, Display, "%ls -> ShaderSymbols/%ls", *Targets[Index].FileName, *LexToString(Key));
		}
		Requests.Add(FCacheGetRequest
		{
			{ Targets[Index].FileName },
			{ ShaderSymbolsBucket, Key },
			ECachePolicy::Default,
			static_cast<uint64>(Index)
		});
	}

	if (bDryRun)
	{
		return 0;
	}

	// Fetch from DDC, writing hits straight into the output directory.
	TArray<bool> Fetched;
	Fetched.Init(false, Targets.Num());
	{
		FRequestOwner Owner(EPriority::Blocking);
		GetCache().Get(Requests, Owner, [&Targets, &Fetched, &OutputDir](FCacheGetResponse&& Response)
		{
			if (Response.Status != EStatus::Ok)
			{
				return;
			}

			const int32 Index = static_cast<int32>(Response.UserData);
			const FCompressedBuffer& Data = Response.Record.GetValue(ShaderSymbolValueId).GetData();
			if (Data.IsNull())
			{
				return;
			}

			// A null or empty decompression yields an unusable symbol file, so treat it as a miss
			// rather than writing a zero-byte file and reporting success.
			const FSharedBuffer Decompressed = Data.Decompress();
			if (Decompressed.IsNull() || Decompressed.GetSize() == 0)
			{
				return;
			}

			if (WriteBufferToFile(Decompressed, OutputDir / Targets[Index].FileName))
			{
				Fetched[Index] = true;
			}
		});
		Owner.Wait();
	}

	// Collect the bare hashes that weren't fully retrieved, deduped and in first-seen order.
	TArray<FString> MissingHashes;
	TSet<FString> MissingSet;
	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		if (Fetched[Index])
		{
			UE_LOGF(LogShaderSymbolTool, Display, "Symbol file '%ls' found in DDC.", *Targets[Index].FileName);
		}
		else
		{
			UE_LOGF(LogShaderSymbolTool, Display, "Symbol file '%ls' missing from DDC.", *Targets[Index].FileName);
			if (!MissingSet.Contains(Targets[Index].Hash))
			{
				MissingSet.Add(Targets[Index].Hash);
				MissingHashes.Add(Targets[Index].Hash);
			}
		}
	}

	int32 SuccessCount = 0;
	for (const bool bDone : Fetched)
	{
		SuccessCount += bDone ? 1 : 0;
	}
	UE_LOGF(LogShaderSymbolTool, Display, "Retrieved %d of %d requested symbol file(s) into '%ls' in %.2fs.", SuccessCount, Targets.Num(), *OutputDir, FPlatformTime::Seconds() - StartTime);

	// Missing files were logged above; additionally write the hashes to the manifest file when requested.
	if (MissingHashes.Num() > 0 && !MissesFilePath.IsEmpty())
	{
		const FString Manifest = FString::Join(MissingHashes, TEXT("\n")) + TEXT("\n");
		if (!FFileHelper::SaveStringToFile(Manifest, *MissesFilePath))
		{
			UE_LOGF(LogShaderSymbolTool, Error, "Failed to write misses file '%ls'.", *MissesFilePath);
			return 1;
		}
		UE_LOGF(LogShaderSymbolTool, Display, "Wrote %d missing hash(es) to '%ls'.", MissingHashes.Num(), *MissesFilePath);
	}

	return MissingHashes.IsEmpty() ? 0 : 1;
}
