// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "Widgets/MediaViewerDelegates.h"

class FUICommandList;
class SVerticalBox;
struct FMediaViewerLibraryItem;

namespace UE::MediaViewer
{
	class FMediaImageViewer;
	enum class EMediaImageViewerPosition : uint8;
}

namespace UE::MediaViewer::Private
{

class SMediaViewerLibrary;
class SMediaViewerLibraryPrivate;

class SMediaImageViewerOverlay : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SMediaImageViewerOverlay, SCompoundWidget)

	SLATE_BEGIN_ARGS(SMediaImageViewerOverlay)
		: _bCreateSplitDropTarget(false)
		{}
		SLATE_ARGUMENT(bool, bCreateSplitDropTarget)
	SLATE_END_ARGS()

public:
	SMediaImageViewerOverlay();

	virtual ~SMediaImageViewerOverlay() override = default;

	void Construct(const FArguments& InArgs, EMediaImageViewerPosition InPosition, const TSharedPtr<FMediaViewerDelegates>& InDelegates);

	TSharedPtr<FMediaImageViewer> GetImageViewer() const;

	const TSharedRef<FUICommandList>& GetCommandList() const;

	FIntPoint GetImageViewerPixelCoordinates() const;

	FVector2f GetImageViewerPixelCoordinates_Exact() const;

	bool IsCursorOverImageViewer() const;

	void UpdateMouse(const TOptional<FIntPoint>& InMousePosition);

	bool IsOverlayEnabled() const;
	void ToggleOverlay();

	void MultiplyScaleAroundCursor(float InMultipler);

	//~ Begin SWidget
	virtual FCursorReply OnCursorQuery(const FGeometry& InMyGeometry, const FPointerEvent& InCursorEvent) const override;
	virtual FReply OnKeyDown(const FGeometry& InMyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual bool SupportsKeyboardFocus() const override;
	//~ End SWidget

protected:
	EMediaImageViewerPosition Position;
	FMediaViewerDelegates::FGetImageViewer GetImageViewerDelegate;
	TSharedPtr<FMediaViewerLibraryItem> CachedItem;
	TSharedRef<FUICommandList> CommandList;
	FName DragButtonName;
	bool bDragging;
	bool bExternalDragging;
	FVector2D DragStartCursor;
	FVector DragStartOffset;
	FIntPoint LastCursorPosition;
	TSharedPtr<FMediaViewerDelegates> Delegates;
	TSharedPtr<SVerticalBox> Container;
	bool bOverlayEnabled;

	void BindCommands();

	TSharedRef<SWidget> CreateOverlay(bool bInCreateSplitDropTarget);

	TSharedRef<SWidget> CreateStatusBar(const TSharedPtr<FMediaViewerDelegates>& InDelegates);

	void OnDragButtonUp(FName InKeyName);
	void UpdateDragPosition();

	bool OnAssetDraggedOver(TArrayView<FAssetData> InAssetData, FText& OutError) const;
	void OnAssetsDropped(const FDragDropEvent& InDragDropEvent, TArrayView<FAssetData> InAssetData, EMediaImageViewerPosition InPosition);

	bool OnVerifyDrag(TSharedPtr<FDragDropOperation> InDragDropOp);
	FReply OnDrop(const FGeometry& InMyGeometry, const FDragDropEvent& InDragDropEvent);

	EVisibility GetDragDescriptionVisibility() const;

	FVector GetOffset() const;
	void Try_AddOffset(FVector InOffset);
	void AddOffset(const FVector& InOffset);
	void SetOffset(const FVector& InOffset);

	FRotator GetRotation() const;
	void Try_AddRotation(FRotator InRotation);
	void AddRotation(const FRotator& InRotation);
	void SetRotation(const FRotator& InRotation);

	float GetScale() const;
	void Try_SetScale(float InScale);
	void SetScale(float InScale);
	void MultiplyScale(float InMultiple);
	void ScaleToFit();

	bool CanResetTransform();
	void ResetTransform();
	void Try_ResetTransform();
	void Try_SetTransform(FVector InOffset, FRotator InRotation, float InScale);
	bool CanCopyTransform();
	void CopyTransform();

	uint8 GetMipLevel() const;
	void AdjustMipLevel(int8 InAdjustment);
	void SetMipLevel(uint8 InMipLevel);

	void CopyColor();

	bool CanAddToLibrary() const;
	void AddToLibrary();

	TSharedRef<SWidget> CreateMenu();
};

} // UE::MediaViewer::Private
