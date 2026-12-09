// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/NameTypes.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STileView.h"

class FAssetThumbnail;
class FAssetThumbnailPool;
class FDeferredCleanupSlateBrush;
class UMetaHumanSkeletalMeshEditTool;
struct FSlateBrush;

struct FMetaHumanBodyTypeTileItem
{
	FName Name;
	FText DisplayName;
	FSoftObjectPath MeshPath;
	const FSlateBrush* Thumbnail = nullptr;

	/**
	 * Owns the asset-thumbnail used when no authored Thumbnail brush exists. SAssetThumbnail only holds a weak
	 * reference back to it, so the tile must keep it alive for as long as the row can be painted.
	 */
	TSharedPtr<FAssetThumbnail> AssetThumbnail;
};

class METAHUMANTECHEDITINTERACTIVETOOLS_API SMetaHumanBodyTypeToolWidget : public SCompoundWidget
{
public:
	SMetaHumanBodyTypeToolWidget();
	virtual ~SMetaHumanBodyTypeToolWidget() override;

	SLATE_BEGIN_ARGS(SMetaHumanBodyTypeToolWidget)
	{
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMetaHumanSkeletalMeshEditTool* InTool);

private:
	void RebuildItems();
	void HandleMeshTargetsChanged();
	void OnSelectionChanged(TSharedPtr<FMetaHumanBodyTypeTileItem> InItem, ESelectInfo::Type InSelectInfo);
	TSharedRef<ITableRow> GenerateTile(TSharedPtr<FMetaHumanBodyTypeTileItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable);
	TSharedRef<SWidget> MakeThumbnail(FMetaHumanBodyTypeTileItem& InOutItem) const;

	/** Entry count shown beside the panel title. */
	FText GetBodyCountText() const;

	/** The tile view and the empty-state message are mutually exclusive, driven by whether the catalog resolved. */
	EVisibility GetTileViewVisibility() const;
	EVisibility GetEmptyStateVisibility() const;

	TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> ToolWeak;
	FDelegateHandle MeshTargetsChangedHandle;
	TArray<TSharedPtr<FDeferredCleanupSlateBrush>> OwnedThumbnailBrushes;
	TSharedPtr<FAssetThumbnailPool> ThumbnailPool;
	TArray<TSharedPtr<FMetaHumanBodyTypeTileItem>> Items;
	TSharedPtr<STileView<TSharedPtr<FMetaHumanBodyTypeTileItem>>> TileView;
	bool bUpdatingSelection = false;
};
