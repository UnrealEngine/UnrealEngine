// Copyright Epic Games, Inc. All Rights Reserved.

#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"

TDelegate<void (const UAssetUserData&)> FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle;
TDelegate<void(FCanvas&)> FSubtitlesAndClosedCaptionsDelegates::DisplaySubtitle;
