// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Framework/SlateDelegates.h"
#include "UnrealCanvasSpatialAnnotationTypes.h"

class SLevelViewport;

class SUnrealCanvasSpatialAnnotationPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SUnrealCanvasSpatialAnnotationPanel) {}
		SLATE_ARGUMENT(TWeakPtr<SLevelViewport>, Viewport)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FReply OnPlaceClicked();
	FReply OnAnnotateSelectedClicked();
	FReply OnTagSelectedClicked();
	FReply OnPersistClicked();

	FText GetSelectedPromptText() const;
	FText GetSelectedPromptHint() const;
	bool  IsSelectedPromptEditable() const;
	void  OnSelectedPromptCommitted(const FText& NewText, ETextCommit::Type CommitType);
	FReply OnToggleLabelsClicked();
	FReply OnRemoveSelectedClicked();
	FReply OnClearAllClicked();
	FReply OnToggleShowInViewportClicked();

	/** Icon-only button; the tooltip is the only thing naming the action, so pass a real one. */
	TSharedRef<SWidget> MakeIconButton(
		TAttribute<const struct FSlateBrush*> Icon, TAttribute<FText> Tooltip, FOnClicked OnClicked,
		TAttribute<EVisibility> Visibility = EVisibility::Visible);

	EVisibility GetPersistVisibility() const;

	FText GetActiveShapeText() const;
	TSharedRef<SWidget> MakeShapeMenu();

	const struct FSlateBrush* GetLabelsIcon() const;
	const struct FSlateBrush* GetShowInViewportIcon() const;
	FText  GetLabelsTooltip() const;
	FText  GetShowInViewportTooltip() const;

	TWeakPtr<SLevelViewport> WeakViewport;

	EUnrealCanvasAnnotationShape ActivePlacementShape = EUnrealCanvasAnnotationShape::Cube;
};
