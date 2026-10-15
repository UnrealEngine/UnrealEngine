// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaSubsystem.h"

#include "HAL/PlatformProperties.h"
#include "IMediaModule.h"
#include "IMediaOptions.h"
#include "IMediaPlayerFactory.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MediaHelpers.h"
#include "MediaSource.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MediaSubsystem)


namespace UE::MediaAssets::Private
{
	static const IMediaModule* GetMediaModuleOrRaise()
	{
		const IMediaModule* MediaModule = FModuleManager::LoadModulePtr<IMediaModule>("Media");
		if (!MediaModule)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The Media module is not loaded."));
		}
		return MediaModule;
	}

	static FMediaPlayerProbeResult Probe(const IMediaModule& MediaModule, const FString& Url, const IMediaOptions* Options)
	{
		FMediaPlayerProbeResult Result;
		Result.Url = Url;
		Result.DesiredPlayerName = Options ? Options->GetDesiredPlayerName() : NAME_None;

		for (MediaUtils::FMediaPlayerFactoryPlayability& Ranked : MediaUtils::RankPlayerFactories(MediaModule, Url, Options, true))
		{
			FMediaPlayerPluginPlayability& Playability = Result.Plugins.Emplace_GetRef();
			Playability.PlayerName = Ranked.Factory->GetPlayerName();
			Playability.bSupportsRunningPlatform = Ranked.bSupportsRunningPlatform;
			Playability.ConfidenceScore = Ranked.ConfidenceScore;
			Playability.Warnings = MoveTemp(Ranked.Warnings);
			Playability.Errors = MoveTemp(Ranked.Errors);
		}

		// Same choice as an open: a requested player is used as is, otherwise the best candidate that can play the URL.
		if (!Result.DesiredPlayerName.IsNone())
		{
			if (MediaModule.GetPlayerFactory(Result.DesiredPlayerName))
			{
				Result.SelectedPlayerName = Result.DesiredPlayerName;
			}
		}
		else if (!Result.Plugins.IsEmpty() && Result.Plugins[0].ConfidenceScore > 0)
		{
			Result.SelectedPlayerName = Result.Plugins[0].PlayerName;
		}

		return Result;
	}
}


TArray<FMediaPlayerPluginInfo> UMediaSubsystem::ListPlayerPlugins() const
{
	using namespace UE::MediaAssets::Private;

	TArray<FMediaPlayerPluginInfo> Plugins;

	const IMediaModule* MediaModule = GetMediaModuleOrRaise();
	if (!MediaModule)
	{
		return Plugins;
	}

	const FString RunningPlatformName(FPlatformProperties::IniPlatformName());
	const UEnum* FeatureEnum = StaticEnum<EMediaFeature>();

	for (const IMediaPlayerFactory* Factory : MediaModule->GetPlayerFactories())
	{
		FMediaPlayerPluginInfo& Info = Plugins.Emplace_GetRef();
		Info.Name = Factory->GetPlayerName();
		Info.DisplayName = Factory->GetDisplayName();
		Info.Platforms = Factory->GetSupportedPlatforms();
		Info.bSupportsRunningPlatform = Factory->SupportsPlatform(RunningPlatformName);
		Info.FileExtensions = Factory->GetSupportedFileExtensions();
		Info.UriSchemes = Factory->GetSupportedUriSchemes();

		// The last entry is the generated _MAX.
		for (int32 FeatureIndex = 0; FeatureIndex < FeatureEnum->NumEnums() - 1; ++FeatureIndex)
		{
			const EMediaFeature Feature = static_cast<EMediaFeature>(FeatureEnum->GetValueByIndex(FeatureIndex));
			if (Factory->SupportsFeature(Feature))
			{
				Info.Features.Add(Feature);
			}
		}
	}

	return Plugins;
}


FMediaPlayerProbeResult UMediaSubsystem::ProbeUrl(const FString& Url) const
{
	using namespace UE::MediaAssets::Private;

	if (Url.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Url is empty."));
		return FMediaPlayerProbeResult();
	}

	const IMediaModule* MediaModule = GetMediaModuleOrRaise();
	if (!MediaModule)
	{
		return FMediaPlayerProbeResult();
	}

	return Probe(*MediaModule, Url, nullptr);
}


FMediaPlayerProbeResult UMediaSubsystem::ProbeSource(const UMediaSource* MediaSource) const
{
	using namespace UE::MediaAssets::Private;

	if (!MediaSource)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MediaSource is null."));
		return FMediaPlayerProbeResult();
	}

	// Opening a source that fails validation stops before any plugin is asked.
	if (!MediaSource->Validate())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Media source %s is not valid (URL '%s'): check that its file or URL exists and is set."),
			*MediaSource->GetPathName(), *MediaSource->GetUrl()));
		return FMediaPlayerProbeResult();
	}

	const IMediaModule* MediaModule = GetMediaModuleOrRaise();
	if (!MediaModule)
	{
		return FMediaPlayerProbeResult();
	}

	return Probe(*MediaModule, MediaSource->GetUrl(), MediaSource);
}
