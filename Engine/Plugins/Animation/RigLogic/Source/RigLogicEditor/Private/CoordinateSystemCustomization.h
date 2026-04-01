// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Fonts/SlateFontInfo.h"
#include "Input/Reply.h"
#include "DNACommon.h"

class FCoordinateSystemCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;

private:
	/** Read the current committed values from the property handles */
	void ReadFromProperty();

	/** Is the staged state different from the committed property? */
	bool HasPendingChanges() const;

	/** Is the staged coordinate system valid? (3 distinct spatial dimensions) */
	bool IsValid() const;

	FReply OnApplyClicked();

	TSharedRef<SWidget> GenerateDirectionWidget(TSharedPtr<FString> InItem);
	FText GetCurrentText(int32 AxisIndex) const;
	void OnAxisSelectionChanged(TSharedPtr<FString> NewValue, ESelectInfo::Type SelectInfo, int32 AxisIndex);

	/** The struct-level property handle */
	TSharedPtr<IPropertyHandle> StructPropertyHandle;

	/** Child handles for XAxis, YAxis, ZAxis */
	TSharedPtr<IPropertyHandle> AxisHandles[3];

	/** Staged values (local edits before Apply) */
	EDirection StagedAxes[3] = { EDirection::Left, EDirection::Front, EDirection::Up };

	/** Options for the combo boxes */
	TArray<TSharedPtr<FString>> DirectionOptions;

	/** Cached detail panel font */
	FSlateFontInfo DetailFont;
};
