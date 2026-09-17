// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPluginResourceLoader.h"
#include "MetaHumanCoreTechLibGlobals.h"

#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/StructuredLog.h"


bool FMetaHumanPluginResourceLoader::Exists(const char* InPathUtf8) const
{
	const FString Path = StringCast<TCHAR>(InPathUtf8).Get();
	return IFileManager::Get().FileExists(*Path);
}

bool FMetaHumanPluginResourceLoader::ReadAllText(const char* InPathUtf8, char*& OutData, std::size_t& OutSize) const
{
	OutData = nullptr;
	OutSize = 0;
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FString(StringCast<TCHAR>(InPathUtf8))))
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
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *FString(StringCast<TCHAR>(InPathUtf8))))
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

	ResolvedPath = GetResolvedMetaHumanPluginContentPath(ResolvedPath);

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

FString FMetaHumanPluginResourceLoader::GetResolvedMetaHumanPluginContentPath(const FString& InPath) const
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

void FMetaHumanPluginResourceLoader::Free(const void* InPtr) const
{
	FMemory::Free(const_cast<void*>(InPtr));
}