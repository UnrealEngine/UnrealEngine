// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Delegates/Delegate.h"

class FCanvas;
class UAssetUserData;

class ENGINE_API FSubtitlesAndClosedCaptionsDelegates
{
public:

	// Have the subtitle subsystem to queue up a subtitle
	static TDelegate<void(const UAssetUserData&)> QueueSubtitle;

	// Have the subtitle subsystem to display the highest priority subtitle. DisplaySubtitles is expected to be called/drawn per frame.
	static TDelegate<void(FCanvas&)> DisplaySubtitle;
};


