// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantConfig.h"

#include "Containers/Set.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantLog.h"

namespace UE::AIAssistant
{
	const FString FConfig::DefaultFilename("AIAssistant.json");

	const FString FConfig::DefaultMainUrl(
		TEXT("https://dev.epicgames.com/community/assistant/embedded"));

	const float FConfig::DefaultLoadTimeoutInSeconds = 10.0f;

	TArray<FString> FConfig::GetDefaultSearchDirectories()
	{
		TArray<FString> BaseSearchPaths =
		{
			FPaths::EngineConfigDir(),
			FPaths::EngineUserDir(),
			FPaths::EngineVersionAgnosticUserDir(),
		};
		TArray<FString> AllPathsToSearch;
		TArray<TOptional<FPaths::EPathConversion>> PathConversions =
		{
			TOptional(FPaths::EPathConversion::Engine_NotForLicensees),
			TOptional(FPaths::EPathConversion::Engine_NoRedist),
			TOptional(FPaths::EPathConversion::Engine_LimitedAccess),
			TOptional<FPaths::EPathConversion>(),
		};
		for (const TOptional<FPaths::EPathConversion>& PathConversion : PathConversions)
		{
			for (const FString& BaseSearchPath : BaseSearchPaths)
			{
				AllPathsToSearch.Emplace(
					PathConversion.IsSet()
					? FPaths::ConvertPath(BaseSearchPath, PathConversion.GetValue())
					: BaseSearchPath);
			}

		}
		return AllPathsToSearch;
	}

	FString FConfig::FindConfigFile(const TArray<FString>& SearchDirectories)
	{
		for (auto SearchDirectory : SearchDirectories)
		{
			auto FullFilename = FPaths::Combine(SearchDirectory, DefaultFilename);
			UE_LOGF(
				LogAIAssistant, Verbose, "Searching for AI assistant config in %ls",
				*FullFilename);
			if (FPaths::FileExists(FullFilename))
			{
				return FullFilename;
			}
		}
		return FString();
	}

	FConfig FConfig::Load(const FString& Filename)
	{
		FString Json(TEXT("{}"));
		if (!Filename.IsEmpty() && !FFileHelper::LoadFileToString(Json, *Filename))
		{
			UE_LOGF(
				LogAIAssistant, Error, "Failed to load AI assistant config from \"%ls\".",
				*Filename);
		}
		FConfig Config;
		if (!Config.FromJson(Json))
		{
			UE_LOGF(
				LogAIAssistant, Error, "Failed to load AI assistant config \"%ls\" from \"%ls\".",
				*Json, *Filename);
			// Use the default config.
			(void)Config.FromJson(FString());
		}
		// TODO: Remove these temporary defaults when EDA conversations support model and subagent settings.
#if defined(UE_AIASSISTANT_DEFAULT_MODEL) || defined(UE_AIASSISTANT_DEFAULT_ENABLE_DYNAMIC_SUBAGENTS)
		TSharedPtr<FJsonObject> DevOptions;
		if (Config.DevOptionsRawJson.IsEmpty())
		{
			DevOptions = MakeShared<FJsonObject>();
		}
		else
		{
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Config.DevOptionsRawJson), DevOptions);
		}
		if (DevOptions.IsValid())
		{
			bool bAddedDefault = false;
#if defined(UE_AIASSISTANT_DEFAULT_MODEL)
			if (!DevOptions->HasField(TEXT("model_override")))
			{
				DevOptions->SetStringField(TEXT("model_override"), TEXT(UE_AIASSISTANT_DEFAULT_MODEL));
				bAddedDefault = true;
			}
#endif
#if defined(UE_AIASSISTANT_DEFAULT_ENABLE_DYNAMIC_SUBAGENTS)
			if (!DevOptions->HasField(TEXT("enable_dynamic_subagents")))
			{
				DevOptions->SetBoolField(TEXT("enable_dynamic_subagents"), UE_AIASSISTANT_DEFAULT_ENABLE_DYNAMIC_SUBAGENTS != 0);
				bAddedDefault = true;
			}
#endif
			if (bAddedDefault)
			{
				Config.DevOptionsRawJson.Reset();
				FJsonSerializer::Serialize(DevOptions.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Config.DevOptionsRawJson));
			}
		}
#endif
		return Config;
	}
}