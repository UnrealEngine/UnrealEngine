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
		LastOpenedUrl = Url;

		EOpenBrowserMode OpenBrowserMode =
			IsCurrentUrlMainUrl()
			? EOpenBrowserMode::Embedded
			: Config->OpenBrowserModeFromNavigation(
				Url, Request.bIsRedirect, LastOpenedNonRedirectUrl);

		// If the page can be opened in the embedded browser keep track of the last non-redirect URL.
		if (OpenBrowserMode == EOpenBrowserMode::Embedded && !Request.bIsRedirect)
		{
			LastOpenedNonRedirectUrl = Url;
		}
		return OpenBrowserMode;
	}

	bool FWebBrowserNavigationPolicy::IsCurrentUrlMainUrl() const
	{
		return !Config->MainUrl.IsEmpty() && LastOpenedUrl.StartsWith(Config->MainUrl);
	}
}