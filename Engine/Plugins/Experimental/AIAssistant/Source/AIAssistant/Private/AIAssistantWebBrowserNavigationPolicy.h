// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantWebBrowserConfig.h"

struct FWebNavigationRequest;

namespace UE::AIAssistant
{
	class FWebBrowserNavigationPolicy
	{
	public:
		FWebBrowserNavigationPolicy(TSharedRef<FWebBrowserConfig> WebBrowserConfig);

		// Determine the open browser mode and update the current navigation state.
		EOpenBrowserMode Update(const FString& Url, const FWebNavigationRequest& Request);

		// Has the opened URL changed since the last call to update.
		bool HasOpenedUrlChanged() const { return bOpenedUrlChanged; }

		// Whether the current URL is the main URL in the config.
		bool IsCurrentUrlMainUrl() const;

	private:
		// Whether the specified URL is the main URL in the config.
		bool IsMainUrl(const FString& Url) const;

	private:
		TSharedRef<FWebBrowserConfig> Config;
		// Previously opened URL.
		FString LastOpenedUrl;
		// Whether navigation changed.
		bool bOpenedUrlChanged = false;
		// Previously loaded URL that was not a redirect.
		FString LastOpenedNonRedirectUrl;
	};
}