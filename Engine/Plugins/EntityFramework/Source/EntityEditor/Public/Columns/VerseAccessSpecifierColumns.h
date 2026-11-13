// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "IVerseAccessSpecifierProvider.h"

#include "VerseAccessSpecifierColumns.generated.h"

/**
 * Whether Verse access specifiers are enforced in editor workflows, derived from the Verse.EnforceAccessSpecifierVisibility CVar
 * and the open Verse project's language version. The entity editor publishes it as scope data on the TEDS root scope, and it applies
 * editor-wide: no other scope should set it, since callers check it against different scopes and would disagree. Readers that cache
 * access results watch its GetScopeDataVersion to know when to refresh.
 */
USTRUCT(meta = (DisplayName = "Verse access specifier enforcement", Hidden))
struct FVerseAccessSpecifierEnforcementColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	bool bEnforced = false;
};

/** Which Verse path an access preview shows content as seen from. */
UENUM()
enum class EVerseAccessPreviewMode : uint8
{
	None UMETA(DisplayName = "Default",
		ToolTip = "You see any content that is accessible to the content's current Verse path when you are in that content's scope."),
	AsPublished UMETA(DisplayName = "As Published", ToolTip = "You see any content that has an access specifier of public."),
};

/** How an access preview shows content the previewed path can't see. */
UENUM()
enum class EVerseAccessPreviewVisualization : uint8
{
	Mark UMETA(DisplayName = "Compare", ToolTip = "Applies a visual effect to content as if you are viewing the content from the specified scope."),
	Preview UMETA(DisplayName = "Preview", ToolTip = "Hides content as if you are viewing the content from the specified scope."),
};

/**
 * An editor's access preview setting. Published as scope data on the editor's scope row, so every panel under that scope uses it.
 */
USTRUCT(meta = (DisplayName = "Verse access preview", Hidden))
struct FVerseAccessPreviewColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Which Verse path content is shown as seen from. */
	UPROPERTY(EditAnywhere, Category = "Preview", meta = (DisplayName = "Preview Access"))
	EVerseAccessPreviewMode Mode = EVerseAccessPreviewMode::None;

	/** How content the Verse path can't see is shown. */
	UPROPERTY(EditAnywhere, Category = "Preview",
		meta = (DisplayName = "Preview Visualization", EditCondition = "Mode != EVerseAccessPreviewMode::None"))
	EVerseAccessPreviewVisualization Visualization = EVerseAccessPreviewVisualization::Mark;

	/** The Verse path row content is checked from, set to match Mode when published. Empty while not previewing. */
	UPROPERTY()
	FTedsRowHandle PreviewVerseRow;

	/** Whether content is checked from PreviewVerseRow rather than its own editing scope */
	bool IsPreviewActive() const
	{
		return PreviewVerseRow != FTedsRowHandle{};
	}

	bool operator==(const FVerseAccessPreviewColumn& Other) const
	{
		return Mode == Other.Mode && Visualization == Other.Visualization && PreviewVerseRow == Other.PreviewVerseRow;
	}
};

/** Marks a component tree row or an outliner cell's widget row the previewed path can't see, while comparing. Set through SetAccessPreviewMark. */
USTRUCT(meta = (DisplayName = "Marked for access preview", Hidden))
struct FVerseAccessPreviewMarkedColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Why the previewed path can't see the row, for the mark's tooltip. */
	UE::Editor::DataStorage::FVerseAccessDecision Decision;
};
