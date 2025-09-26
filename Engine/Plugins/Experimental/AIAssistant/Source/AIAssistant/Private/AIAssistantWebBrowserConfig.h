// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Regex.h"

#include "AIAssistantConfig.h"

namespace UE::AIAssistant
{
	// Where to load a URL.
	enum class EOpenBrowserMode
	{
		Embedded,  // Open in the Unreal embedded browser.
		System,    // Open in the system web browser.
	};

	// Loads configuration and determines whether URLs can be loaded in the embedded browser.
	class FWebBrowserConfig : public FAIAssistantConfig
	{
	public:
		explicit FWebBrowserConfig(FAIAssistantConfig&& Config);

		// Determine the browser that should be used to open the specified URL as the result
		// of a navigation event.
		EOpenBrowserMode OpenBrowserModeFromNavigation(
			const FString& Url, bool bUrlIsFromRedirect,
			const FString& LastOpenedNonRedirectUrl) const;

		// Determine the browser used to open a URL purely from the allow list.
		EOpenBrowserMode OpenBrowserModeFromUrl(const FString& Url) const;

	private:
		TArray<FRegexPattern> AllowedUrlRegexPatterns;
	};
}
