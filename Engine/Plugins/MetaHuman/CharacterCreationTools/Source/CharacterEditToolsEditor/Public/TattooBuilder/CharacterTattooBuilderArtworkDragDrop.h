// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Input/DragAndDrop.h"
#include "Misc/NotNull.h"
#include "Styling/SlateBrush.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class FCharacterTattooBuilderViewModel;
class SWidget;
class UTexture2D;

namespace UE::CharacterEditToolsEditor::Tattoo
{

/** A library tile being dragged: UV canvas drop → UV layer; viewport drop → stamp (through the view-model's ViewportDropHandler). */
class FArtworkDragDropOp : public FDragDropOperation
{
public:
	// Qualified so the drag-drop type id stays unique across plugins.
	DRAG_DROP_OPERATOR_TYPE(UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp, FDragDropOperation)

	/** A started op for InArtwork (InPresetId = NAME_None for project textures) with a 64x64 decorator. */
	UE_API static TSharedRef<FArtworkDragDropOp> New(TNotNull<UTexture2D*> InArtwork, FName InPresetId, const TSharedRef<FCharacterTattooBuilderViewModel>& InViewModel);

	UE_API TNotNull<UTexture2D*> GetArtwork() const;
	UE_API FName GetPresetId() const;
	/** Null once the panel that started the drag is gone. */
	UE_API TSharedPtr<FCharacterTattooBuilderViewModel> GetViewModel() const;

	//~Begin FDragDropOperation interface
	UE_API virtual TSharedPtr<SWidget> GetDefaultDecorator() const override;
	UE_API virtual bool AffectedByPointerEvent(const FPointerEvent& PointerEvent) override;
	/** Outside the canvas: the view-model's ViewportDropHandler(Screen, Artwork, PresetId, false) for hover feedback (GrabHand over skin). */
	UE_API virtual void OnDragged(const FDragDropEvent& DragDropEvent) override;
	/** Not handled by a widget: ViewportDropHandler(Screen, Artwork, PresetId, true) places a stamp (select button released, no modifiers). */
	UE_API virtual void OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent) override;
	//~End FDragDropOperation interface

private:
	TStrongObjectPtr<UTexture2D> Artwork;
	FName PresetId;
	TWeakPtr<FCharacterTattooBuilderViewModel> ViewModel;
	FSlateBrush Brush;
};

} // namespace UE::CharacterEditToolsEditor::Tattoo

#undef UE_API
