// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistry/ToolHashMapping.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryAnalytics.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_UNIX || PLATFORM_MAC
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogToolsetRegistryToolHashMapping, Log, All);

namespace UE::ToolsetRegistry
{
	static bool ReadMappingEntries(const FJsonObject& Root, const TCHAR* Section, const TCHAR* NameField, TSortedMap<FString, FString>& OutEntries)
	{
		const TSharedPtr<FJsonObject>* Entries = nullptr;
		if (!Root.HasField(Section))
		{
			return true;
		}
		if (!Root.TryGetObjectField(Section, Entries) || !Entries || !Entries->IsValid())
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Warning, "Malformed %ls mapping section. Expected a JSON object.", Section);
			return false;
		}
		for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Entry : (*Entries)->Values)
		{
			const TSharedPtr<FJsonObject>* EntryObject = nullptr;
			FString Name;
			if (!Entry.Value.IsValid() || !Entry.Value->TryGetObject(EntryObject) || !EntryObject || !EntryObject->IsValid() || !(*EntryObject)->HasTypedField<EJson::String>(NameField) || !(*EntryObject)->TryGetStringField(NameField, Name))
			{
				UE_LOGF(LogToolsetRegistryToolHashMapping, Warning, "Malformed %ls entry under key %ls.", Section, *Entry.Key);
				return false;
			}
			OutEntries.Add(FString(Entry.Key), MoveTemp(Name));
		}
		return true;
	}

	static void WriteMappingEntries(TJsonWriter<>& Writer, const TCHAR* Section, const TCHAR* NameField, const TSortedMap<FString, FString>& Entries)
	{
		Writer.WriteObjectStart(Section);
		for (const TPair<FString, FString>& Entry : Entries)
		{
			Writer.WriteObjectStart(Entry.Key);
			Writer.WriteValue(NameField, Entry.Value);
			Writer.WriteObjectEnd();
		}
		Writer.WriteObjectEnd();
	}

#if PLATFORM_WINDOWS
	static FString ToWindowsFilename(FString Path)
	{
		FPaths::NormalizeFilename(Path);
		const bool bHasDoubleLeadingSlash = Path.StartsWith(TEXT("//"));
		FPaths::RemoveDuplicateSlashes(Path);
		if (bHasDoubleLeadingSlash)
		{
			Path.InsertAt(0, TEXT('/'));
		}
		Path.ReplaceInline(TEXT("/"), TEXT("\\"), ESearchCase::CaseSensitive);
		if (Path.Len() < MAX_PATH || Path.StartsWith(TEXT("\\\\?\\")) || Path.StartsWith(TEXT("\\\\.\\")))
		{
			return Path;
		}
		if (Path.StartsWith(TEXT("\\\\")))
		{
			return TEXT("\\\\?\\UNC\\") + Path.RightChop(2);
		}
		return TEXT("\\\\?\\") + Path;
	}
#endif

	int32 FToolHashMapping::AddRegistry(const FToolsetRegistry& Registry)
	{
		int32 ToolCount = 0;
		Registry.ForEachToolset([this, &ToolCount](const FString& ToolsetName, const FToolset& Toolset)
		{
			ToolCount += AddToolset(ToolsetName, Toolset.GetJsonSchema().ListToolNames());
		});
		return ToolCount;
	}

	int32 FToolHashMapping::AddToolset(const FString& ToolsetName, TArray<FString> Names)
	{
		if (Names.IsEmpty())
		{
			return 0;
		}
		Toolsets.FindOrAdd(LexToString(Analytics::HashIdentifier(ToolsetName))) = ToolsetName;
		const FString Prefix = ToolsetName + TEXT(".");
		for (FString& ToolName : Names)
		{
			ToolName.RemoveFromStart(Prefix, ESearchCase::IgnoreCase);
			FString QualifiedName = FToolDescriptor::MakeQualifiedName(ToolsetName, ToolName);
			const FString Hash = LexToString(Analytics::HashIdentifier(QualifiedName));
			Tools.Add(Hash, MoveTemp(QualifiedName));
		}
		return Names.Num();
	}

	bool FToolHashMapping::MergeFromJson(const FString& Json)
	{
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
		{
			return false;
		}
		FToolHashMapping Parsed;
		if (!ReadMappingEntries(*Root, TEXT("tools"), TEXT("fullName"), Parsed.Tools) || !ReadMappingEntries(*Root, TEXT("toolsets"), TEXT("toolsetName"), Parsed.Toolsets))
		{
			return false;
		}
		Tools.Append(MoveTemp(Parsed.Tools));
		Toolsets.Append(MoveTemp(Parsed.Toolsets));
		return true;
	}

	bool FToolHashMapping::UpdateFile(const FString& OutputPath, const FToolsetRegistry& Registry)
	{
#if PLATFORM_WINDOWS || PLATFORM_UNIX || PLATFORM_MAC
		const FString Filename = FPaths::ConvertRelativePathToFull(OutputPath);
		IFileManager& Files = IFileManager::Get();
		const FString NativeFilename = Files.ConvertToAbsolutePathForExternalAppForWrite(*Filename);
#if PLATFORM_WINDOWS
		FSystemWideCriticalSection Lock(TEXT("ToolsetRegistryToolHashMapping"), FTimespan::FromSeconds(5));
		if (!Lock.IsValid())
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot acquire the mapping lock for %ls.", *Filename);
			return false;
		}
#else
		// Lock the parent directory because replacing the mapping changes its inode.
		const FString LockDirectory = FPaths::GetPath(NativeFilename);
		if (!IPlatformFile::GetPlatformPhysical().CreateDirectoryTree(*LockDirectory))
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot create mapping directory: %ls", *LockDirectory);
			return false;
		}
		const int DirectoryHandle = ::open(TCHAR_TO_UTF8(*LockDirectory), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (DirectoryHandle == -1)
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot open mapping directory %ls (errno %d).", *LockDirectory, errno);
			return false;
		}
		ON_SCOPE_EXIT { ::close(DirectoryHandle); };
		const double LockDeadline = FPlatformTime::Seconds() + 5.0;
		while (::flock(DirectoryHandle, LOCK_EX | LOCK_NB) != 0)
		{
			if ((errno != EWOULDBLOCK && errno != EINTR) || FPlatformTime::Seconds() >= LockDeadline)
			{
				UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot lock mapping directory %ls (errno %d).", *LockDirectory, errno);
				return false;
			}
			FPlatformProcess::Sleep(0.05f);
		}
#endif

		const bool bExistingMapping = Files.FileExists(*Filename);
#if PLATFORM_WINDOWS
		const bool bUnsafeDestination = IPlatformFile::GetPlatformPhysical().IsSymlink(*NativeFilename) == ESymlinkResult::Symlink;
#else
		// A fresh sandbox can read the source mapping before it has a writable copy.
		struct stat DestinationStatus;
		const bool bNativeExists = ::lstat(TCHAR_TO_UTF8(*NativeFilename), &DestinationStatus) == 0;
		const bool bUnsafeWrite = bNativeExists ? !bExistingMapping || !S_ISREG(DestinationStatus.st_mode) : errno != ENOENT;
		const FString NativeReadFilename = FPaths::ConvertRelativePathToFull(Files.ConvertToAbsolutePathForExternalAppForRead(*Filename));
		struct stat ReadStatus;
		const bool bUnsafeRead = bExistingMapping && (::stat(TCHAR_TO_UTF8(*NativeReadFilename), &ReadStatus) != 0 || !S_ISREG(ReadStatus.st_mode));
		const bool bUnsafeDestination = bUnsafeWrite || bUnsafeRead;
#endif
		if (bUnsafeDestination)
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot replace the mapping at the exact output path: %ls", *Filename);
			return false;
		}
		if (bExistingMapping)
		{
			if (Files.IsReadOnly(*Filename))
			{
				UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Mapping file is read-only: %ls. Open the file for edit before export.", *Filename);
				return false;
			}
			FString ExistingJson;
			if (!FFileHelper::LoadFileToString(ExistingJson, *Filename))
			{
				UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot read existing mapping: %ls", *Filename);
				return false;
			}
			if (!MergeFromJson(ExistingJson))
			{
				UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot parse existing mapping: %ls", *Filename);
				return false;
			}
		}
		if (AddRegistry(Registry) == 0)
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "The registry contains no tools.");
			return false;
		}

		const FString TemporaryPath = FPaths::GetPath(Filename) / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp"));
		ON_SCOPE_EXIT { Files.Delete(*TemporaryPath, false, false, true); };
		if (!FFileHelper::SaveStringToFile(ToJson(), *TemporaryPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot write temporary mapping: %ls", *TemporaryPath);
			return false;
		}

		// IFileManager::Move deletes the destination before moving the new file.
		const FString NativeTemporaryPath = Files.ConvertToAbsolutePathForExternalAppForWrite(*TemporaryPath);
#if PLATFORM_WINDOWS
		if (!::MoveFileExW(*ToWindowsFilename(NativeTemporaryPath), *ToWindowsFilename(NativeFilename), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot replace mapping %ls (Windows error %u).", *NativeFilename, static_cast<uint32>(::GetLastError()));
			return false;
		}
#else
		if (::rename(TCHAR_TO_UTF8(*NativeTemporaryPath), TCHAR_TO_UTF8(*NativeFilename)) != 0)
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Cannot replace mapping %ls (errno %d).", *NativeFilename, errno);
			return false;
		}
#endif
		return true;
#else
		UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Mapping export is unavailable on this platform: %ls", *OutputPath);
		return false;
#endif
	}

	FString FToolHashMapping::ToJson() const
	{
		FString Output;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Output);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("description"), TEXT("blake3(utf-8) hashes of tool and toolset identifiers. See UE::ToolsetRegistry::Analytics::HashIdentifier."));
		Writer->WriteValue(TEXT("toolCount"), Tools.Num());
		Writer->WriteValue(TEXT("toolsetCount"), Toolsets.Num());
		WriteMappingEntries(*Writer, TEXT("tools"), TEXT("fullName"), Tools);
		WriteMappingEntries(*Writer, TEXT("toolsets"), TEXT("toolsetName"), Toolsets);
		Writer->WriteObjectEnd();
		Writer->Close();
		return Output;
	}
}
