// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleWorldBookmarkColumn.h"
#include "DoodleEditorStyle.h"
#include "EditorState/WorldEditorState.h"
#include "LevelEditor/DoodleLevelEditorState.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "WorldBookmark/WorldBookmark.h"

#define LOCTEXT_NAMESPACE "DoodleWorldBookmarkColumn"

namespace UE::Doodle
{
namespace Private
{
namespace
{

const UDoodleLevelEditorState* FindDoodleState(UWorldBookmark* InWorldBookmark)
{
	return InWorldBookmark ? InWorldBookmark->GetEditorState<UDoodleLevelEditorState>() : nullptr;
}

FText GetBookmarkWorldName(UWorldBookmark* InWorldBookmark)
{
	if (InWorldBookmark)
	{
		if (const UWorldEditorState* WorldEditorState = InWorldBookmark->GetEditorState<UWorldEditorState>())
		{
			return FText::FromString(WorldEditorState->GetStateWorld().GetAssetName());
		}
	}
	return FText::GetEmpty();
}

TSharedRef<SWidget> CreateColumnWidget(UWorldBookmark* InWorldBookmark)
{
	return SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(FMargin(0.0f))
			.Visibility(TAttribute<EVisibility>::CreateWeakLambda(InWorldBookmark,
				[InWorldBookmark]->EVisibility
				{
					const UDoodleLevelEditorState* DoodleState = FindDoodleState(InWorldBookmark);
					return DoodleState && DoodleState->HasScene() ? EVisibility::Visible : EVisibility::Collapsed;
				}))
			.ToolTipText(TAttribute<FText>::CreateWeakLambda(InWorldBookmark,
				[InWorldBookmark]->FText
				{
					if (const UDoodleLevelEditorState* DoodleState = FindDoodleState(InWorldBookmark))
					{
						const FText WorldName = GetBookmarkWorldName(InWorldBookmark);
						return DoodleState->ShouldOpenCanvasOnRestore()
							? FText::Format(LOCTEXT("OpenCanvas_WithAutoOpen", "Doodle for {0}, opens automatically when this bookmark is loaded.\nClick to open it now."), WorldName)
							: FText::Format(LOCTEXT("OpenCanvas_NoAutoOpen", "Doodle for {0}.\nClick to open it in the active viewport."), WorldName);
					}
					return FText::GetEmpty();
				}))
			.OnClicked(FOnClicked::CreateWeakLambda(InWorldBookmark,
				[InWorldBookmark]->FReply
				{
					if (const UDoodleLevelEditorState* DoodleState = FindDoodleState(InWorldBookmark))
					{
						DoodleState->OpenCanvas();
					}
					return FReply::Handled();
				}))
			[
				SNew(SImage)
				.DesiredSizeOverride(FVector2D(16, 16))
				.Image(FEditorStyle::Get().GetBrush("DoodleEditorCommands.ToggleOpenDoodleCanvas"))
				.ColorAndOpacity(TAttribute<FSlateColor>::CreateWeakLambda(InWorldBookmark,
					[InWorldBookmark]()->FSlateColor
					{
						const UDoodleLevelEditorState* DoodleState = FindDoodleState(InWorldBookmark);
						return DoodleState && DoodleState->ShouldOpenCanvasOnRestore()
							? FStyleColors::AccentBlue
							: FStyleColors::AccentGray;
					}))
			]
		];
}

} // Anonymous namespace
} // Private

FName GetWorldBookmarkColumnId()
{
	static const FName Id = "Doodle";
	return Id;
}

UE::WorldBookmark::IWorldBookmarkModule::FColumnEntry MakeWorldBookmarkColumnEntry()
{
	using FColumnContext = UE::WorldBookmark::IWorldBookmarkModule::FColumnContext;
	using FColumnEntry = UE::WorldBookmark::IWorldBookmarkModule::FColumnEntry;

	FColumnEntry ColumnEntry;
	ColumnEntry.Id = GetWorldBookmarkColumnId();
	ColumnEntry.DefaultLabel = LOCTEXT("ColumnDisplayText", "Doodle");
	ColumnEntry.ToolTipText = LOCTEXT("ColumnToolTipText", "Indicates whether the bookmark captured a doodle drawing.");
	ColumnEntry.HeaderIcon = FSlateIcon(FEditorStyle::Get().GetStyleSetName(), "DoodleEditorCommands.ToggleOpenDoodleCanvas");
	ColumnEntry.FixedWidth = 24.0f;
	ColumnEntry.CreateWidget = TDelegate<TSharedRef<SWidget>(const FColumnContext&)>::CreateLambda(
		[](const FColumnContext& InColumnContext) -> TSharedRef<SWidget>
		{
			return Private::CreateColumnWidget(InColumnContext.WorldBookmark);
		});

	return ColumnEntry;
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
