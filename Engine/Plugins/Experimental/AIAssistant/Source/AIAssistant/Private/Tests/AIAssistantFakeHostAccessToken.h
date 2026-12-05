// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

#include "AIAssistantHostAccessToken.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	// Host access token for tests. Answers each request at once with Token.
	class FFakeHostAccessToken : public IHostAccessToken
	{
	public:
		//~ Begin IHostAccessToken interface
		virtual void RequestToken(TFunction<void(const FString& AccessToken)> Callback) override
		{
			++RequestTokenCount;
			Callback(Token);
		}

		virtual void Invalidate() override
		{
			++InvalidateCount;
		}

		virtual FSimpleMulticastDelegate& OnChanged() override
		{
			return ChangedDelegate;
		}
		//~ End IHostAccessToken interface

	public:
		// Made up, not a real token.
		FString Token = TEXT("fake-host-access-token");
		int32 RequestTokenCount = 0;
		int32 InvalidateCount = 0;

	private:
		FSimpleMulticastDelegate ChangedDelegate;
	};
}

#endif
