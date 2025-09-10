// Copyright Epic Games, Inc. All Rights Reserved.

#include "HomeScreenWeb.h"
#include "Internationalization/Regex.h"
#include "Misc/MessageDialog.h"

#define LOCTEXT_NAMESPACE "HomeScreenWeb"

void UHomeScreenWeb::NavigateTo(EMainSectionMenu InSectionToNavigate)
{
	SectionToNavigate = InSectionToNavigate;

	OnNavigationChangedDelegate.Broadcast(InSectionToNavigate);
}

void UHomeScreenWeb::OpenWebPage(const FString& InURL) const
{
	FText ErrorText = FText::Format(LOCTEXT("LaunchingURLNotAllowed", "Given URL is not registered as an allowed one:\n {0}"), FText::FromString(InURL));
	if (!InURL.StartsWith("http"))
	{
		FMessageDialog::Open(EAppMsgType::Ok, ErrorText);
		return;
	}

	FString Domain;
	FString Protocol;
	InURL.Split("://", &Protocol, &Domain);

	const FString EpicOriginRegex = TEXT("^(www|www2|localhost|dev|docs|forums|company|legal)?(\\.staging)?\\.?(unrealengine|epicgames|twinmotion|metahuman|realityscan|kidswebservices|fab|quixel)(\\.com|-(ci|gamedev)\\.ol\\.epicgames\\.net)/?");
	FRegexPattern URLPattern(EpicOriginRegex);
	FRegexMatcher Matcher(URLPattern, Domain);

	if (Matcher.FindNext())
	{
		FPlatformProcess::LaunchURL(*InURL, nullptr, nullptr);
	}
	else
	{
		FMessageDialog::Open(EAppMsgType::Ok, ErrorText);
	}
}

#undef LOCTEXT_NAMESPACE
