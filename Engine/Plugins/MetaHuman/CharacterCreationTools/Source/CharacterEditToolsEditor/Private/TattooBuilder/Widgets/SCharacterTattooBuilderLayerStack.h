// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FCharacterTattooBuilderViewModel;
class FUICommandList;
class ITableRow;
class SExpandableArea;
class STableViewBase;
class UCharacterEditTattooBuilderTool;
enum class EItemDropZone;
enum class ECharacterTattooBuilderLayerKind : uint8;
struct FSlateBrush;
struct FConstStructView;

/**
 * The layer stack: rows top → bottom (the reverse of the state order), each
 * with a drag handle, thumbnail, inline-editable name + kind, ratio lock, opacity slider + % box, visibility and delete.
 * Header: count, show/hide all, delete all, and the layer-issue status line. Footer: up, down, duplicate, delete. Selection
 * follows the model both ways. A row whose layer is kept but not rendered on the current body (GetLayerIssue) shows a
 * warning icon with the reason as its tooltip. The kind column reads "<Surface> UV" or "Surface stamp" and is a drop-down
 * that converts the layer to the other kind (ConvertLayer); the ratio link and the transform commands (W/S/A/D, MapTransformCommands)
 * apply to both kinds.
 */
class SCharacterTattooBuilderLayerStack : public SCompoundWidget
{
public:
	using FItem = TSharedPtr<FGuid>;

	SLATE_BEGIN_ARGS(SCharacterTattooBuilderLayerStack) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UCharacterEditTattooBuilderTool>, Model)
		SLATE_ARGUMENT(TSharedPtr<FCharacterTattooBuilderViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SCharacterTattooBuilderLayerStack() override;

	/** Rebuilds the rows from the model's working state and mirrors the model selection into the list. */
	void Refresh();

	/** Row Ids in display order (top of the stack first). */
	TArray<FGuid> GetRowIds() const;
	/** Ids selected in the list. */
	TArray<FGuid> GetListSelection() const;
	/** The collapsible section that holds the header, the list and the footer. */
	TSharedPtr<SExpandableArea> GetExpandableArea() const;
	/** The list widget (tests drive its selection like a click). */
	TSharedPtr<SListView<FItem>> GetListView() const;
	/** The row warning of InLayer (the model's layer issue text); empty when the layer renders. */
	FText GetRowWarning(const FGuid& InLayer) const;
	/** The kind column of InLayer: "<Surface> UV" or "Surface stamp". */
	FText GetKindText(const FGuid& InLayer) const;
	/** The kind column tooltip: the stamp's anchor surface; empty for UV layers. */
	FText GetKindTip(const FGuid& InLayer) const;
	/** The row thumbnail of InLayer, resolved from the model's current artwork on every call (rows keep no stale texture). */
	const FSlateBrush* GetThumbnail(const FGuid& InLayer) const;

	// Operations the rows, header and footer run (public so tests drive exactly what the widgets do).
	/** Drop InDragged onto the row of InTarget: above or below it in the list (= on top of / under it in the stack). */
	bool DropLayer(const FGuid& InDragged, const FGuid& InTarget, EItemDropZone InZone);
	/** +1 = one step up the list (towards the top of the stack). */
	bool MoveLayerBy(const FGuid& InLayer, int32 InSteps);
	bool RenameLayer(const FGuid& InLayer, const FString& InName);
	bool ToggleVisibility(const FGuid& InLayer);
	bool ToggleAspectLock(const FGuid& InLayer);
	/** Converts InLayer to InKind in place (the kind drop-down); no-op when it already has that kind. */
	bool ConvertLayer(const FGuid& InLayer, ECharacterTattooBuilderLayerKind InKind);
	bool RemoveLayer(const FGuid& InLayer);
	bool DuplicateLayer(const FGuid& InLayer);
	bool SelectLayer(const FGuid& InLayer);
	/** All hidden → show all, else hide all; one BeginEdit batch (one undo entry). */
	void ToggleAllVisibility();
	/** Removes every layer in one batch. */
	void RemoveAllLayers();

	UCharacterEditTattooBuilderTool* GetModel() const;
	const TSharedPtr<FCharacterTattooBuilderViewModel>& GetViewModel() const;

	//~Begin SWidget interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	//~End SWidget interface

private:
	TSharedRef<ITableRow> MakeRow(FItem InItem, const TSharedRef<STableViewBase>& InOwner);
	void HandleListSelectionChanged(FItem InItem, ESelectInfo::Type InSelectInfo);
	void HandleModelChanged(FConstStructView Payload);
	void HandleModelSelectionChanged(const FGuid& InLayer, FName InSurface);
	void SyncListSelection();
	bool Report(bool bInSucceeded, const FText& InError) const;

	TWeakObjectPtr<UCharacterEditTattooBuilderTool> Model;
	TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
	TSharedPtr<SExpandableArea> ExpandableArea;
	TSharedPtr<SListView<FItem>> ListView;
	/** Layer commands (FCharacterTattooBuilderCommands) while the stack has focus. */
	TSharedPtr<FUICommandList> CommandList;
	TArray<FItem> Items;
	/** Row thumbnails by layer (shared refs: rows keep pointers across map growth). Pruned on Refresh. */
	mutable TMap<FGuid, TSharedRef<FSlateBrush>> Thumbnails;
	FDelegateHandle ModelChangedHandle;
	FDelegateHandle SelectionChangedHandle;
	bool bDirty = true;
	bool bSyncingSelection = false;
};
