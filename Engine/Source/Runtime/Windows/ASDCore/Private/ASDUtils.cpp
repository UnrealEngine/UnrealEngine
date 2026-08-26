// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDUtils.h"
#include "ASDCoreLog.h"

#include "Misc/App.h"
#include "HAL/FileManager.h"
#include "IO/IoHash.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace ASDCore
{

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

bool IsAllowedPSDBManifestUrl(const FString& ManifestUrl)
{
	// A build with no publish destination writes the key empty, so anything that is not an absolute
	// https URL means "this build has no published PSDBs" rather than something worth fetching.
	return ManifestUrl.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase);
}

FString GetConfiguredPSDBManifestUrl()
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


} // namespace ASDCore
