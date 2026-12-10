// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubtitlesAndClosedCaptionsModule.h"

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include "SubtitlesMetaSoundInterface.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"

DEFINE_LOG_CATEGORY(LogSubtitlesAndClosedCaptions);

void FSubtitlesAndClosedCaptionsModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(ISubtitlesAndClosedCaptionsModule::GetModularFeatureName(), this);

	// RegisterExternalInterfaces picks this up whichever of the two modules starts first.
	SubtitlesMetaSoundInterface::RegisterInterface();
}

void FSubtitlesAndClosedCaptionsModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(ISubtitlesAndClosedCaptionsModule::GetModularFeatureName(), this);
}

TSubclassOf<UAssetUserData> FSubtitlesAndClosedCaptionsModule::GetAssetUserDataClass() const
{
	return USubtitleReferenceAssetUserData::StaticClass();
}

IMPLEMENT_MODULE(FSubtitlesAndClosedCaptionsModule, SubtitlesAndClosedCaptions);
