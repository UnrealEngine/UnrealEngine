// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "IPixelStreaming2VideoConsumer.h"
#include "UObject/Interface.h"

#include "IPixelStreaming2VideoSink.generated.h"

UINTERFACE(MinimalAPI)
class UPixelStreaming2VideoSink : public UInterface
{
	GENERATED_BODY()
};

class IPixelStreaming2VideoConsumer;

/**
 * Interface for a sink that collects video coming in from the browser and passes into into UE.
 */
class PIXELSTREAMING2CORE_API IPixelStreaming2VideoSink
{
	GENERATED_BODY()

public:
	/**
	 * @brief Add a video consumer to the sink.
	 * @param VideoConsumer The video consumer to add to the sink.
	 */
	virtual void AddVideoConsumer(IPixelStreaming2VideoConsumer* VideoConsumer) = 0;

	/**
	 * @brief Remove a video consumer to remove from the sink.
	 * @param VideoConsumer The video consumer to remove from the sink.
	 */
	virtual void RemoveVideoConsumer(IPixelStreaming2VideoConsumer* VideoConsumer) = 0;
};
