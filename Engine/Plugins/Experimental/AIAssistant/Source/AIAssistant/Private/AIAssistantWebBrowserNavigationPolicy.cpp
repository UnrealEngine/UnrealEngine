// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebBrowserNavigationPolicy.h"

#include "IWebBrowserWindow.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantWebBrowserConfig.h"

namespace UE::AIAssistant
{
	FWebBrowserNavigationPolicy::FWebBrowserNavigationPolicy(
		TSharedRef<FWebBrowserConfig> WebBrowserConfig) :
		Config(WebBrowserConfig)
	{
	}

	EOpenBrowserMode FWebBrowserNavigationPolicy::Update(
		const FString& Url, const FWebNavigationRequest& Request)
	{
		bOpenedUrlChanged = Url != LastOpenedUrl;

		EOpenBrowserMode OpenBrowserMode =
			IsMainUrl(Url)
			? EOpenBrowserMode::Embedded
			: Config->OpenBrowserModeFromNavigation(
				Url, Request.bIsRedirect, LastOpenedNonRedirectUrl);

		if (OpenBrowserMode == EOpenBrowserMode::Embedded)
		{
			LastOpenedUrl = Url;
			// If the page can be opened in the embedded browser keep track of the last
			// non-redirect URL.
			if (!Request.bIsRedirect) LastOpenedNonRedirectUrl = Url;
		}
		return OpenBrowserMode;
	}

	bool FWebBrowserNavigationPolicy::IsCurrentUrlMainUrl() const
	{
		return IsMainUrl(LastOpenedUrl);
	}

	bool FWebBrowserNavigationPolicy::IsMainUrl(const FString& Url) const
	{
		return !Config->MainUrl.IsEmpty() && Url.StartsWith(Config->MainUrl);
	}
}