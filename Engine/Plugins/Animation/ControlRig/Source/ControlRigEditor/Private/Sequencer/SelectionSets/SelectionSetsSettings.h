// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Engine/DeveloperSettings.h"
#include "Containers/EnumAsByte.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/Object.h"
#include "Math/Color.h"
#include "Containers/Array.h"

#include "SelectionSetsSettings.generated.h"


#define UE_API CONTROLRIGEDITOR_API

UENUM()
enum class ESelectionSetsLayout : uint8
{
	Vertical	  UMETA(DisplayName = "Vertical"),
	Horizontal	  UMETA(DisplayName = "Horizontal"),
};

UENUM()
enum class ESelectionSetsActorSetVisibility : uint8
{
	AllVisible			 UMETA(DisplayName = "All Visible"),
	MultipleControRigs	 UMETA(DisplayName = "Multiple Control Rigs"),
};


/** Serializable options for animation mode selection sets. */
UCLASS(MinimalAPI, config=EditorPerProjectUserSettings)
class USelectionSetsSettings : public UDeveloperSettings
{
public:
	GENERATED_BODY()

	DECLARE_MULTICAST_DELEGATE(FOnLayoutChanged);
	DECLARE_MULTICAST_DELEGATE(FOnActorSetVisibilityChanged);

	UE_API USelectionSetsSettings();

	const TArray<FLinearColor>& GetCustomColors() const { return CustomColors; }

	ESelectionSetsLayout GetSelectionSetsLayout() const { return SelectionSetsLayout; }

	ESelectionSetsActorSetVisibility GetSelectionSetsActorSetVisibility() const { return SelectionSetsActorSetVisibility;  }


	FOnLayoutChanged& GetOnLayoutChanged() { return OnLayoutChanged; }
	FOnActorSetVisibilityChanged& GetOActorSetVisibilityChanged() { return OnActorSetVisibilityChanged; }

protected:

	/* Whether layout is horizontal or vertical. Need to re-enter animation mode for change to take place */
	UPROPERTY(config, EditAnywhere, Category = "Layout")
	ESelectionSetsLayout SelectionSetsLayout;

	/* Whether or not we always show valid actors, or only show them when multiple control rigs match sets. Need to re-enter animation mode for change to take place */
	UPROPERTY(config, EditAnywhere, Category = "Layout")
	ESelectionSetsActorSetVisibility SelectionSetsActorSetVisibility;

	/** Set of colors to use for selection sets*/
	UPROPERTY(config, EditAnywhere, Category="Colors")
	TArray<FLinearColor> CustomColors;

	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

private:

	FOnLayoutChanged OnLayoutChanged;
	FOnActorSetVisibilityChanged OnActorSetVisibilityChanged;

};

#undef UE_API
