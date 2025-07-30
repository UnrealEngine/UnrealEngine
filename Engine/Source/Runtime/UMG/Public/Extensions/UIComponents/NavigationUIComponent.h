// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Input/NavigationMetadata.h"
#include "Extensions/UIComponent.h"
#include "UObject/ObjectMacros.h"
#include "Widgets/SWidget.h"

#include "NavigationUIComponent.generated.h"

class SWidget;
class UUserWidget;

/**
* If Entered, Other Widget is the Widget Navigated From 
* If Exited , Other Widget is the Widget Navigated To
*/
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FOnNavigationTransition, EUINavigation, Type, UUserWidget*, OldFocusedWidget, UUserWidget*, NewFocusedWidget);

UCLASS(BlueprintType, Experimental)
class UNavigationUIComponent : public UUIComponent
{
	GENERATED_BODY()

private:
	virtual void OnConstruct() override;
	virtual void OnDestruct() override;

	void HandleNavigationTransition(const FNavigationTransition& NavigationTransition);
public:
	/* FNames are references to user provided functions.  */

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Navigation)
	FName OnNavigationEntered; 

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Navigation)
	FName OnNavigationExited;

private:
	/* Delegates are the concrete functions from the provided user provided function names */
	
	UPROPERTY()
	FOnNavigationTransition OnNavigationEnteredDelegate; 

	UPROPERTY()
	FOnNavigationTransition OnNavigationExitedDelegate;

	TSharedPtr<FNavigationTransitionMetadata> NavigationTransitionMetadata;
};


