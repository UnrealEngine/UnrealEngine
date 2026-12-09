// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "Styling/SlateWidgetStyle.h"

#include "NavigationBarStyle.generated.h"

USTRUCT(BlueprintType)
struct TEDSNAVIGATIONCONTEXT_API FNavigationBreadcrumbStyle
{
	GENERATED_USTRUCT_BODY()

	FNavigationBreadcrumbStyle();

	/** The default background of the breadcrumb. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush NormalBrush;
	FNavigationBreadcrumbStyle& SetNormalBrush(const FSlateBrush& InBrush) { NormalBrush = InBrush; return *this; }

	/** The background of the breadcrumb when hovered. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush HoveredBrush;
	FNavigationBreadcrumbStyle& SetHoveredBrush(const FSlateBrush& InBrush) { HoveredBrush = InBrush; return *this; }

	/** The background of the breadcrumb when pressed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush ActiveBrush;
	FNavigationBreadcrumbStyle& SetActiveBrush(const FSlateBrush& InBrush) { ActiveBrush = InBrush; return *this; }
	
	/** The background of the breadcrumb when pierced into a step. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush PiercedBrush;
	FNavigationBreadcrumbStyle& SetPiercedBrush(const FSlateBrush& InBrush) { PiercedBrush = InBrush; return *this; }


	/** The color of the name in the resting state. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor NormalForegroundColor;
	FNavigationBreadcrumbStyle& SetNormalForegroundColor(const FSlateColor& InColor) { NormalForegroundColor = InColor; return *this; }

	/** The color of the name when hovered. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor HoveredForegroundColor;
	FNavigationBreadcrumbStyle& SetHoveredForegroundColor(const FSlateColor& InColor) { HoveredForegroundColor = InColor; return *this; }

	/** The color of the name when pressed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor ActiveForegroundColor;
	FNavigationBreadcrumbStyle& SetActiveForegroundColor(const FSlateColor& InColor) { ActiveForegroundColor = InColor; return *this; }


	/** The color of the parent directory section of the crumb in the resting state. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor NormalDirectoryColor;
	FNavigationBreadcrumbStyle& SetNormalDirectoryColor(const FSlateColor& InColor) { NormalDirectoryColor = InColor; return *this; }

	/** The color of the parent directory section of the crumb when hovered. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor HoveredDirectoryColor;
	FNavigationBreadcrumbStyle& SetHoveredDirectoryColor(const FSlateColor& InColor) { HoveredDirectoryColor = InColor; return *this; }

	/** The color of the parent directory section of the crumb when pressed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor ActiveDirectoryColor;
	FNavigationBreadcrumbStyle& SetActiveDirectoryColor(const FSlateColor& InColor) { ActiveDirectoryColor = InColor; return *this; }


	/** The background of an individually-targetable step in its resting state. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush PiercedNormalStepBrush;
	FNavigationBreadcrumbStyle& SetPiercedNormalStepBrush(const FSlateBrush& InBrush) { PiercedNormalStepBrush = InBrush; return *this; }

	/** The background of an individually-targetable step when hovered. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush PiercedHoveredStepBrush;
	FNavigationBreadcrumbStyle& SetPiercedHoveredStepBrush(const FSlateBrush& InBrush) { PiercedHoveredStepBrush = InBrush; return *this; }

	/** The background of an individually-targetable step when pressed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush PiercedActiveStepBrush;
	FNavigationBreadcrumbStyle& SetPiercedActiveStepBrush(const FSlateBrush& InBrush) { PiercedActiveStepBrush = InBrush; return *this; }


	/** The text color of an individually-targetable step in its resting state. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor PiercedNormalStepColor;
	FNavigationBreadcrumbStyle& SetPiercedNormalStepColor(const FSlateColor& InColor) { PiercedNormalStepColor = InColor; return *this; }

	/** The text color of an individually-targetable step when hovered. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor PiercedHoveredStepColor;
	FNavigationBreadcrumbStyle& SetPiercedHoveredStepColor(const FSlateColor& InColor) { PiercedHoveredStepColor = InColor; return *this; }

	/** The text color of an individually-targetable step when pressed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor PiercedActiveStepColor;
	FNavigationBreadcrumbStyle& SetPiercedActiveStepColor(const FSlateColor& InColor) { PiercedActiveStepColor = InColor; return *this; }

	void GetResources(TArray<const FSlateBrush*>& OutBrushes) const
	{
		OutBrushes.Add(&NormalBrush);
		OutBrushes.Add(&HoveredBrush);
		OutBrushes.Add(&ActiveBrush);
		OutBrushes.Add(&PiercedBrush);

		OutBrushes.Add(&PiercedNormalStepBrush);
		OutBrushes.Add(&PiercedHoveredStepBrush);
		OutBrushes.Add(&PiercedActiveStepBrush);
	}

	void UnlinkColors()
	{
		NormalBrush.UnlinkColors();
		HoveredBrush.UnlinkColors();
		ActiveBrush.UnlinkColors();
		PiercedBrush.UnlinkColors();

		PiercedNormalStepBrush.UnlinkColors();
		PiercedHoveredStepBrush.UnlinkColors();
		PiercedActiveStepBrush.UnlinkColors();
	}
};

/**
 * Represents the appearance of an SNavigationBar and the SBreadcrumb widgets it lays out.
 */
USTRUCT(BlueprintType)
struct TEDSNAVIGATIONCONTEXT_API FNavigationBarStyle : public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	FNavigationBarStyle();
	virtual ~FNavigationBarStyle() override = default;

	virtual void GetResources(TArray<const FSlateBrush*>& OutBrushes) const override;

	static const FName TypeName;
	virtual const FName GetTypeName() const override { return TypeName; }

	static const FNavigationBarStyle& GetDefault();

	/** The background of the entire navigation bar. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush BackgroundBrush;
	FNavigationBarStyle& SetBackgroundBrush(const FSlateBrush& InBrush) { BackgroundBrush = InBrush; return *this; }

	/** The icon of the button that navigates backward through history. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush BackwardHistoryBrush;
	FNavigationBarStyle& SetBackwardHistoryBrush(const FSlateBrush& InBrush) { BackwardHistoryBrush = InBrush; return *this; }

	/** The icon of the button that navigates forward through history. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush ForwardHistoryBrush;
	FNavigationBarStyle& SetForwardHistoryBrush(const FSlateBrush& InBrush) { ForwardHistoryBrush = InBrush; return *this; }

	/** The size every icon in the bar is drawn at, whatever the size of its brush. Includes anything put in its side slots that asks for it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FVector2D IconSize;
	FNavigationBarStyle& SetIconSize(const FVector2D& InIconSize) { IconSize = InIconSize; return *this; }

	/** The style of the buttons that navigate backward and forward through history. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FButtonStyle HistoryButtonStyle;
	FNavigationBarStyle& SetHistoryButtonStyle(const FButtonStyle& InStyle) { HistoryButtonStyle = InStyle; return *this; }

	/** The icon placed between crumbs that aren't in a parent-child relationship. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush NavigationJumpBrush;
	FNavigationBarStyle& SetNavigationJumpBrush(const FSlateBrush& InBrush) { NavigationJumpBrush = InBrush; return *this; }

	/** The color of the underline beneath the crumbs in each of the current view scope's sub-scopes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor SubScopeColor;
	FNavigationBarStyle& SetSubScopeColor(const FSlateColor& InColor) { SubScopeColor = InColor; return *this; }

	/** The color of the underline beneath the crumbs in the sub-scope the selected crumb is in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateColor ActiveSubScopeColor;
	FNavigationBarStyle& SetActiveSubScopeColor(const FSlateColor& InColor) { ActiveSubScopeColor = InColor; return *this; }

	/** The default style of a crumb. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FNavigationBreadcrumbStyle NormalCrumb;
	FNavigationBarStyle& SetNormalCrumb(const FNavigationBreadcrumbStyle& InStyle) { NormalCrumb = InStyle; return *this; }

	/** The style of a crumb when selected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FNavigationBreadcrumbStyle SelectedCrumb;
	FNavigationBarStyle& SetSelectedCrumb(const FNavigationBreadcrumbStyle& InStyle) { SelectedCrumb = InStyle; return *this; }


	/** The text style of the crumb's name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FTextBlockStyle NameText;
	FNavigationBarStyle& SetNameText(const FTextBlockStyle& InStyle) { NameText = InStyle; return *this; }

	/** The text style of directory text that comes before the name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FTextBlockStyle DirectoryText;
	FNavigationBarStyle& SetDirectoryText(const FTextBlockStyle& InStyle) { DirectoryText = InStyle; return *this; }

	/** The style of delimiters between crumbs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FTextBlockStyle DelimiterText;
	FNavigationBarStyle& SetDelimiterText(const FTextBlockStyle& InStyle) { DelimiterText = InStyle; return *this; }

	void UnlinkColors()
	{
		BackgroundBrush.UnlinkColors();
		BackwardHistoryBrush.UnlinkColors();
		ForwardHistoryBrush.UnlinkColors();
		HistoryButtonStyle.UnlinkColors();
		NavigationJumpBrush.UnlinkColors();
		SubScopeColor.Unlink();
		ActiveSubScopeColor.Unlink();

		NormalCrumb.UnlinkColors();
		SelectedCrumb.UnlinkColors();
		
		NameText.UnlinkColors();
		DirectoryText.UnlinkColors();
		DelimiterText.UnlinkColors();
	}
};
