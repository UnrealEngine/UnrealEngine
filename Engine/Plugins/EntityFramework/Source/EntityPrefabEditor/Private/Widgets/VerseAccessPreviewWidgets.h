// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Columns/VerseAccessSpecifierColumns.h"
#include "DataStorage/Handles.h"
#include "DataStorage/Scope/EditorDataScopeTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FStructOnScope;
class IStructureDetailsView;
struct FPropertyChangedEvent;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

/** Tells the user the editor is previewing access specifiers, and which, while an access preview mode is set. */
class SVerseAccessPreviewBanner : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVerseAccessPreviewBanner)
	{
	}

		/** The access preview in effect, which the owner already keeps up to date */
		SLATE_ATTRIBUTE(FVerseAccessPreviewColumn, AccessPreview)
		/** Opens the access preview settings */
		SLATE_EVENT(FSimpleDelegate, OnOpenSettings)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	EVisibility GetBannerVisibility() const;
	FText GetBannerText() const;

	TAttribute<FVerseAccessPreviewColumn> AccessPreview;
};

/**
 * Settings for the access preview: which Verse path content is previewed as, and how what it can't see is shown. Edits a copy of the published
 * preview in a details view and publishes it through SetAccessPreview.
 */
class SVerseAccessPreviewSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVerseAccessPreviewSettings)
		: _Storage(nullptr)
		, _ScopeRow(FTedsRowHandle{})
	{
	}

		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)
		/** Scope row the access preview is published on */
		SLATE_ARGUMENT(FTedsRowHandle, ScopeRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	void OnFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent);

	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
	FTedsRowHandle ScopeRow = FTedsRowHandle{};

	TSharedPtr<IStructureDetailsView> DetailsView;

	// The copy of the published preview the details view edits
	TSharedPtr<FStructOnScope> AccessPreviewStruct;

	// The published preview's version when the copy was last refreshed
	UE::Editor::DataStorage::Scope::FScopeDataVersion LastAccessPreviewVersion;
};
