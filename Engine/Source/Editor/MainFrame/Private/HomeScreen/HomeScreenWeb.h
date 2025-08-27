// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "HomeScreenCommon.h"
#include "UObject/Object.h"
#include "HomeScreenWeb.generated.h"

DECLARE_MULTICAST_DELEGATE_OneParam(FOnNavigationChanged, const EMainSectionMenu);

UCLASS()
class UHomeScreenWeb : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void NavigateTo(EMainSectionMenu InSectionToNavigate);
	FOnNavigationChanged& OnNavigationChanged() { return OnNavigationChangedDelegate; }

	UFUNCTION()
	void OpenWebPage(const FString& InURL) const;

private:
	FOnNavigationChanged OnNavigationChangedDelegate;
	EMainSectionMenu SectionToNavigate = EMainSectionMenu::None;
};
