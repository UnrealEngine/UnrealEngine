// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubSubjectSettings.h"

#include "Clients/LiveLinkHubProvider.h"
#include "LiveLinkHubClient.h"
#include "LiveLinkHubModule.h"
#include "LiveLinkHubSubjectSettingsUtils.h"
#include "Features/IModularFeatures.h"
#include "Misc/ConfigCacheIni.h"

void ULiveLinkHubSubjectSettings::Initialize(FLiveLinkSubjectKey InSubjectKey)
{
	if (Key != InSubjectKey)
	{
		ILiveLinkClient* LiveLinkClient = &IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);
		SubjectName = InSubjectKey.SubjectName.ToString();
		Key = InSubjectKey;

		OutboundName = SubjectName;

		Source = LiveLinkClient->GetSourceType(InSubjectKey.Source).ToString();
	}
}

void ULiveLinkHubSubjectSettings::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);

	if (PropertyAboutToChange && PropertyAboutToChange->GetFName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSubjectSettings, OutboundName))
	{
		PreviousOutboundName = *OutboundName;
	}
}

void ULiveLinkHubSubjectSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const bool bIsInLiveLinkHubApp = GConfig->GetBoolOrDefault(TEXT("LiveLink"), TEXT("bCreateLiveLinkHubInstance"), false, GEngineIni);

	if (!bIsInLiveLinkHubApp)
	{
		// We're not using most of these settings in editor, so there's no use in calling CacheSubjectSettings or modifying the OutboundName.
		return;
	}

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSubjectSettings, OutboundName))
	{
		if (PreviousOutboundName != *OutboundName)
		{
			if (FLiveLinkHubSubjectSettingsUtils::ValidateOutboundName(SubjectName, PreviousOutboundName, OutboundName))
			{
				FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
				if (TSharedPtr<FLiveLinkHubProvider> Provider = LiveLinkHubModule.GetLiveLinkProvider())
				{
					Provider->SendClearSubjectToConnections(PreviousOutboundName);
				}

				FLiveLinkHubSubjectSettingsUtils::NotifyRename(PreviousOutboundName, OutboundName, Key);
			}
			else
			{
				OutboundName = PreviousOutboundName.ToString();
			}
		}
	}
	else if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSubjectSettings, Translators)
		|| PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSubjectSettings, PreProcessors)
		|| PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSubjectSettings, Remapper))
	{
		FLiveLinkHubClient* LiveLinkClient = static_cast<FLiveLinkHubClient*>(&IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName));
		LiveLinkClient->CacheSubjectSettings(Key, this);
	}
	else if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSubjectSettings, TranslatorsProxy))
	{
		Translators.Reset(1);
		if (TranslatorsProxy)
		{
			Translators.Add(TranslatorsProxy);
		}

		ValidateProcessors();

		// Re-assign TranslatorsProxy in case the translator was denied in the validate function.
		if (Translators.Num())
		{
			TranslatorsProxy = Translators[0];
		}
		else
		{
			TranslatorsProxy = nullptr;
		}

		FLiveLinkHubClient* LiveLinkClient = static_cast<FLiveLinkHubClient*>(&IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName));
		LiveLinkClient->CacheSubjectSettings(Key, this);
	}
}
