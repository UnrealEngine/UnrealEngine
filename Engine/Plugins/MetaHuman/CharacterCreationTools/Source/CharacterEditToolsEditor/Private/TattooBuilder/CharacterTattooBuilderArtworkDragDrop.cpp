// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderArtworkDragDrop.h"

#include "Engine/Texture2D.h"
#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif
#include "Styling/AppStyle.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SWindow.h"

namespace UE::CharacterEditToolsEditor::Tattoo
{

namespace DragDropPrivate
{
	static constexpr float DecoratorSize = 64.f;

	static FVector2f GetArtworkSize(const UTexture2D& InArtwork)
	{
#if WITH_EDITORONLY_DATA
		const FTextureSource& Source = InArtwork.GetPartial<FTextureBuildData>().Source;
		if (Source.IsValid() && Source.GetSizeX() > 0 && Source.GetSizeY() > 0)
		{
			return FVector2f(Source.GetSizeX(), Source.GetSizeY());
		}
#endif
		const int32 SizeX = InArtwork.GetSizeX();
		const int32 SizeY = InArtwork.GetSizeY();
		return SizeX > 0 && SizeY > 0 ? FVector2f(SizeX, SizeY) : FVector2f(1.f, 1.f);
	}

	/** Accept the drop only when the select button is released with no modifier held. */
	static bool IsPlainSelectRelease(const FCharacterTattooBuilderViewModel& InViewModel, const FPointerEvent& InEvent)
	{
		const FKey& SelectButton = InViewModel.GetInputSettings().SelectButton;
		return InEvent.GetEffectingButton() == SelectButton && !InEvent.IsShiftDown() && !InEvent.IsControlDown() && !InEvent.IsAltDown() && !InEvent.IsCommandDown();
	}
}

TSharedRef<FArtworkDragDropOp> FArtworkDragDropOp::New(TNotNull<UTexture2D*> InArtwork, FName InPresetId,
	const TSharedRef<FCharacterTattooBuilderViewModel>& InViewModel)
{
	TSharedRef<FArtworkDragDropOp> Operation = MakeShared<FArtworkDragDropOp>();
	Operation->Artwork.Reset(InArtwork);
	Operation->PresetId = InPresetId;
	Operation->ViewModel = InViewModel;
	Operation->Brush.SetResourceObject(InArtwork);
	Operation->Brush.DrawAs = ESlateBrushDrawType::Image;
	// The brush keeps the artwork's aspect inside the 64 x 64 decorator (the scale box fits it).
	const FVector2f TextureSize = DragDropPrivate::GetArtworkSize(*InArtwork);
	const float Fit = DragDropPrivate::DecoratorSize / FMath::Max(TextureSize.X, TextureSize.Y);
	Operation->Brush.ImageSize = TextureSize * Fit;
	Operation->Construct();
	return Operation;
}

bool FArtworkDragDropOp::AffectedByPointerEvent(const FPointerEvent& PointerEvent)
{
	const TSharedPtr<FCharacterTattooBuilderViewModel> Pinned = ViewModel.Pin();
	if (!Pinned.IsValid())
	{
		// Without the view-model there is no select-button configuration to consult; let release end the drag.
		return true;
	}
	const FKey& SelectButton = Pinned->GetInputSettings().SelectButton;
	const FKey EffectingButton = PointerEvent.GetEffectingButton();
	// Ignore another button's release while the select button still owns this drag.
	return !SelectButton.IsValid() || !EffectingButton.IsValid() || EffectingButton == SelectButton
		|| !PointerEvent.GetPressedButtons().Contains(SelectButton);
}

TNotNull<UTexture2D*> FArtworkDragDropOp::GetArtwork() const
{
	return Artwork.Get();
}

FName FArtworkDragDropOp::GetPresetId() const
{
	return PresetId;
}

TSharedPtr<FCharacterTattooBuilderViewModel> FArtworkDragDropOp::GetViewModel() const
{
	return ViewModel.Pin();
}

TSharedPtr<SWidget> FArtworkDragDropOp::GetDefaultDecorator() const
{
	using namespace DragDropPrivate;
	return SNew(SBox)
		.WidthOverride(DecoratorSize)
		.HeightOverride(DecoratorSize)
		[
			SNew(SBorder)
			.Padding(2.f)
			.BorderImage(FAppStyle::GetBrush(TEXT("Checkerboard")))
			[
				SNew(SScaleBox)
				.Stretch(EStretch::ScaleToFit)
				[
					SNew(SImage).Image(&Brush)
				]
			]
		];
}

void FArtworkDragDropOp::OnDragged(const FDragDropEvent& DragDropEvent)
{
	FDragDropOperation::OnDragged(DragDropEvent);

	// Viewport hover feedback (the canvas handles its own hover in DragOver; the handler only hits skin in the viewport).
	const TSharedPtr<FCharacterTattooBuilderViewModel> Pinned = ViewModel.Pin();
	if (!Pinned.IsValid() || !Pinned->GetViewportDropHandler())
	{
		return;
	}
	// Slate calls OnDragged after the widgets' DragOver, so a miss must not undo the canvas's cursor: only the GrabHand set here over skin
	// is cleared, and only while the decorator shows (the canvas hides it over the atlas and sets its own cursor elsewhere).
	const bool bOverSkin = Pinned->GetViewportDropHandler()(FVector2D(DragDropEvent.GetScreenSpacePosition()), Artwork.Get(), PresetId, /*bInCommit*/ false);
	if (bOverSkin)
	{
		SetCursorOverride(EMouseCursor::GrabHand);
	}
	else if (MouseCursorOverride.IsSet() && MouseCursorOverride.GetValue() == EMouseCursor::GrabHand
		&& (!CursorDecoratorWindow.IsValid() || CursorDecoratorWindow->GetVisibility().IsVisible()))
	{
		SetCursorOverride(TOptional<EMouseCursor::Type>());
	}
}

void FArtworkDragDropOp::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	// Not taken by a widget (the canvas takes canvas drops): a plain select-button release over the body places a stamp.
	const TSharedPtr<FCharacterTattooBuilderViewModel> Pinned = ViewModel.Pin();
	if (!bDropWasHandled && Pinned.IsValid() && Pinned->GetViewportDropHandler()
		&& DragDropPrivate::IsPlainSelectRelease(*Pinned, MouseEvent))
	{
		Pinned->GetViewportDropHandler()(FVector2D(MouseEvent.GetScreenSpacePosition()), Artwork.Get(), PresetId, /*bInCommit*/ true);
	}
	FDragDropOperation::OnDrop(bDropWasHandled, MouseEvent);
}

} // namespace UE::CharacterEditToolsEditor::Tattoo
