// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubSettings.h"

#include "Algo/Transform.h"
#include "Algo/Reverse.h"
#include "Config/LiveLinkHubTemplateTokens.h"
#include "Engine/Engine.h"
#include "NamingTokensEngineSubsystem.h"
#include "Session/LiveLinkHubSession.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LiveLinkHubSettings)

void ULiveLinkHubSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	UObject::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSettings, FilenameTemplate))
	{
		CalculateExampleOutput();
	}
}

ULiveLinkHubSettings::ULiveLinkHubSettings()
{
}

void ULiveLinkHubSettings::PostInitProperties()
{
	Super::PostInitProperties();
}

void ULiveLinkHubSettings::CalculateExampleOutput()
{
	if (const TObjectPtr<ULiveLinkHubNamingTokens> Tokens = GetNamingTokens())
	{
		FNamingTokenFilterArgs Filter;
		Filter.AdditionalNamespacesToInclude.Add(Tokens->GetNamespace());
		
		check(GEngine);
		const FNamingTokenResultData TemplateData = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>()->EvaluateTokenString(
			GetDefault<ULiveLinkHubSettings>()->FilenameTemplate, Filter);
		FilenameOutput = TemplateData.EvaluatedText.ToString();
	}
	else
	{
		FilenameOutput = GetDefault<ULiveLinkHubSettings>()->FilenameTemplate;
	}
}

TObjectPtr<ULiveLinkHubNamingTokens> ULiveLinkHubSettings::GetNamingTokens() const
{
	if (NamingTokens == nullptr)
	{
		NamingTokens = NewObject<ULiveLinkHubNamingTokens>(const_cast<ULiveLinkHubSettings*>(this),
			ULiveLinkHubNamingTokens::StaticClass());
		NamingTokens->CreateDefaultTokens();
	}

	return NamingTokens;
}

void ULiveLinkHubUserSettings::CacheRecentConfig(const FString& SavePath)
{
	LastConfigDirectory = FPaths::GetPath(SavePath);

	// Make sure this ends up at the "top" if we touch this file.
	RecentConfigs.Remove(SavePath);
	RecentConfigs.Add(SavePath);

	if (RecentConfigs.Num() >= MaxNumberOfRecentConfigs && MaxNumberOfRecentConfigs > 0)
	{
		RecentConfigs.RemoveAt(0, EAllowShrinking::No);
	}

	SaveConfig();
}

TArray<FLiveLinkHubSessionFile> ULiveLinkHubUserSettings::GetRecentConfigFiles()
{
	// Clear entries that no longer exist.
	const bool bRemovedElement = RecentConfigs.RemoveAll([](const FString& FilePath) { return !FPaths::FileExists(FilePath); }) > 0;
	if (bRemovedElement)
	{
		SaveConfig();
	}

	TArray<FLiveLinkHubSessionFile> Files;
	Algo::Transform(RecentConfigs, Files, UE_PROJECTION(FLiveLinkHubSessionFile));
	Algo::Reverse(Files);

	return Files;
}
