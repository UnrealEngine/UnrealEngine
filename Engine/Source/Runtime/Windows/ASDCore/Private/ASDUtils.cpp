// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDUtils.h"
#include "ASDCoreLog.h"

#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoHash.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/Archive.h"
#include "Windows/WindowsHWrapper.h"

namespace ASDCore
{

static bool ReplaceFileAtomically(const FString& FilePath, TArrayView64<const uint8> Bytes)
{
	if (FilePath.IsEmpty())
	{
		UE_LOGF(LogASDCore, Error, "Cannot write an artifact to an empty path");
		return false;
	}

	const FString LogicalPath = FPaths::ConvertRelativePathToFull(FilePath);
	if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(LogicalPath), /*Tree=*/true))
	{
		UE_LOGF(LogASDCore, Error, "Failed to create artifact directory: %ls", *FilePath);
		return false;
	}
	// Resolve sandbox/platform write mapping once before using native replacement.
	FString TargetPath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*LogicalPath);
	FPaths::NormalizeFilename(TargetPath);
	FPaths::CollapseRelativeDirectories(TargetPath);
	TargetPath.ReplaceInline(TEXT("/"), TEXT("\\"));
	// Extended paths support long artifact names, including UNC destinations.
	if (!TargetPath.StartsWith(TEXT("\\\\?\\")))
	{
		TargetPath = TargetPath.StartsWith(TEXT("\\\\"))
			? TEXT("\\\\?\\UNC\\") + TargetPath.Mid(2)
			: TEXT("\\\\?\\") + TargetPath;
	}
	const FString TempPath = TargetPath + TEXT(".compress.tmp");

	// Native IO keeps the temp and destination in the same physical namespace.
	// CREATE_ALWAYS and MoveFileEx reject read-only files; never clear attributes.
	HANDLE Handle = ::CreateFileW(*TempPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Handle == INVALID_HANDLE_VALUE)
	{
		UE_LOGF(LogASDCore, Error, "Failed to open artifact temp file: %ls (error=%u)", *TempPath, uint32(::GetLastError()));
		return false;
	}
	ON_SCOPE_EXIT
	{
		if (Handle != INVALID_HANDLE_VALUE)
		{
			::CloseHandle(Handle);
		}
		::DeleteFileW(*TempPath);
	};

	int64 Offset = 0;
	while (Offset < Bytes.Num())
	{
		const DWORD ChunkSize = static_cast<DWORD>(FMath::Min<int64>(Bytes.Num() - Offset, 1024 * 1024));
		DWORD BytesWritten = 0;
		if (!::WriteFile(Handle, Bytes.GetData() + Offset, ChunkSize, &BytesWritten, nullptr) || BytesWritten == 0)
		{
			UE_LOGF(LogASDCore, Error, "Failed to write artifact temp file: %ls (error=%u)", *TempPath, uint32(::GetLastError()));
			return false;
		}
		Offset += BytesWritten;
	}
	// Detect delayed write errors before replacing the original artifact.
	if (!::FlushFileBuffers(Handle))
	{
		UE_LOGF(LogASDCore, Error, "Failed to flush artifact temp file: %ls (error=%u)", *TempPath, uint32(::GetLastError()));
		return false;
	}
	const bool bClosed = ::CloseHandle(Handle) != 0;
	Handle = INVALID_HANDLE_VALUE;
	if (!bClosed)
	{
		UE_LOGF(LogASDCore, Error, "Failed to close artifact temp file: %ls (error=%u)", *TempPath, uint32(::GetLastError()));
		return false;
	}

	// A sibling rename is same-volume. Never allow a copy fallback or delete the old
	// destination first. Namespace replacement is atomic, not a power-loss guarantee.
	//
	// Scanners and indexers open published artifacts behind our back, so a transient sharing
	// violation is expected rather than exceptional. Retry only those: any other error is a
	// real failure and must surface on the first attempt.
	constexpr int32 MaxReplaceAttempts = 5;
	constexpr float ReplaceRetryDelaySeconds = 0.2f;
	uint32 LastError = ERROR_SUCCESS;
	for (int32 Attempt = 0; Attempt < MaxReplaceAttempts; ++Attempt)
	{
		if (::MoveFileExW(*TempPath, *TargetPath, MOVEFILE_REPLACE_EXISTING))
		{
			return true;
		}
		LastError = uint32(::GetLastError());
		if (LastError != ERROR_SHARING_VIOLATION && LastError != ERROR_ACCESS_DENIED)
		{
			break;
		}
		if (Attempt + 1 < MaxReplaceAttempts)
		{
			FPlatformProcess::Sleep(ReplaceRetryDelaySeconds);
		}
	}
	UE_LOGF(LogASDCore, Error, "Failed to atomically replace artifact: %ls (error=%u)", *FilePath, LastError);
	return false;
}

bool WriteBufferToFileAtomically(TArrayView64<const uint8> Bytes, const FString& FilePath)
{
	return ReplaceFileAtomically(FilePath, Bytes);
}

bool HashFileContents(const FString& FilePath, FIoHash& OutHash, int64& OutSize)
{
	OutHash = FIoHash::Zero;
	OutSize = 0;

	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*FilePath));
	if (!Reader)
	{
		return false;
	}

	const int64 TotalSize = Reader->TotalSize();
	if (TotalSize < 0)
	{
		return false;
	}

	constexpr int64 HashChunkSize = 1024 * 1024;

	FIoHashBuilder Builder;
	TArray<uint8> Chunk;
	Chunk.SetNumUninitialized(static_cast<int32>(FMath::Min<int64>(HashChunkSize, FMath::Max<int64>(TotalSize, 1))));

	int64 Remaining = TotalSize;
	while (Remaining > 0)
	{
		const int64 ThisChunk = FMath::Min<int64>(Remaining, Chunk.Num());
		Reader->Serialize(Chunk.GetData(), ThisChunk);
		if (Reader->IsError())
		{
			return false;
		}

		Builder.Update(Chunk.GetData(), static_cast<uint64>(ThisChunk));
		Remaining -= ThisChunk;
	}

	if (!Reader->Close())
	{
		return false;
	}

	OutHash = Builder.Finalize();
	OutSize = TotalSize;
	return true;
}

FString GetDefaultEngineName()
{
	const FEngineVersion& V = FEngineVersion::Current();
	return FString::Printf(TEXT("%s%u.%u"), *FApp::GetEpicProductIdentifier(), V.GetMajor(), V.GetMinor());
}

uint64 GetDefaultAppVersion()
{
	return (1ULL << 48) | static_cast<uint64>(FEngineVersion::Current().GetChangelist());
}

uint64 GetDefaultEngineVersion()
{
	const FEngineVersion& V = FEngineVersion::Current();
	return (static_cast<uint64>(V.GetMajor()) << 48)
	     | (static_cast<uint64>(V.GetMinor()) << 32)
	     | (static_cast<uint64>(V.GetPatch()) << 16);
}

FString GetDefaultPSDBInstallSubdir()
{
	return TEXT(".egstore/ASD");
}

FString GetDefaultPSDBDirectory()
{
	const FString ProjectDir = FPaths::ProjectDir();
	if (ProjectDir.IsEmpty())
	{
		return FString();
	}

	// Install root is parent of ProjectDir; PSDBs live under install_root/.egstore/ASD.
	FString InstallRoot = ProjectDir / TEXT("..");
	FPaths::CollapseRelativeDirectories(InstallRoot);
	InstallRoot = FPaths::ConvertRelativePathToFull(InstallRoot);

	return InstallRoot / GetDefaultPSDBInstallSubdir();
}

FString SanitizeAdapterFamilyName(const FString& RawName)
{
	FString Safe = RawName;
	TCHAR FirstUnexpectedCharacter = 0;
	for (TCHAR& C : Safe)
	{
		const bool bIsExpectedSeparator = C == TEXT(':');
		const bool bIsUnsafe = C == TEXT('\"') || C == TEXT('<') || C == TEXT('>') ||
			C == TEXT('/') || C == TEXT('\\') || C == TEXT('|') || C == TEXT('?') ||
			C == TEXT('*') || bIsExpectedSeparator || C < 32;
		if (bIsUnsafe)
		{
			if (!bIsExpectedSeparator && FirstUnexpectedCharacter == 0)
			{
				FirstUnexpectedCharacter = C;
			}
			C = TEXT('_');
		}
	}

	if (FirstUnexpectedCharacter != 0)
	{
		UE_LOGF(LogASDCore, Warning,
			"SanitizeAdapterFamilyName: replaced unexpected filesystem-unsafe character "
			"U+%04X in adapter family name '%ls' with '_'.",
			(uint32)FirstUnexpectedCharacter, *RawName);
	}
	return Safe;
}

static bool IsAllowedPSDBManifestUrl(const FString& ManifestUrl)
{
	// A build with no publish destination writes the key empty, so anything that is not an absolute
	// https URL means "this build has no published PSDBs" rather than something worth fetching.
	if (ManifestUrl.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase))
	{
		return true;
	}

#if !UE_BUILD_SHIPPING
	// Plain-http loopback is permitted outside shipping so a locally hosted manifest directory
	// (python -m http.server over an ASD/PSDB output folder) can stand in for the published CDN.
	// This whole branch is compiled out of shipping, so no shipped client can be pointed at http
	// by a command line or a hand-edited ASD.ini.
	//
	// The literal address is required rather than "localhost": that name resolves through the hosts
	// file and may land on ::1, so it is not reliably the loopback interface this exception intends.
	const TCHAR* SchemePrefix = TEXT("http://");
	if (ManifestUrl.StartsWith(SchemePrefix, ESearchCase::IgnoreCase))
	{
		// Compare the parsed authority rather than a prefix. Everything before an '@' is userinfo,
		// so "http://127.0.0.1:80@example.com/" has host example.com and would pass a prefix test
		// while fetching from an arbitrary remote host over plain http.
		const int32 AuthorityStart = FCString::Strlen(SchemePrefix);
		int32 AuthorityEnd = ManifestUrl.Len();
		for (int32 Index = AuthorityStart; Index < ManifestUrl.Len(); ++Index)
		{
			const TCHAR Character = ManifestUrl[Index];
			if (Character == TEXT('/') || Character == TEXT('?') || Character == TEXT('#'))
			{
				AuthorityEnd = Index;
				break;
			}
		}

		const FString Authority = ManifestUrl.Mid(AuthorityStart, AuthorityEnd - AuthorityStart);
		if (Authority.Contains(TEXT("@")))
		{
			return false;
		}

		FString Host;
		FString Port;
		if (!Authority.Split(TEXT(":"), &Host, &Port))
		{
			Host = Authority;
		}

		// The port must be numeric, otherwise "127.0.0.1:80.example.com" would read as loopback.
		return Host.Equals(TEXT("127.0.0.1"), ESearchCase::IgnoreCase) && (Port.IsEmpty() || Port.IsNumeric());
	}
#endif

	return false;
}

static FString GetConfiguredPSDBManifestUrl()
{
	// Loaded as a single named file rather than a base-ini hierarchy: there is one value and no
	// platform layering to resolve.
	FConfigFile ASDConfig;
	if (!FConfigCacheIni::LoadLocalIniFile(ASDConfig, TEXT("ASD"), /*bIsBaseIniName*/ false))
	{
		return FString();
	}

	FString ManifestUrl;
	if (!ASDConfig.GetString(TEXT("ASD"), TEXT("PSDBManifestUrl"), ManifestUrl))
	{
		return FString();
	}

	ManifestUrl.TrimStartAndEndInline();
	if (!IsAllowedPSDBManifestUrl(ManifestUrl))
	{
		return FString();
	}

	return ManifestUrl;
}

FString ResolvePSDBManifestUrl()
{
#if !UE_BUILD_SHIPPING
	FString OverrideUrl;
	FParse::Value(FCommandLine::Get(), TEXT("ASDManifestUrl="), OverrideUrl);
	OverrideUrl.TrimStartAndEndInline();
	if (!OverrideUrl.IsEmpty())
	{
		if (IsAllowedPSDBManifestUrl(OverrideUrl))
		{
			UE_LOGF(LogASDCore, Verbose, "PSDB manifest URL resolved from command line: %ls", *OverrideUrl);
			return OverrideUrl;
		}

		UE_LOGF(LogASDCore, Warning, "Ignoring invalid explicit PSDB manifest URL: %ls", *OverrideUrl);
		return FString();
	}
#endif

	const FString ConfiguredUrl = GetConfiguredPSDBManifestUrl();
	if (!ConfiguredUrl.IsEmpty())
	{
		UE_LOGF(LogASDCore, Verbose, "PSDB manifest URL resolved from ASD.ini: %ls", *ConfiguredUrl);
	}
	else
	{
		UE_LOGF(LogASDCore, Verbose, "PSDB manifest URL is empty; no published PSDBs configured");
	}
	return ConfiguredUrl;
}

} // namespace ASDCore
