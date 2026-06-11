// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenericPlatform/AsyncInputConsumer.h"
#include "Templates/SharedPointer.h"

class FGenericApplicationMessageHandler;

/**
 * The default game-thread input event consumer. This handler should only ever
 * have its input queue processed on the game thread.
 *
 * This will forward all input events to the Slate message handler for processing on
 * the game thread.
 */
class FGameThreadInputEventConsumer : public FAsyncInputConsumer
{
public:
	APPLICATIONCORE_API explicit FGameThreadInputEventConsumer(const TSharedRef<FGenericApplicationMessageHandler>& InInnerHandler);
	APPLICATIONCORE_API virtual ~FGameThreadInputEventConsumer() override;

	const TSharedRef<FGenericApplicationMessageHandler>& GetInnerHandler() const { return InnerHandler; }
	
	APPLICATIONCORE_API virtual void HandleInputEvent(const FGenericPlatformInputEvent& InEvent) override;

protected:
	APPLICATIONCORE_API virtual const TCHAR* GetConsumerName() const override;

private:
	TSharedRef<FGenericApplicationMessageHandler> InnerHandler;
};
