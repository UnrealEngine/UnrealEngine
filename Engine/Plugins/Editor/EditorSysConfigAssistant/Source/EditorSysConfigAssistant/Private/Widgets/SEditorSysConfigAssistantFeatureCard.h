// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "EditorSysConfigColumns.h"
#include "EditorSysConfigFeature.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/SlateDelegates.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SEditorSysConfigAssistantFeatureCard;

template <>
struct TWidgetTypeTraits<SEditorSysConfigAssistantFeatureCard>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * A single feature card in the system config grid.
 */
class SEditorSysConfigAssistantFeatureCard
	: public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SEditorSysConfigAssistantFeatureCard) { }
		/** The data storage row this card reads its display data from. See FEditorSysConfigFeatureDataColumn */
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, FeatureRow)

		/** Invoked when the user clicks Fix. */
		SLATE_EVENT(FSimpleDelegate, OnFix)

		/** Invoked when the user clicks refresh to re-run the check. */
		SLATE_EVENT(FSimpleDelegate, OnRefresh)

		/** Invoked when the user ignores the card. */
		SLATE_EVENT(FSimpleDelegate, OnIgnore)

		/** Invoked when the user restores an ignored card. */
		SLATE_EVENT(FSimpleDelegate, OnRestore)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	/** Returns the row's display data, or null until the data storage has a populated row for this card. */
	const FEditorSysConfigFeatureDataColumn* GetFeatureData() const;

	/** The feature's status, or Pending until the row is populated. */
	EEditorSysConfigStatus GetDisplayedStatus() const;

	/** Title-row status icon. An ignored card shows an Info icon in place of its status icon. */
	const FSlateBrush* GetTitleStatusBrush() const;

	/** Title-row status icon color. The dots and ignored Info icon are monochrome, the other status icons keep their own color. */
	FSlateColor GetTitleIconColor() const;

	/** Monochrome status icon for the value line; drawn in the text color rather than its own. */
	const FSlateBrush* GetMonochromeStatusBrush() const;

	bool IsCheckRunning() const;

	/** The spinner shows while a real check runs or the minimum-spin hold is still active. */
	bool IsRefreshInProgress() const;

	EVisibility GetRefreshButtonVisibility() const;

	EVisibility GetThrobberVisibility() const;

	/** The value row and status line are hidden while a check runs, so they can update unseen. */
	EVisibility GetStatusElementsVisibility() const;

	FText GetDisplayName() const;

	FText GetDisplayDescription() const;

	FText GetDisplayValue() const;

	FText GetStatusDescription() const;

	bool IsIgnored() const;

	EVisibility GetFixVisibility() const;

	/** The Ignore and Restore row, collapsed for a feature the card offers no ignore action for. */
	EVisibility GetIgnoreRestoreRowVisibility() const;

	EVisibility GetIgnoreVisibility() const;

	EVisibility GetRestoreVisibility() const;

	/**
	 * Builds one title-row icon button so Fix, refresh and the status icon share one footprint and style.
	 * Pass an unbound OnClicked and HitTestInvisible visibility for a display-only icon.
	 */
	TSharedRef<SWidget> MakeTitleIconButton(
		const TAttribute<const FSlateBrush*>& Icon,
		const TAttribute<FSlateColor>& IconColor,
		const TAttribute<FText>& ToolTip,
		const TAttribute<EVisibility>& InVisibility,
		FOnClicked OnClicked);

	FReply HandleFixClicked();

	FReply HandleRefreshClicked();

	/** Ends the minimum spinner hold once MinRefreshSpinnerSeconds has elapsed. */
	EActiveTimerReturnType EndRefreshHold(double InCurrentTime, float InDeltaTime);

	void HandleIgnoreNavigate();

	void HandleRestoreNavigate();

	/** Opens hyperlinks embedded in a feature description via <a id="browser" href="..."> markup. */
	static void HandleHyperlinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata);

	/** Opens documentation links in a feature description via <a id="doc" href="..."> markup, where href is a page id. */
	static void HandleDocumentationLinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata);

private:

	/** The data storage row this card reads its display data from. */
	UE::Editor::DataStorage::RowHandle FeatureRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** Minimum time the spinner stays up after a refresh click, so an instant check does not feel like nothing happened. */
	static constexpr float MinRefreshSpinnerSeconds = 0.5f;

	/** Active timer for the minimum spinner hold. While the handle is valid the spinner stays up and the status elements stay hidden. */
	TSharedPtr<FActiveTimerHandle> RefreshHoldTimerHandle;

	FSimpleDelegate OnFix;
	FSimpleDelegate OnRefresh;
	FSimpleDelegate OnIgnore;
	FSimpleDelegate OnRestore;
};
