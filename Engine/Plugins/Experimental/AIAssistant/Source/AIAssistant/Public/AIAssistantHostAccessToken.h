// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"

namespace UE::AIAssistant
{
	/**
	 * An access token for the assistant service, made by the application hosting the assistant
	 * from its own sign-in (UEFN, for example), so the assistant can act for the signed-in user
	 * without a sign-in of its own.
	 *
	 * The token is a credential: do not log it or store it on disk.
	 *
	 * Game thread only.
	 */
	class IHostAccessToken
	{
	public:
		virtual ~IHostAccessToken() = default;

		// Ask for a token that can be used now. Callback is called once, possibly before this
		// returns, with the token, or with an empty string when the host cannot make one.
		virtual void RequestToken(TFunction<void(const FString& AccessToken)> Callback) = 0;

		// The token held now, or an empty string when none is held or the one held is about to
		// expire. Never waits and never makes a token, for a caller that cannot wait for one.
		virtual FString GetToken() const = 0;

		// Drop the token held now, so the next request makes a new one. For a consumer whose
		// token the service refused.
		virtual void Invalidate() = 0;

		// Broadcast each time a token becomes available or the one held is dropped.
		virtual FSimpleMulticastDelegate& OnChanged() = 0;
	};
}
