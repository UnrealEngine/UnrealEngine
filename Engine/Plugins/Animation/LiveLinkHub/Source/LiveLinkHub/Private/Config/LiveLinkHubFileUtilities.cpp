// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveLinkHubFileUtilities.h"

#include "Config/LiveLinkHubTemplateTokens.h"
#include "AutoReimport/AutoReimportManager.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "LiveLinkHub.h"
#include "LiveLinkHubLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Session/LiveLinkHubSessionData.h"
#include "Session/LiveLinkHubSessionManager.h"
#include "UObject/Package.h"

void UE::LiveLinkHub::FileUtilities::Private::SaveConfig(const ULiveLinkHubSessionData* InConfigData, const FString& InFilePath)
{
	if (ensure(!InFilePath.IsEmpty()))
	{
		FString JsonString;

		const TSharedPtr<FJsonObject> JsonObject = ToJson(InConfigData);
		const TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&JsonString, 0);
		FJsonSerializer::Serialize(JsonObject.ToSharedRef(), JsonWriter);

		const bool bSaved = FFileHelper::SaveStringToFile(JsonString, *InFilePath, FFileHelper::EEncodingOptions::ForceUTF8);

		// Record the config we just wrote with the auto reimport system so our own save isn't reported back to the
		// user as an external change to a source content file. This must happen after the write, because these calls
		// hash the file as it currently exists on disk, and it's that cached hash which discards the watcher event
		// that follows. Both calls are needed since the save is seen as an addition or a modification depending on
		// whether the file was already known to the cache.
		if (bSaved && GUnrealEd && GUnrealEd->AutoReimportManager)
		{
			FString NormalizedFilePath = FPaths::ConvertRelativePathToFull(InFilePath);
			FPaths::NormalizeFilename(NormalizedFilePath);

			GUnrealEd->AutoReimportManager->IgnoreNewFile(NormalizedFilePath);
			GUnrealEd->AutoReimportManager->IgnoreFileModification(NormalizedFilePath);
		}
	}
}

ULiveLinkHubSessionData* UE::LiveLinkHub::FileUtilities::Private::LoadConfig(const FString& InFilePath)
{
	if (IFileManager::Get().FileExists(*InFilePath))
	{
		FString JsonConfig;
		if (!FFileHelper::LoadFileToString(JsonConfig, *InFilePath))
		{
			return nullptr;
		}

		const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(JsonConfig);

		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		bool bDeserializeResult = FJsonSerializer::Deserialize(JsonReader, JsonObject);
		if (!bDeserializeResult || !JsonObject.IsValid())
		{
			// This may have failed because we're reading a file that was saved before encoding was saved explicitly in the file.
			// So revert to the old read path that uses an explicit FileReader. 
			if (TUniquePtr<FArchive> Ar = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*InFilePath)))
			{
				const TSharedRef<TJsonReader<>> FileReaderJsonReader = TJsonReaderFactory<>::Create(Ar.Get());
				bDeserializeResult = FJsonSerializer::Deserialize(FileReaderJsonReader, JsonObject) && JsonObject.IsValid();
			}
		}

		if (bDeserializeResult)
		{
			int32 Version = 0;
			if (JsonObject->TryGetNumberField(JsonVersionKey, Version) &&
				Version <= LiveLinkHubVersion)
			{
				return FromJson(JsonObject);
			}

			UE_LOGF(LogLiveLinkHub, Error, "Could not load config %ls because the version field %ls was missing or invalid.",
				*InFilePath, *JsonVersionKey);
		}
	}

	return nullptr;
}

TSharedPtr<FJsonObject> UE::LiveLinkHub::FileUtilities::Private::ToJson(const ULiveLinkHubSessionData* InConfigData)
{
	TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonValueNumber> NumberValue = MakeShared<FJsonValueNumber>(LiveLinkHubVersion);
	JsonObject->SetField(JsonVersionKey, NumberValue);
	
	FJsonObjectConverter::UStructToJsonObject(ULiveLinkHubSessionData::StaticClass(), InConfigData, JsonObject);
	
	return JsonObject;
}

ULiveLinkHubSessionData* UE::LiveLinkHub::FileUtilities::Private::FromJson(const TSharedPtr<FJsonObject>& InJsonObject)
{
	if (InJsonObject.IsValid())
	{
		ULiveLinkHubSessionData* OutConfigData = NewObject<ULiveLinkHubSessionData>(GetTransientPackage());
		const bool bResult =
			FJsonObjectConverter::JsonObjectToUStruct(InJsonObject.ToSharedRef(),
				ULiveLinkHubSessionData::StaticClass(), OutConfigData);

		if (!bResult)
		{
			UE_LOGF(LogLiveLinkHub, Error, "Could not convert from json to LiveLinkHubSessionData.")
		}

		return OutConfigData;
	}

	return nullptr;
}
