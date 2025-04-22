// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SDropTarget.h"

#include "SMediaViewer.h"

namespace UE::MediaViewer::Private
{

class FMediaViewerLibraryItemDragDropOperation;
struct FMediaViewerDelegates;

class SMediaViewerDropTarget : public SDropTarget
{
	SLATE_DECLARE_WIDGET(SMediaViewerDropTarget, SDropTarget)

	SLATE_BEGIN_ARGS(SMediaViewerDropTarget)
		: _Position(EMediaImageViewerPosition::First)
		{}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_ARGUMENT(EMediaImageViewerPosition, Position)
	SLATE_END_ARGS()

public:
	void Construct(const FArguments& InArgs, const TSharedRef<FMediaViewerDelegates>& InDelegates);

	//~ Begin SWidget
	virtual void OnDragLeave(const FDragDropEvent& InDragDropEvent) override;
	//~ End SWidget

protected:
	static TArray<FAssetData> GetAssetsWithImageViewer(TConstArrayView<FAssetData> InAssets);

	TSharedPtr<FMediaViewerDelegates> Delegates;
	EMediaImageViewerPosition Position;

	EVisibility GetDragDescriptionVisibility() const;

	FReply OnDropped(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent);

	void HandleDroppedMediaViewerOp(const FMediaViewerLibraryItemDragDropOperation& InMediaViewerOp);

	void HandleDroppedAssets(const TArrayView<FAssetData> InDroppedAssets);
	
	void HandleDroppeFileOp(const FExternalDragOperation& InFileDragDropOp);

	//~ Begin SDropTarget
	virtual bool OnAllowDrop(TSharedPtr<FDragDropOperation> InDragDropOperation) const override;
	virtual bool OnIsRecognized(TSharedPtr<FDragDropOperation> InDragDropOperation) const override;
	//~ End SDropTarget
};

} // UE::MediaViewer::Private
