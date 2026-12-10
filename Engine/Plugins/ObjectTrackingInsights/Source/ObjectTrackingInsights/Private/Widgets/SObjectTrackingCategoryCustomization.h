// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "ObjectTrackingRenderSettings.h"
#include "Widgets/SCompoundWidget.h"

class FObjectTrackingSpatialPlotViewExtender;

/**
 * Marker customization options.
 * Color mode, additional shape, etc...
 */
class SObjectTrackingCategoryCustomization : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SObjectTrackingCategoryCustomization)
		: _Extender(nullptr)
	{}
		/** Extender that owns the category being customized. */
		SLATE_ARGUMENT(FObjectTrackingSpatialPlotViewExtender*, Extender)
		/** The category whose render settings are being edited. */
		SLATE_ARGUMENT(FString, Category)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	const FObjectTrackingCategoryRenderSettings& GetSettings() const;
	void CommitSettings(const FObjectTrackingCategoryRenderSettings& InSettings);

	// Color mode combo.
	TSharedRef<SWidget> OnGenerateColorModeWidget(TSharedPtr<EObjectTrackingCategoryColorMode> InMode) const;
	void OnColorModeSelectionChanged(TSharedPtr<EObjectTrackingCategoryColorMode> InMode, ESelectInfo::Type SelectInfo);
	FText GetCurrentColorModeText() const;

	// Reference-category combo (only used in DistanceFromCategory mode).
	TSharedRef<SWidget> OnGenerateReferenceCategoryWidget(TSharedPtr<FString> InCategory) const;
	void OnReferenceCategorySelectionChanged(TSharedPtr<FString> InCategory, ESelectInfo::Type SelectInfo);
	FText GetCurrentReferenceCategoryText() const;

	// Whether these rows are visible for the current color mode.
	EVisibility GetManualRowVisibility() const;
	EVisibility GetDistanceRowVisibility() const;

	// Customization can hold multiple color values to be used by different color modes
	enum class EColorSlot : uint8
	{
		Solid,
		Near,
		Far
	};

	// Color swatch helpers.
	FLinearColor GetSlotColor(EColorSlot InSlot) const;
	FReply OnColorBlockClicked(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent, EColorSlot InSlot);

	// Non-negative float settings edited by spin boxes (distance min/max, shape size). Changes only update memory while
	// the value is being dragged; the commit persists them.
	using FFloatSettingMember = float FObjectTrackingCategoryRenderSettings::*;
	float GetFloatSetting(FFloatSettingMember InMember) const;
	void OnFloatSettingChanged(float InValue, FFloatSettingMember InMember);
	void OnFloatSettingCommitted(float InValue, ETextCommit::Type InCommitType, FFloatSettingMember InMember);

	// Marker shape combo.
	TSharedRef<SWidget> OnGenerateShapeWidget(TSharedPtr<EObjectTrackingMarkerShape> InShape) const;
	void OnShapeSelectionChanged(TSharedPtr<EObjectTrackingMarkerShape> InShape, ESelectInfo::Type SelectInfo);
	FText GetCurrentShapeText() const;

	// Shape size/radius row.
	EVisibility GetShapeSizeRowVisibility() const;
	FText GetShapeSizeLabel() const;

	FObjectTrackingSpatialPlotViewExtender* Extender = nullptr;
	FString Category;

	// Arrays of SharedPtrs used to populate SComboBox drop downs
	TArray<TSharedPtr<EObjectTrackingCategoryColorMode>> ColorModeOptions;
	TArray<TSharedPtr<FString>> ReferenceCategoryOptions;
	TArray<TSharedPtr<EObjectTrackingMarkerShape>> ShapeOptions;
};
