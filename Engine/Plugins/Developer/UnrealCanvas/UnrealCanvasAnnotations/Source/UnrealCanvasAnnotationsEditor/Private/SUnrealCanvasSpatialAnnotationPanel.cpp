// Copyright Epic Games, Inc. All Rights Reserved.

#include "SUnrealCanvasSpatialAnnotationPanel.h"
#include "UnrealCanvasSpatialAnnotationOps.h"
#include "UnrealCanvasSpatialAnnotationLabels.h"
#include "UnrealCanvasSpatialAnnotationComponent.h"
#include "SceneCaptureService.h"

#include "SLevelViewport.h"
#include "LevelEditorViewport.h"
#include "Engine/World.h"
#include "GenericPlatform/ICursor.h"
#include "Editor.h"
#include "Selection.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Brushes/SlateColorBrush.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "UnrealCanvasSpatialAnnotationTypes.h"

#define LOCTEXT_NAMESPACE "UnrealCanvasSpatialAnnotation"

namespace
{
	using UnrealCanvasSpatialAnnotation::GroupState;

	void CollectSelectedAnnotationComponents(TArray<UUnrealCanvasSpatialAnnotationComponent*>& Out)
	{
		Out.Reset();
		if (!GEditor)
		{
			return;
		}
		USelection* Selection = GEditor->GetSelectedActors();
		if (!Selection)
		{
			return;
		}
		TArray<AActor*> Actors;
		Selection->GetSelectedObjects<AActor>(Actors);
		for (AActor* Actor : Actors)
		{
			if (Actor)
			{
				if (UUnrealCanvasSpatialAnnotationComponent* AnnotationComponent = Actor->FindComponentByClass<UUnrealCanvasSpatialAnnotationComponent>())
				{
					Out.Add(AnnotationComponent);
				}
			}
		}
	}

	FLinearColor ActiveGroupColor()
	{
		return UnrealCanvasAnnotationGroups::GroupColorLinear(GroupState().ActiveGroup);
	}

	FLinearColor DimGroupColor(EUnrealCanvasAnnotationGroup Group)
	{
		const FLinearColor Color = UnrealCanvasAnnotationGroups::GroupColorLinear(Group);
		return FLinearColor(Color.R * 0.55f, Color.G * 0.55f, Color.B * 0.55f, 1.f);
	}

	const FButtonStyle& SwatchButtonStyle()
	{
		static const FButtonStyle Style = []()
		{
			const FSlateColorBrush White(FLinearColor::White);
			FButtonStyle ButtonStyle;
			ButtonStyle.SetNormal(White);
			ButtonStyle.SetHovered(White);
			ButtonStyle.SetPressed(White);
			ButtonStyle.SetNormalPadding(FMargin(0.f));
			ButtonStyle.SetPressedPadding(FMargin(0.f));
			return ButtonStyle;
		}();
		return Style;
	}

	TSharedRef<SWidget> MakeGroupPickerSwatch(int32 Index)
	{
		const EUnrealCanvasAnnotationGroup Group = static_cast<EUnrealCanvasAnnotationGroup>(Index);
		return SNew(SBox).WidthOverride(24.f).HeightOverride(20.f)
		[
			SNew(SButton)
			.ButtonStyle(&SwatchButtonStyle())
			.HAlign(HAlign_Center).VAlign(VAlign_Center)
			.ContentPadding(FMargin(0.f))
			.ToolTipText(FText::Format(LOCTEXT("GroupPickTip", "Make group {0} active — new annotations join it."), FText::AsNumber(Index + 1)))
			.ButtonColorAndOpacity_Lambda([Index, Group]() -> FSlateColor
			{
				return (static_cast<int32>(GroupState().ActiveGroup) == Index)
					? FSlateColor(UnrealCanvasAnnotationGroups::GroupColorLinear(Group))
					: FSlateColor(DimGroupColor(Group));
			})
			.OnClicked_Lambda([Index]()
			{
				GroupState().ActiveGroup = static_cast<EUnrealCanvasAnnotationGroup>(Index);
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(Index + 1))
				.ColorAndOpacity_Lambda([Index]()
				{
					return (static_cast<int32>(GroupState().ActiveGroup) == Index)
						? FSlateColor(FLinearColor::White)
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.55f));
				})
			]
		];
	}

	TSharedRef<SWidget> MakeVisibilityToggle(int32 Index)
	{
		const EUnrealCanvasAnnotationGroup Group = static_cast<EUnrealCanvasAnnotationGroup>(Index);
		return SNew(SBox).WidthOverride(24.f).HeightOverride(20.f)
		[
			SNew(SButton)
			.ButtonStyle(&SwatchButtonStyle())
			.HAlign(HAlign_Center).VAlign(VAlign_Center)
			.ContentPadding(FMargin(0.f))
			.ToolTipText(FText::Format(LOCTEXT("GroupVisTip", "Show/hide group {0} in the annotation overlay + matte."), FText::AsNumber(Index + 1)))
			.ButtonColorAndOpacity_Lambda([Index, Group]() -> FSlateColor
			{
				return GroupState().Visible[Index]
					? FSlateColor(UnrealCanvasAnnotationGroups::GroupColorLinear(Group))
					: FSlateColor(FLinearColor(0.12f, 0.12f, 0.12f, 1.f));
			})
			.OnClicked_Lambda([Index]()
			{
				GroupState().Visible[Index] = !GroupState().Visible[Index];
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(Index + 1))
				.ColorAndOpacity_Lambda([Index]()
				{
					return GroupState().Visible[Index]
						? FSlateColor(FLinearColor::White)
						: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.4f));
				})
			]
		];
	}

}

void SUnrealCanvasSpatialAnnotationPanel::Construct(const FArguments& InArgs)
{
	WeakViewport = InArgs._Viewport;

	TSharedRef<SWidget> ShapePicker =
		SNew(SComboButton)
		.ComboButtonStyle(FAppStyle::Get(), "ComboButton")
		.ContentPadding(FMargin(6.f, 1.f))
		.ToolTipText(LOCTEXT("ShapePickTip", "Shape that Place Annotation spawns. The mesh is still swappable per-annotation in the Details panel."))
		.OnGetMenuContent(this, &SUnrealCanvasSpatialAnnotationPanel::MakeShapeMenu)
		.ButtonContent()
		[
			SNew(STextBlock)
			.Text(this, &SUnrealCanvasSpatialAnnotationPanel::GetActiveShapeText)
		];

	TSharedRef<SHorizontalBox> GroupRow = SNew(SHorizontalBox);
	GroupRow->AddSlot().VAlign(VAlign_Center).AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
	[
		SNew(STextBlock).Text(LOCTEXT("GroupPickLabel", "Group"))
	];
	for (int32 i = 0; i < UnrealCanvasAnnotationGroups::Count; ++i)
	{
		GroupRow->AddSlot().AutoWidth().Padding(0.f, 0.f, 2.f, 0.f)[ MakeGroupPickerSwatch(i) ];
	}
	GroupRow->AddSlot().VAlign(VAlign_Center).AutoWidth().Padding(14.f, 0.f, 6.f, 0.f)
	[
		SNew(STextBlock).Text(LOCTEXT("GroupVisLabel", "Visible"))
	];
	for (int32 i = 0; i < UnrealCanvasAnnotationGroups::Count; ++i)
	{
		GroupRow->AddSlot().AutoWidth().Padding(0.f, 0.f, 2.f, 0.f)[ MakeVisibilityToggle(i) ];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
		.Cursor(EMouseCursor::Default)
		.Padding(FMargin(8.f, 6.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
			SNew(SWrapBox)
			.UseAllottedSize(true)
			.InnerSlotPadding(FVector2D(6.f, 4.f))

			+ SWrapBox::Slot()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PanelTitle", "3D Annotation"))
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					FAppStyle::Get().GetBrush("Icons.PlusCircle"),
					LOCTEXT("PlaceTip", "Place Annotation -- spawn an annotation proxy (of the selected shape) in front of the camera and select it. Edit its prompt in the Details panel; the mesh is swappable there too. Saved with the level unless Persist New Annotations To Level is off in Editor Preferences."),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnPlaceClicked))
			]

			+ SWrapBox::Slot()
			.VAlign(VAlign_Center)
			[
				ShapePicker
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					FAppStyle::Get().GetBrush("Icons.Comment"),
					LOCTEXT("AnnotateSelectedTip", "Annotate Selected -- attach an annotation (prompt + coloured overlay + matte) to the selected scene actor(s) in the active group. Edit its prompt in the Details panel."),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnAnnotateSelectedClicked))
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					FAppStyle::Get().GetBrush("Icons.Tag"),
					LOCTEXT("TagSelectedTip", "Tag Selected -- add the selected scene actor(s) to the active group as a LABEL-LESS annotation: coloured in the overlay + counted in the matte, but no prompt or label. Same as Annotate Selected minus the label."),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnTagSelectedClicked))
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					FAppStyle::Get().GetBrush("Icons.Save"),
					LOCTEXT("PersistTip", "Persist to Level -- commit the transient annotations into the level so they SAVE with it (the transient proxy cubes become permanent, level-listed actors; annotate-selected components become saved instance components). Marks the level dirty -- Save to keep them. Hidden when there are none, which is the normal case while new annotations persist by default."),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnPersistClicked),
					TAttribute<EVisibility>::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::GetPersistVisibility))
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					TAttribute<const FSlateBrush*>::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::GetLabelsIcon),
					TAttribute<FText>::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::GetLabelsTooltip),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnToggleLabelsClicked))
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					TAttribute<const FSlateBrush*>::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::GetShowInViewportIcon),
					TAttribute<FText>::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::GetShowInViewportTooltip),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnToggleShowInViewportClicked))
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					FAppStyle::Get().GetBrush("Icons.MinusCircle"),
					LOCTEXT("RemoveSelectedTip", "Remove Selected -- remove the 3D annotations on the selected actors (destroys a selected proxy cube; detaches the component from an annotated actor and leaves the actor). Use Clear All for the whole scene."),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnRemoveSelectedClicked))
			]

			+ SWrapBox::Slot()
			[
				MakeIconButton(
					FAppStyle::Get().GetBrush("Icons.Delete"),
					LOCTEXT("ClearAllTip", "Clear All -- remove EVERY 3D annotation in the scene (destroys proxy cubes, detaches components from annotated actors)."),
					FOnClicked::CreateSP(this, &SUnrealCanvasSpatialAnnotationPanel::OnClearAllClicked))
			]

			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 6.f, 0.f, 0.f)
			[
				GroupRow
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center).AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock).Text(LOCTEXT("PromptLabel", "Prompt / Label"))
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center).FillWidth(1.f)
				[
					SNew(SEditableTextBox)
					.Text(this, &SUnrealCanvasSpatialAnnotationPanel::GetSelectedPromptText)
					.HintText(this, &SUnrealCanvasSpatialAnnotationPanel::GetSelectedPromptHint)
					.IsEnabled(this, &SUnrealCanvasSpatialAnnotationPanel::IsSelectedPromptEditable)
					// Defaults false, leaving abandoned text armed for the next click-away to commit.
					.RevertTextOnEscape(true)
					.OnTextCommitted(this, &SUnrealCanvasSpatialAnnotationPanel::OnSelectedPromptCommitted)
					.ToolTipText(LOCTEXT("PromptFieldTip", "Prompt of the selected annotated object(s). Also drawn as the annotation's on-screen label. Enter applies it to every selected actor, annotating any that has none yet. Clicking away applies it only if you changed it. Esc cancels."))
				]
			]
		]
	];
}

FText SUnrealCanvasSpatialAnnotationPanel::GetActiveShapeText() const
{
	return FText::FromString(UnrealCanvasAnnotationShapes::Name(ActivePlacementShape));
}

TSharedRef<SWidget> SUnrealCanvasSpatialAnnotationPanel::MakeShapeMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	for (int32 i = 0; i < UnrealCanvasAnnotationShapes::Count; ++i)
	{
		const EUnrealCanvasAnnotationShape Shape = static_cast<EUnrealCanvasAnnotationShape>(i);
		MenuBuilder.AddMenuEntry(
			FText::FromString(UnrealCanvasAnnotationShapes::Name(Shape)),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this, Shape]() { ActivePlacementShape = Shape; }),
				FCanExecuteAction(),
				FIsActionChecked::CreateSPLambda(this, [this, Shape]() { return ActivePlacementShape == Shape; })),
			NAME_None,
			EUserInterfaceActionType::RadioButton);
	}
	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SUnrealCanvasSpatialAnnotationPanel::MakeIconButton(
	TAttribute<const FSlateBrush*> Icon, TAttribute<FText> Tooltip, FOnClicked OnClicked, TAttribute<EVisibility> Visibility)
{
	return SNew(SButton)
		.Visibility(Visibility)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.ContentPadding(FMargin(4.f, 2.f))
		.ToolTipText(Tooltip)
		.OnClicked(OnClicked)
		[
			SNew(SImage)
			.Image(Icon)
			// Pinned, or a width-constrained wrap box squeezes the image to a sliver.
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
			.ColorAndOpacity(FSlateColor::UseForeground())
		];
}

EVisibility SUnrealCanvasSpatialAnnotationPanel::GetPersistVisibility() const
{
	// Polls the count the gather tick publishes, so painting the panel costs no world sweep.
	return UnrealCanvasSpatialAnnotation::TransientAnnotationCount() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}

const FSlateBrush* SUnrealCanvasSpatialAnnotationPanel::GetLabelsIcon() const
{
	return UnrealCanvasSpatialAnnotation::AreLabelsVisible()
		? FAppStyle::Get().GetBrush("Icons.Visible")
		: FAppStyle::Get().GetBrush("Icons.Hidden");
}

FText SUnrealCanvasSpatialAnnotationPanel::GetLabelsTooltip() const
{
	return UnrealCanvasSpatialAnnotation::AreLabelsVisible()
		? LOCTEXT("HideLabelsTip", "Hide Labels -- currently SHOWN. Toggles the prompt labels drawn over all annotations in the viewport.")
		: LOCTEXT("ShowLabelsTip", "Show Labels -- currently HIDDEN. Toggles the prompt labels drawn over all annotations in the viewport.");
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnToggleLabelsClicked()
{
	UnrealCanvasSpatialAnnotation::SetLabelsVisible(!UnrealCanvasSpatialAnnotation::AreLabelsVisible());
	return FReply::Handled();
}

const FSlateBrush* SUnrealCanvasSpatialAnnotationPanel::GetShowInViewportIcon() const
{
	return FSceneCaptureService::Get().IsShowAnnotationsInViewport()
		? FAppStyle::Get().GetBrush("Icons.Visibility")
		: FAppStyle::Get().GetBrush("Icons.Color");
}

FText SUnrealCanvasSpatialAnnotationPanel::GetShowInViewportTooltip() const
{
	return FSceneCaptureService::Get().IsShowAnnotationsInViewport()
		? LOCTEXT("HideInViewportTip", "Hide Overlay in Viewport -- currently SHOWN. Draws the annotation rasterizer overlay in the active perspective viewport (display only -- the captured scene color stays clean). Streaming to Unreal Canvas is not required.")
		: LOCTEXT("ShowInViewportTip", "Show Overlay in Viewport -- currently HIDDEN. Draws the annotation rasterizer overlay in the active perspective viewport (display only -- the captured scene color stays clean). Streaming to Unreal Canvas is not required.");
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnToggleShowInViewportClicked()
{
	FSceneCaptureService& CaptureService = FSceneCaptureService::Get();
	CaptureService.SetShowAnnotationsInViewport(!CaptureService.IsShowAnnotationsInViewport());
	return FReply::Handled();
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnRemoveSelectedClicked()
{
	if (UWorld* World = UnrealCanvasSpatialAnnotation::GetEditorWorld())
	{
		UnrealCanvasSpatialAnnotation::RemoveAnnotationsFromSelectedActors(World);
	}
	return FReply::Handled();
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnClearAllClicked()
{
	if (UWorld* World = UnrealCanvasSpatialAnnotation::GetEditorWorld())
	{
		UnrealCanvasSpatialAnnotation::DestroyAllAnnotations(World);
	}
	return FReply::Handled();
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnPlaceClicked()
{
	TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
	if (!Viewport.IsValid())
	{
		return FReply::Handled();
	}

	FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
	UWorld* World = Client.GetWorld();
	if (!World)
	{
		return FReply::Handled();
	}

	const FVector Location = UnrealCanvasSpatialAnnotation::DefaultSpawnLocation(&Client);
	UnrealCanvasSpatialAnnotation::PlaceProxy(
		World, Location, FRotator::ZeroRotator,
		TEXT("New annotation"), ActiveGroupColor(), /*ScaleCm*/ 0.0, /*bSelect*/ true, ActivePlacementShape);

	return FReply::Handled();
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnAnnotateSelectedClicked()
{
	TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
	if (!Viewport.IsValid())
	{
		return FReply::Handled();
	}
	if (UWorld* World = Viewport->GetLevelViewportClient().GetWorld())
	{
		UnrealCanvasSpatialAnnotation::AnnotateSelectedActors(World, TEXT("New annotation"), ActiveGroupColor());
	}
	return FReply::Handled();
}

FText SUnrealCanvasSpatialAnnotationPanel::GetSelectedPromptText() const
{
	TArray<UUnrealCanvasSpatialAnnotationComponent*> AnnotationComponents;
	CollectSelectedAnnotationComponents(AnnotationComponents);
	if (AnnotationComponents.Num() == 0)
	{
		return FText::GetEmpty();
	}
	const FString FirstPrompt = AnnotationComponents[0] ? AnnotationComponents[0]->Prompt : FString();
	for (int32 i = 1; i < AnnotationComponents.Num(); ++i)
	{
		if (!AnnotationComponents[i] || AnnotationComponents[i]->Prompt != FirstPrompt)
		{
			return FText::GetEmpty();
		}
	}
	return FText::FromString(FirstPrompt);
}

FText SUnrealCanvasSpatialAnnotationPanel::GetSelectedPromptHint() const
{
	TArray<UUnrealCanvasSpatialAnnotationComponent*> AnnotationComponents;
	CollectSelectedAnnotationComponents(AnnotationComponents);
	if (AnnotationComponents.Num() == 0)
	{
		return IsSelectedPromptEditable()
			? LOCTEXT("PromptHintAnnotate", "Type a prompt to annotate…")
			: LOCTEXT("PromptHintNone", "Select an object…");
	}
	const FString FirstPrompt = AnnotationComponents[0] ? AnnotationComponents[0]->Prompt : FString();
	for (int32 i = 1; i < AnnotationComponents.Num(); ++i)
	{
		if (!AnnotationComponents[i] || AnnotationComponents[i]->Prompt != FirstPrompt)
		{
			return LOCTEXT("PromptHintVarious", "(various values)");
		}
	}
	return LOCTEXT("PromptHintEmpty", "Prompt…");
}

bool SUnrealCanvasSpatialAnnotationPanel::IsSelectedPromptEditable() const
{
	if (!GEditor)
	{
		return false;
	}
	USelection* Selection = GEditor->GetSelectedActors();
	return Selection && Selection->CountSelections<AActor>() > 0;
}

void SUnrealCanvasSpatialAnnotationPanel::OnSelectedPromptCommitted(const FText& NewText, ETextCommit::Type CommitType)
{
	// Enter clears focus itself, so OnCleared arrives right after OnEnter and would double-apply.
	if ((CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus) || !GEditor)
	{
		return;
	}

	// Slate commits on focus loss even when unchanged; a mixed selection shows empty, which would wipe every prompt.
	if (CommitType == ETextCommit::OnUserMovedFocus
		&& NewText.ToString().Equals(GetSelectedPromptText().ToString(), ESearchCase::CaseSensitive))
	{
		return;
	}
	USelection* Selection = GEditor->GetSelectedActors();
	if (!Selection)
	{
		return;
	}
	TArray<AActor*> Actors;
	Selection->GetSelectedObjects<AActor>(Actors);
	if (Actors.Num() == 0)
	{
		return;
	}
	const FString NewPrompt = NewText.ToString();
	const FScopedTransaction Transaction(LOCTEXT("SetAnnotationPrompt", "Set Annotation Prompt"));
	int32 Changed = 0;
	for (AActor* Actor : Actors)
	{
		if (!Actor)
		{
			continue;
		}
		if (UUnrealCanvasSpatialAnnotationComponent* AnnotationComponent = Actor->FindComponentByClass<UUnrealCanvasSpatialAnnotationComponent>())
		{
			// Editing scratch work must not dirty the level any more than creating it did.
			const bool bPersist = !UnrealCanvasSpatialAnnotation::IsAnnotationTransient(AnnotationComponent);
			Actor->Modify(/*bAlwaysMarkDirty*/ bPersist);
			AnnotationComponent->Modify(/*bAlwaysMarkDirty*/ bPersist);
			AnnotationComponent->Prompt = NewPrompt;
			if (!NewPrompt.IsEmpty())
			{
				AnnotationComponent->bShowLabel = true;
			}
			if (bPersist)
			{
				Actor->MarkPackageDirty();
			}
			++Changed;
		}
		else if (!NewPrompt.IsEmpty())
		{
			if (UnrealCanvasSpatialAnnotation::AnnotateExistingActor(Actor, NewPrompt, ActiveGroupColor(), /*bShowLabel*/ true))
			{
				++Changed;
			}
		}
	}
	if (Changed > 0)
	{
		GEditor->NoteSelectionChange();
	}
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnTagSelectedClicked()
{
	TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
	if (!Viewport.IsValid())
	{
		return FReply::Handled();
	}
	if (UWorld* World = Viewport->GetLevelViewportClient().GetWorld())
	{
		UnrealCanvasSpatialAnnotation::TagSelectedActors(World);
	}
	return FReply::Handled();
}

FReply SUnrealCanvasSpatialAnnotationPanel::OnPersistClicked()
{
	TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
	if (!Viewport.IsValid())
	{
		return FReply::Handled();
	}
	if (UWorld* World = Viewport->GetLevelViewportClient().GetWorld())
	{
		UnrealCanvasSpatialAnnotation::PersistAnnotations(World);
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
