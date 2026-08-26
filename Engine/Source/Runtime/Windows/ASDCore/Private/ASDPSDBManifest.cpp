// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDPSDBManifest.h"
#include "ASDJsonUtils.h"

#include "Serialization/JsonReader.h"
#include "Serialization/MemoryReader.h"

namespace ASDCore
{

bool IsSafePSDBManifestPath(const FString& Path)
{
	if (Path.IsEmpty() || Path.StartsWith(TEXT("/")) || Path.Contains(TEXT("\\")) || Path.Contains(TEXT("://")))
	{
		return false;
	}

	TArray<FString> Components;
	Path.ParseIntoArray(Components, TEXT("/"), false);
	for (const FString& Component : Components)
	{
		if (Component.IsEmpty() || Component == TEXT("..") || Component == TEXT("."))
		{
			return false;
		}
	}
	return !Components.IsEmpty();
}

bool WriteASDPSDBManifest(const FString& FilePath, const FASDPSDBManifest& Manifest, FString& OutError)
{
	FString Json;
	TSharedRef<FASDJsonWriter> Writer = FASDJsonWriterFactory::Create(&Json);

	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("schemaVersion"), ASDPSDBManifestVersion);
	Writer->WriteValue(TEXT("sourceBuild"), Manifest.SourceBuild);
	WriteHashField(Writer, TEXT("sodbId"), Manifest.SODBId);

	Writer->WriteObjectStart(TEXT("identity"));
	Writer->WriteValue(TEXT("appName"), Manifest.Identity.AppName);
	Writer->WriteValue(TEXT("exeFilename"), Manifest.Identity.ExeFilename);
	Writer->WriteValue(TEXT("engineName"), Manifest.Identity.EngineName);
	Writer->WriteValue(TEXT("appVersion"), LexToString(Manifest.Identity.AppVersion));
	Writer->WriteValue(TEXT("engineVersion"), LexToString(Manifest.Identity.EngineVersion));
	Writer->WriteObjectEnd();

	Writer->WriteArrayStart(TEXT("files"));
	for (const FASDPSDBManifestEntry& Entry : Manifest.Files)
	{
		if (!IsSafePSDBManifestPath(Entry.Path))
		{
			OutError = FString::Printf(TEXT("Manifest entry has an unsafe path: '%s'"), *Entry.Path);
			return false;
		}

		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("adapterFamily"), Entry.AdapterFamily);
		Writer->WriteValue(TEXT("abi"), LexToString(Entry.ABI));
		Writer->WriteValue(TEXT("path"), Entry.Path);
		Writer->WriteValue(TEXT("artifactSize"), Entry.ArtifactSize);
		WriteHashField(Writer, TEXT("artifactId"), Entry.ArtifactId);
		Writer->WriteValue(TEXT("psdbSize"), Entry.PSDBSize);
		WriteHashField(Writer, TEXT("psdbId"), Entry.PSDBId);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();

	Writer->WriteObjectEnd();
	Writer->Close();

	return SaveJsonToFile(FilePath, Json, OutError);
}

bool ParseASDPSDBManifest(TConstArrayView<uint8> Utf8Json, FASDPSDBManifest& OutManifest, FString& OutError)
{
	OutManifest = FASDPSDBManifest();

	FMemoryReaderView Reader(MakeMemoryView(Utf8Json));
	TSharedRef<TJsonReader<UTF8CHAR>> JsonReader = TJsonReaderFactory<UTF8CHAR>::Create(&Reader);

	TSharedPtr<FJsonObject> RootObject;
	if (!FJsonSerializer::Deserialize(JsonReader, RootObject) || !RootObject.IsValid())
	{
		OutError = TEXT("Could not parse manifest JSON");
		return false;
	}

	int32 SchemaVersion = 0;
	if (!RootObject->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion) || SchemaVersion != ASDPSDBManifestVersion)
	{
		OutError = FString::Printf(TEXT("Manifest schema version %d, expected %d"), SchemaVersion, ASDPSDBManifestVersion);
		return false;
	}

	if (!RootObject->TryGetStringField(TEXT("sourceBuild"), OutManifest.SourceBuild))
	{
		OutError = TEXT("Manifest is missing sourceBuild");
		return false;
	}

	OutManifest.SODBId = ReadHashField(RootObject, TEXT("sodbId"));
	if (OutManifest.SODBId.IsZero())
	{
		OutError = TEXT("Manifest is missing a valid sodbId");
		return false;
	}

	const TSharedPtr<FJsonObject>* IdentityObject = nullptr;
	if (RootObject->TryGetObjectField(TEXT("identity"), IdentityObject) && IdentityObject != nullptr && IdentityObject->IsValid())
	{
		(*IdentityObject)->TryGetStringField(TEXT("appName"), OutManifest.Identity.AppName);
		(*IdentityObject)->TryGetStringField(TEXT("exeFilename"), OutManifest.Identity.ExeFilename);
		(*IdentityObject)->TryGetStringField(TEXT("engineName"), OutManifest.Identity.EngineName);
		ReadDecimalStringField(*IdentityObject, TEXT("appVersion"), OutManifest.Identity.AppVersion);
		ReadDecimalStringField(*IdentityObject, TEXT("engineVersion"), OutManifest.Identity.EngineVersion);
	}

	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	if (!RootObject->TryGetArrayField(TEXT("files"), Files))
	{
		OutError = TEXT("Manifest has no files array");
		return false;
	}

	for (const TSharedPtr<FJsonValue>& FileValue : *Files)
	{
		const TSharedPtr<FJsonObject>* FileObject = nullptr;
		if (!FileValue.IsValid() || !FileValue->TryGetObject(FileObject) || FileObject == nullptr || !FileObject->IsValid())
		{
			OutError = TEXT("Manifest contains an invalid file entry");
			return false;
		}

		FASDPSDBManifestEntry& Entry = OutManifest.Files.AddDefaulted_GetRef();
		if (!(*FileObject)->TryGetStringField(TEXT("adapterFamily"), Entry.AdapterFamily) ||
			!(*FileObject)->TryGetStringField(TEXT("path"), Entry.Path) ||
			!IsSafePSDBManifestPath(Entry.Path))
		{
			OutError = TEXT("Manifest file entry is missing adapterFamily or path");
			return false;
		}

		if (!ReadDecimalStringField(*FileObject, TEXT("abi"), Entry.ABI))
		{
			OutError = FString::Printf(TEXT("Manifest entry '%s' has a missing or invalid abi"), *Entry.Path);
			return false;
		}

		if (!(*FileObject)->TryGetNumberField(TEXT("artifactSize"), Entry.ArtifactSize) ||
			!(*FileObject)->TryGetNumberField(TEXT("psdbSize"), Entry.PSDBSize))
		{
			OutError = FString::Printf(TEXT("Manifest entry '%s' is missing artifactSize or psdbSize"), *Entry.Path);
			return false;
		}

		Entry.ArtifactId = ReadHashField(*FileObject, TEXT("artifactId"));
		Entry.PSDBId     = ReadHashField(*FileObject, TEXT("psdbId"));
		if (Entry.ArtifactId.IsZero() || Entry.PSDBId.IsZero())
		{
			OutError = FString::Printf(TEXT("Manifest entry '%s' is missing a valid artifactId or psdbId"), *Entry.Path);
			return false;
		}
	}

	return true;
}

} // namespace ASDCore
