// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GizmoElementWidget.h"
#include "Math/UnitConversion.h"
#include "Styling/SlateColor.h"

#include "GizmoElementValueWidget.generated.h"

class SWidget;

/**
 * 
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementValueWidget : public UGizmoElementWidget
{
	GENERATED_BODY()

public:
	UGizmoElementValueWidget();

	void SetText(const FText& InText);
	FText GetText() const;

	void SetUnitText(const double InValue, const EUnitType InUnitType, const FNumberFormattingOptions& InNumberFormattingOptions = FNumberFormattingOptions::DefaultNoGrouping());

private:
	FSlateColor GetBackgroundColorAndOpacity() const;

private:
	UPROPERTY(Getter, Setter)
	FText Text;
	
	TSharedPtr<SWidget> ValueWidget = nullptr;
};
