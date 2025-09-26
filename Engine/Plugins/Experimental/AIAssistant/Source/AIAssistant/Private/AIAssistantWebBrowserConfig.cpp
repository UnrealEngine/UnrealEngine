// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebBrowserConfig.h"

#include "Containers/UnrealString.h"
#include "Templates/UnrealTemplate.h"


namespace UE::AIAssistant
{
	FWebBrowserConfig::FWebBrowserConfig(FAIAssistantConfig&& Config) :
		FAIAssistantConfig(MoveTemp(Config))
	{
		// Cache regex patterns to avoid reallocation / compilation.
		AllowedUrlRegexPatterns = GetAllowedUrlRegexPatterns();
	}

	EOpenBrowserMode FWebBrowserConfig::OpenBrowserModeFromNavigation(
		const FString& Url, bool bUrlIsFromRedirect,
		const FString& LastOpenedNonRedirectUrl) const
	{
		EOpenBrowserMode OpenBrowserMode = OpenBrowserModeFromUrl(Url);

		// Allow redirects from allowed pages, to be loaded in the embedded browser.
		//
		// For example, the following is navigation flow that would load pages in the embedded
		// browser:
		// * Navigate to http://allowed.com - load in embedded browser
		// * Redirect to http://not-explicitly-allowed.com  - load in embedded browser
		// * Redirect to http://allowed.com/logged-in - load in embedded browser
		// 
		// The following is navigation flow that would prevent a page from being loaded in the
		// embedded browser:
		// * Navigate to http://not-allowed.com - load in embedded browser
		// * Navigate to http://not-explicitly-allowed.com  - load in system browser
		if (OpenBrowserMode == EOpenBrowserMode::System && bUrlIsFromRedirect)
		{
			OpenBrowserMode = OpenBrowserModeFromUrl(LastOpenedNonRedirectUrl);
		}
		return OpenBrowserMode;
	}

	EOpenBrowserMode FWebBrowserConfig::OpenBrowserModeFromUrl(
		const FString& Url) const
	{
		for (const FRegexPattern& Pattern : AllowedUrlRegexPatterns)
		{
			if (FRegexMatcher(Pattern, Url).FindNext()) return EOpenBrowserMode::Embedded;
		}
		return EOpenBrowserMode::System;
	}
}