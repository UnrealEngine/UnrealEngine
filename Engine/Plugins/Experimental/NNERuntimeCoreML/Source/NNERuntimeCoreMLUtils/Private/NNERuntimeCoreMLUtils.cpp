// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeCoreMLUtils.h"

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Math/Color.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NNERuntimeCoreMLUtilsLog.h"
#include "Serialization/Archive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/UnrealTemplate.h"

#if WITH_EDITOR
#include "MLModelParser.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <limits>
#endif // WITH_EDITOR

namespace UE::NNERuntimeCoreML
{

namespace Private
{

constexpr int32 FolderSerializationVersion = 1;

struct FSerializedFileEntry
{
	FString RelativePath;
	int64 FileSize;

	friend FArchive& operator<<(FArchive& Ar, FSerializedFileEntry& Entry)
	{
		Ar << Entry.RelativePath;
		Ar << Entry.FileSize;
		return Ar;
	}
};

struct FSerializedDirectoryHeader
{
	int32 Version = FolderSerializationVersion;
	TArray<FSerializedFileEntry> Files;

	friend FArchive& operator<<(FArchive& Ar, FSerializedDirectoryHeader& Header)
	{
		Ar << Header.Version;
		Ar << Header.Files;
		return Ar;
	}
};

struct FFileInfo
{
	FString FullPath;
	FSerializedFileEntry FileEntry;
};

static bool ExtractFiles(TConstArrayView64<uint8> Data, TMap<FString, TConstArrayView64<uint8>>& OutFiles, FString& OutError)
{
	SCOPED_NAMED_EVENT_TEXT("NNERuntimeCoreML::ExtractFiles", FColor::Magenta);

	FMemoryReaderView Reader(Data);
	FSerializedDirectoryHeader Header;
	Reader << Header;
	if (Reader.IsError())
	{
		OutError = TEXT("Reader encountered error");
		return false;
	}
	if (Header.Version != FolderSerializationVersion)
	{
		OutError = FString::Printf(TEXT("Unexpected version %i encountered"), Header.Version);
		return false;
	}

	int64 Offset = Reader.Tell();
	for (const FSerializedFileEntry& Entry : Header.Files)
	{
		if (Entry.FileSize < 0 || Entry.FileSize > Data.Num() - Offset)
		{
			OutError = FString::Printf(TEXT("Corrupted File Size. Read %lld at location %lld but data only has total size %lld."), Entry.FileSize, Offset, Data.Num());
			return false;
		}
		TConstArrayView64<uint8> Buffer(Data.GetData() + Offset, Entry.FileSize);
		OutFiles.Add(Entry.RelativePath, Buffer);
		Offset += Entry.FileSize;
	}
	if (Offset != Data.Num())
	{
		OutError = FString::Printf(TEXT("Trailing data left: read %lli, total %lli"), Offset, Data.Num());
		return false;
	}
	return true;
}

} // namespace Private

bool LoadDirectoryToArray(TArray64<uint8>& Result, const FString& Path)
{
	SCOPED_NAMED_EVENT_TEXT("NNERuntimeCoreML::LoadDirectoryToArray", FColor::Magenta);
	
	using namespace Private;

	TArray<FFileInfo> Files;
	int64 TotalContentSize = 0;

	FString DirectoryPath = Path;
	FPaths::NormalizeDirectoryName(DirectoryPath);
	if (!DirectoryPath.EndsWith(TEXT("/")))
	{
		DirectoryPath.Append(TEXT("/"));
	}

	const bool bSuccess = IFileManager::Get().IterateDirectoryStatRecursively(*DirectoryPath,
		[&DirectoryPath, &Files, &TotalContentSize](const TCHAR* FilenameOrDirectory, const FFileStatData& StatData)
		{
			if (!StatData.bIsDirectory)
			{
				if (StatData.FileSize < 0)
				{
					UE_LOGF(LogNNERuntimeCoreMLUtils, Warning, "File %ls has unknown size (FileSize is %lld)", FilenameOrDirectory, StatData.FileSize);
					return false;
				}

				FString RelativePath(FilenameOrDirectory);
				if (!FPaths::MakePathRelativeTo(RelativePath, *DirectoryPath))
				{
					UE_LOGF(LogNNERuntimeCoreMLUtils, Warning, "Failed to convert %ls to a relative path of %ls", FilenameOrDirectory, *DirectoryPath);
					return false;
				}

				TotalContentSize += StatData.FileSize;

				Files.Add(
				{
					.FullPath = FString(FilenameOrDirectory),
					.FileEntry = { .RelativePath = MoveTemp(RelativePath), .FileSize = StatData.FileSize }
				});
			}
			return true;
		});

	if (!bSuccess)
	{
		return false;
	}

	FSerializedDirectoryHeader Header;
	Header.Version = FolderSerializationVersion;
	Header.Files.Reserve(Files.Num());
	for (const FFileInfo& Info : Files)
	{
		Header.Files.Add(Info.FileEntry);
	}

	TArray<uint8> HeaderBuffer;
	FMemoryWriter HeaderWriter(HeaderBuffer, /*bIsPersistent*/true);
	HeaderWriter << Header;

	const int64 TotalSize = HeaderBuffer.Num() + TotalContentSize;
	Result.SetNumUninitialized(TotalSize);

	// Copy header directly
	FMemory::Memcpy(Result.GetData(), HeaderBuffer.GetData(), HeaderBuffer.Num());

	int64 WriteOffset = HeaderBuffer.Num();

	for (const FFileInfo& Info : Files)
	{
		TUniquePtr<IFileHandle> FileHandle(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Info.FullPath));
		if (!FileHandle || !FileHandle->Read(Result.GetData() + WriteOffset, Info.FileEntry.FileSize))
		{
			UE_LOGF(LogNNERuntimeCoreMLUtils, Warning, "Failed to read from %ls", *Info.FullPath);
			return false;
		}
		WriteOffset += Info.FileEntry.FileSize;
	}
 
	ensureMsgf(Result.Num() == TotalSize, TEXT("Serialization used different amount than estimated: %lld (estimated %lld)."), Result.Num(), TotalSize);
	
	return !HeaderWriter.IsError();
}

bool SaveArrayToDirectory(TConstArrayView64<uint8> Data, const FString& Path)
{
	SCOPED_NAMED_EVENT_TEXT("NNERuntimeCoreML::SaveArrayToDirectory", FColor::Magenta);

	using namespace Private;

	TMap<FString, TConstArrayView64<uint8>> Files;
	FString ErrorMessage;
	if (!ExtractFiles(Data, Files, ErrorMessage))
	{
		UE_LOGF(LogNNERuntimeCoreMLUtils, Warning, "Failed to extract files from data: %ls", *ErrorMessage);
		return false;
	}

	if (!IFileManager::Get().MakeDirectory(*Path, /*Tree=*/true))
	{
		UE_LOGF(LogNNERuntimeCoreMLUtils, Warning, "Failed to create directory %ls", *Path);
		return false;
	}
	for (const TPair<FString, TConstArrayView64<uint8>>& File : Files)
	{
		const FString AbsolutePath = FPaths::Combine(Path, File.Key);
		if (!FPaths::IsUnderDirectory(AbsolutePath, Path))
		{
			UE_LOGF(LogNNERuntimeCoreMLUtils, Warning, "Path traversal detected: %ls resolved outside base directory", *AbsolutePath);
			return false;
		}
		if (!FFileHelper::SaveArrayToFile(File.Value, *AbsolutePath))
		{
			UE_LOGF(LogNNERuntimeCoreMLUtils, Warning, "Save to file %ls failed", *AbsolutePath);
			return false;
		}
	}
	return true;
}

#if WITH_EDITOR

namespace Private
{
static FString FStringFromUTF8(const char* String)
{
	return FString(StringCast<TCHAR>((const UTF8CHAR*)String).Get());
}
} // namespace Private

bool LoadDescriptionFromMLModel(TConstArrayView64<uint8> Data, FModelDescription& OutDescription, FString& OutError)
{
	SCOPED_NAMED_EVENT_TEXT("NNERuntimeCoreML::LoadDescriptionFromMLModel", FColor::Magenta);

	using namespace Private;

	OutDescription = {};

	NNECoreMLModel Model = NNECoreMLModelParse(Data.GetData(), Data.Num());
	if (Model.Error)
	{
		OutError = FString::Printf(TEXT("MLModel parsing failed: %hs"), Model.Error);
		NNECoreMLModelRelease(&Model);
		return false;
	}

	OutDescription.DefaultFunctionName = FStringFromUTF8(Model.DefaultFunctionName);
	for (int32 FunctionIndex = 0; FunctionIndex < Model.FunctionCount; FunctionIndex++)
	{
		const NNECoreMLFunction& Function = Model.Functions[FunctionIndex];
		FFunctionDescription FunctionDescription{};
		FunctionDescription.Name = FStringFromUTF8(Function.Name);
		for (int32 InputIndex = 0; InputIndex < Function.InputCount; InputIndex++)
		{
			FunctionDescription.InputNames.Add(FStringFromUTF8(Function.InputNames[InputIndex]));
		}
		for (int32 OutputIndex = 0; OutputIndex < Function.OutputCount; OutputIndex++)
		{
			FunctionDescription.OutputNames.Add(FStringFromUTF8(Function.OutputNames[OutputIndex]));
		}
		OutDescription.Functions.Add(MoveTemp(FunctionDescription));
	}
	NNECoreMLModelRelease(&Model);
	return true;
}

bool LoadDescriptionFromMLPackage(TConstArrayView64<uint8> Data, FModelDescription& OutDescription, FString& OutError)
{
	SCOPED_NAMED_EVENT_TEXT("NNERuntimeCoreML::LoadDescriptionFromMLPackage", FColor::Magenta);

	TMap<FString, TConstArrayView64<uint8>> Files;
	FString ErrorMessage;
	if (!Private::ExtractFiles(Data, Files, ErrorMessage))
	{
		OutError = FString::Printf(TEXT("Failed to read data: %ls"), *ErrorMessage);
		return false;
	}
	TConstArrayView64<uint8>* ManifestData = Files.Find(TEXT("Manifest.json"));
	if (!ManifestData)
	{
		OutError = TEXT("MLPackage doesn't contain a Manifest.json");
		return false;
	}
	if (ManifestData->Num() > std::numeric_limits<int32>::max())
	{
		OutError = TEXT("Manifest.json is larger than 2GB");
		return false;
	}
	FString ManifestStr;
	FFileHelper::BufferToString(ManifestStr, ManifestData->GetData(), ManifestData->Num());
	TSharedRef<TJsonReader<FString::ElementType>> JsonReader = TJsonReaderFactory<>::CreateFromView(ManifestStr);
	TSharedPtr<FJsonObject> Manifest;
	if (!FJsonSerializer::Deserialize(JsonReader, Manifest) || !Manifest.IsValid())
	{
		OutError = TEXT("Failed to deserialize Manifest.json");
		return false;
	}
	FString RootIdentifier;
	if (!Manifest->TryGetStringField(TEXT("rootModelIdentifier"), RootIdentifier))
	{
		OutError = TEXT("Couldn't find 'rootModelIdentifier' field in Manifest.json");
		return false;
	}
	const TSharedPtr<FJsonObject>* ManifestItems = nullptr;
	if (!Manifest->TryGetObjectField(TEXT("itemInfoEntries"), ManifestItems) || !ManifestItems)
	{
		OutError = TEXT("Couldn't find 'itemInfoEntries' field in Manifest.json");
		return false;
	}
	const TSharedPtr<FJsonObject>* ManifestItem = nullptr;
	if (!(*ManifestItems)->TryGetObjectField(RootIdentifier, ManifestItem) || !ManifestItem)
	{
		OutError = FString::Printf(TEXT("Couldn't find '%ls' entry in Manifest.json"), *RootIdentifier);
		return false;
	}
	FString RelativeMLModelPath;
	if (!(*ManifestItem)->TryGetStringField(TEXT("path"), RelativeMLModelPath))
	{
		OutError = TEXT("Couldn't find 'path' field in root entry in Manifest.json");
		return false;
	}
	FString MLModelPath = FPaths::Combine(TEXT("Data"), RelativeMLModelPath);
	TConstArrayView64<uint8>* MLModelContents = Files.Find(MLModelPath);
	if (!MLModelContents)
	{
		OutError = FString::Printf(TEXT("MLPackage doesn't contain a file at %ls"), *MLModelPath);
		return false;
	}
	return LoadDescriptionFromMLModel(*MLModelContents, OutDescription, OutError);
}

#else // WITH_EDITOR
bool LoadDescriptionFromMLModel(TConstArrayView64<uint8> Data, FModelDescription& OutDescription, FString& OutError)
{
	OutError = TEXT("Only supported inside the editor");
	return false;
}

bool LoadDescriptionFromMLPackage(TConstArrayView64<uint8> Data, FModelDescription& OutDescription, FString& OutError)
{
	OutError = TEXT("Only supported inside the editor");
	return false;
}
#endif // WITH_EDITOR

} // namespace UE::NNERuntimeCoreML
