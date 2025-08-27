// Copyright Epic Games, Inc. All Rights Reserved.

#include "HomeScreenWeb.h"

void UHomeScreenWeb::NavigateTo(EMainSectionMenu InSectionToNavigate)
{
	SectionToNavigate = InSectionToNavigate;

	OnNavigationChangedDelegate.Broadcast(InSectionToNavigate);
}

void UHomeScreenWeb::OpenWebPage(const FString& InURL) const
{
	FPlatformProcess::LaunchURL(*InURL, nullptr, nullptr);
}
