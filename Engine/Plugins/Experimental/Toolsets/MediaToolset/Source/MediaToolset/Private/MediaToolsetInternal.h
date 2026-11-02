// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "MediaToolsetVideo/MediaRequest.h"

class UToolCallAsyncResultImage;

/** This module's own log category, shared so any part of it can report a breach of its invariants. */
DECLARE_LOG_CATEGORY_EXTERN(LogMediaToolset, Log, All);

namespace UE::MediaToolset::Private
{
	using UE::MediaToolsetVideo::FMediaRequest;
	using UE::MediaToolsetVideo::FMediaRequestTracker;
	using UE::MediaToolsetVideo::CanTouchResultObject;

	/** This module's request tracker; initialized and shut down by FMediaToolsetModule. */
	FMediaRequestTracker& GetMediaRequests();

	void StartImageRead(const FString& FullPath, UToolCallAsyncResultImage* Result);
}
