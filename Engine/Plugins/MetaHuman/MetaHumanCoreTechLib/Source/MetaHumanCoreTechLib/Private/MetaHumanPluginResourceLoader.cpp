// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaHumanPluginResourceLoader.h"
#include "MetaHumanCoreTechLibGlobals.h"
#include "MetaHumanResourceArchive.h"

#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeRWLock.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/StructuredLog.h"

namespace UE::MetaHuman::Private
{
	FString NormalizeMountPath(const FString& InPath)
	{
		FString Path = FPaths::ConvertRelativePathToFull(InPath);
		FPaths::NormalizeFilename(Path);
		FPaths::RemoveDuplicateSlashes(Path);

		while (Path.EndsWith(TEXT("/")))
		{
			Path.LeftChopInline(1);
		}

		return Path;
	}

	/** Resolves InPath inside its MetaHuman plugin's Content folder; empty if it is not in one or escapes it. */
	FString GetResolvedMetaHumanPluginContentPath(const FString& InPath)
	{
		const FString Anchor = TEXT("/Plugins/MetaHuman/");
		FString Path = InPath;
		FPaths::NormalizeFilename(Path);

		// Find the plugin first, so we can check that resolving ".." doesn't leave its Content folder.
		const int32 AnchorIdx = Path.Find(Anchor);
		if (AnchorIdx == INDEX_NONE)
		{
			return FString();
		}

		FString PluginName;
		FString AfterPlugin;
		const FString After = Path.Mid(AnchorIdx + Anchor.Len());
		const FString ContentPrefix = TEXT("Content/");

		if (!After.Split(TEXT("/"), &PluginName, &AfterPlugin) || !AfterPlugin.StartsWith(ContentPrefix))
		{
			return FString();
		}

		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);

		if (!Plugin.IsValid())
		{
			return FString();
		}

		const FString Remainder = AfterPlugin.Mid(ContentPrefix.Len());

		if (!FPaths::IsRelative(Remainder))
		{
			return FString();
		}

		// An absolute root lets valid leading ../../../ plugin paths resolve without
		// treating their unresolved parents as a normalization failure.
		FString ContentDir = FPaths::ConvertRelativePathToFull(Plugin->GetContentDir());
		FPaths::NormalizeFilename(ContentDir);

		if (!FPaths::CollapseRelativeDirectories(ContentDir))
		{
			return FString();
		}

		FString ResolvedPath = FPaths::Combine(ContentDir, Remainder);
		FPaths::NormalizeFilename(ResolvedPath);

		if (!FPaths::CollapseRelativeDirectories(ResolvedPath) || !FPaths::IsUnderDirectory(ResolvedPath, ContentDir))
		{
			return FString();
		}

		return ResolvedPath;
	}
}

bool FMetaHumanPluginResourceLoader::Exists(const char* InPathUtf8) const
{
	FString RelativePath;
	if (const TSharedPtr<IMetaHumanResourceArchive> Archive = FindArchiveForPath(InPathUtf8, RelativePath))
	{
		return Archive->GetFileSize(RelativePath) >= 0;
	}

	const FString Path = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(InPathUtf8)).Get();
	return IFileManager::Get().FileExists(*Path);
}

bool FMetaHumanPluginResourceLoader::ReadAllText(const char* InPathUtf8, char*& OutData, std::size_t& OutSize) const
{
	OutData = nullptr;
	OutSize = 0;
	FString Text;
	FString RelativePath;

	if (const TSharedPtr<IMetaHumanResourceArchive> Archive = FindArchiveForPath(InPathUtf8, RelativePath))
	{
		const int64 Size = Archive->GetFileSize(RelativePath);
		if (Size < 0 || Size > MAX_int32)
		{
			return false;
		}

		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(static_cast<int32>(Size));
		if (!Archive->ReadFile(RelativePath, TArrayView64<uint8>(Bytes.GetData(), Bytes.Num())))
		{
			return false;
		}

		// Same decoding as LoadFileToString below, so a file reads identically from an archive or loose.
		FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	}
	else if (!FFileHelper::LoadFileToString(Text, *FString(StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(InPathUtf8)))))
	{
		return false;
	}

	const auto Conv = StringCast<UTF8CHAR>(*Text);
	const int32 Num = Conv.Length();
	
	char* Buf = static_cast<char*>(FMemory::Malloc(static_cast<SIZE_T>(Num)));
	if (!Buf)
	{
		return false;
	}
	
	FMemory::Memcpy(Buf, Conv.Get(), Num);
	OutData = Buf;
	OutSize = static_cast<std::size_t>(Num);
	return true;
}

bool FMetaHumanPluginResourceLoader::ReadAllBytes(const char* InPathUtf8, void*& OutData, std::size_t& OutSize) const
{
	OutData = nullptr;
	OutSize = 0;

	FString RelativePath;
	if (const TSharedPtr<IMetaHumanResourceArchive> Archive = FindArchiveForPath(InPathUtf8, RelativePath))
	{
		const int64 Size = Archive->GetFileSize(RelativePath);
		if (Size < 0)
		{
			return false;
		}

		// Read straight into the buffer handed to the core tech, which releases it through Free().
		uint8* Buf = static_cast<uint8*>(FMemory::Malloc(static_cast<SIZE_T>(Size)));
		if (!Buf)
		{
			return false;
		}

		if (!Archive->ReadFile(RelativePath, TArrayView64<uint8>(Buf, Size)))
		{
			FMemory::Free(Buf);
			return false;
		}

		OutData = Buf;
		OutSize = static_cast<std::size_t>(Size);
		return true;
	}

	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *FString(StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(InPathUtf8)))))
	{
		return false;
	}

	void* Buf = FMemory::Malloc(Bytes.Num());
	if (!Buf)
	{
		return false;
	}

	FMemory::Memcpy(Buf, Bytes.GetData(), Bytes.Num());
	OutData = Buf;
	OutSize = static_cast<std::size_t>(Bytes.Num());
	return true;
}

bool FMetaHumanPluginResourceLoader::ResolveDataLoadingPath(const char* InBasePathUtf8, const std::size_t& InBaseSize, const char* InAppendPathUtf8,
	std::size_t& InAppendSize, char*& OutPathUtf8, std::size_t& OutSize) const
{
	OutPathUtf8 = nullptr;
	OutSize = 0;

	if ((!InBasePathUtf8 && InBaseSize != 0) || (!InAppendPathUtf8 && InAppendSize != 0)
		|| InBaseSize > MAX_int32 || InAppendSize > MAX_int32)
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Unable to resolve data loading path. Input data is invalid");
		return false;
	}

	if (InBaseSize == 0 && InAppendSize == 0)
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Unable to resolve data loading path as input data was empty");
		return false;
	}

	FString BasePath;

	if (InBaseSize != 0)
	{
		const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(InBasePathUtf8), static_cast<int32>(InBaseSize));
		BasePath = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}
	
	FString AppendPath;
	
	if (InAppendSize != 0)
	{
		const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(InAppendPathUtf8), static_cast<int32>(InAppendSize));
		AppendPath = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}

	FPaths::NormalizeFilename(BasePath);
	FPaths::NormalizeFilename(AppendPath);
	FString ResolvedPath;
	
	if (InAppendSize == 0)
	{
		ResolvedPath = BasePath;
	}
	else if (InBaseSize == 0 || !FPaths::IsRelative(AppendPath))
	{
		ResolvedPath = AppendPath;
	}
	else
	{
		ResolvedPath = FPaths::Combine(BasePath, AppendPath);
	}

	// Mounts are added by engine code, so a path under one is accepted wherever the archive asset lives. The path
	// is fully collapsed before the check, so ".." cannot step outside the mount directory.
	const FString NormalizedPath = UE::MetaHuman::Private::NormalizeMountPath(ResolvedPath);
	bool bIsUnderMount = false;
	{
		FReadScopeLock Lock(MountsLock);
		bIsUnderMount = FindMountForNormalizedPath(NormalizedPath) != nullptr;
	}

	ResolvedPath = bIsUnderMount
		? NormalizedPath
		: UE::MetaHuman::Private::GetResolvedMetaHumanPluginContentPath(ResolvedPath);

	if (ResolvedPath.IsEmpty())
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Unable to resolve a file path for {BasePath} and {AppendPath}", BasePath, AppendPath);
		return false;
	}
	
	const auto Utf8Str = StringCast<UTF8CHAR>(*ResolvedPath);
	const int32 Num = Utf8Str.Length();
	OutPathUtf8 = static_cast<char*>(FMemory::Malloc(static_cast<SIZE_T>(Num)));
	
	if (!OutPathUtf8)
	{
		return false;
	}

	FMemory::Memcpy(OutPathUtf8, Utf8Str.Get(), Num);
	OutSize = static_cast<std::size_t>(Num);
	
	return true;
}

void FMetaHumanPluginResourceLoader::Free(const void* InPtr) const
{
	FMemory::Free(const_cast<void*>(InPtr));
}

bool FMetaHumanPluginResourceLoader::MountArchive(const FString& InMountDir, TSharedRef<IMetaHumanResourceArchive> InArchive)
{
	const FString MountDir = UE::MetaHuman::Private::NormalizeMountPath(InMountDir);
	if (InMountDir.IsEmpty() || MountDir.IsEmpty())
	{
		UE_LOGFMT(LogMetaHumanCoreTechLib, Error, "Unable to mount a resource archive at an empty directory");
		return false;
	}

	FWriteScopeLock Lock(MountsLock);
	Mounts.Add({ MountDir, MoveTemp(InArchive) });
	return true;
}

bool FMetaHumanPluginResourceLoader::UnmountArchive(const FString& InMountDir, const TSharedRef<IMetaHumanResourceArchive>& InArchive)
{
	const FString MountDir = UE::MetaHuman::Private::NormalizeMountPath(InMountDir);

	// Removes only the newest match, so an archive mounted twice at one directory needs two unmounts.
	FWriteScopeLock Lock(MountsLock);
	const int32 MountIndex = Mounts.FindLastByPredicate([&MountDir, &InArchive](const FArchiveMount& Mount)
		{
			return Mount.Archive == InArchive && Mount.MountDir.Equals(MountDir, ESearchCase::IgnoreCase);
		});

	if (MountIndex == INDEX_NONE)
	{
		return false;
	}

	Mounts.RemoveAt(MountIndex);
	return true;
}

TSharedPtr<IMetaHumanResourceArchive> FMetaHumanPluginResourceLoader::FindArchiveForPath(const char* InPathUtf8, FString& OutRelativePath) const
{
	OutRelativePath.Reset();

	if (!InPathUtf8)
	{
		return nullptr;
	}

	FReadScopeLock Lock(MountsLock);

	if (Mounts.IsEmpty())
	{
		return nullptr;
	}

	const FString Path = UE::MetaHuman::Private::NormalizeMountPath(
		FString(StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(InPathUtf8)).Get()));

	// A mount owns its whole directory: a file missing from the archive is reported missing rather than
	// read from loose files, so a local run cannot hide entries the shipped archive lacks.
	const FArchiveMount* Mount = FindMountForNormalizedPath(Path);
	if (!Mount)
	{
		return nullptr;
	}

	OutRelativePath = Path.RightChop(Mount->MountDir.Len() + 1);
	return Mount->Archive;
}

const FMetaHumanPluginResourceLoader::FArchiveMount* FMetaHumanPluginResourceLoader::FindMountForNormalizedPath(const FString& InNormalizedPath) const
{
	// Newest first, so a later mount overrides an earlier one on the same directory.
	for (int32 MountIndex = Mounts.Num() - 1; MountIndex >= 0; --MountIndex)
	{
		const FArchiveMount& Mount = Mounts[MountIndex];
		const int32 MountDirLen = Mount.MountDir.Len();

		// The mount directory itself counts as mounted (it holds no file, so reads of it report missing).
		if (InNormalizedPath.StartsWith(Mount.MountDir, ESearchCase::IgnoreCase)
			&& (InNormalizedPath.Len() == MountDirLen || InNormalizedPath[MountDirLen] == TEXT('/')))
		{
			return &Mount;
		}
	}

	return nullptr;
}