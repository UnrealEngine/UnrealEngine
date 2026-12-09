// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorBrowsingMode.h"
#include "TedsOutlinerImpl.h"

struct FTypedElementUObjectColumn;
struct FTEDSActorOutlinerTreeItem;

struct FTEDSActorOutlinerModeParams : UE::Editor::Outliner::FTedsOutlinerParams
{
	explicit FTEDSActorOutlinerModeParams(SSceneOutliner* InSceneOutliner)
		: UE::Editor::Outliner::FTedsOutlinerParams(InSceneOutliner)
	{}
};

/* A hybrid hierarchy that keeps compatibility with existing FActorBrowsingMode features, but support TEDS driven data
 * for items that have it.
 * Inherits from ISceneOutlinerMode - which contains all actions that depend on the type of item you are viewing in the Outliner
 */
class FTEDSActorOutlinerMode : public FActorBrowsingMode
{
public:
	explicit FTEDSActorOutlinerMode(const FTEDSActorOutlinerModeParams& InParams);
	virtual ~FTEDSActorOutlinerMode() override;

	/** Rebuild all mode data */
	virtual void Rebuild() override;
	virtual TSharedPtr<FDragDropOperation> CreateDragDropOperation(const FPointerEvent& MouseEvent, const TArray<FSceneOutlinerTreeItemPtr>& InTreeItems) const override;
	virtual bool ParseDragDrop(FSceneOutlinerDragDropPayload& OutPayload, const FDragDropOperation& Operation) const override;
	virtual FSceneOutlinerDragValidationInfo ValidateDrop(const ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload) const override;
	virtual void OnDrop(ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload, const FSceneOutlinerDragValidationInfo& ValidationInfo) const override;
	virtual int32 GetTypeSortPriority(const ISceneOutlinerTreeItem& Item) const override;
	virtual bool CanRenameItem(const ISceneOutlinerTreeItem& Item) const override;
	virtual bool CanExecuteRename() override;
	virtual void Tick() override;
	
	/** Called by engine when edit paste actors ends */
	virtual void OnEditPasteActorsEnd() override;

	/** Called by engine when duplicate actors ends */
	virtual void OnDuplicateActorsEnd() override;
	
	virtual bool IsActorDisplayable(const AActor* InActor) const override;

	// Get an actor (or proxy actor) from the row handle
	// TODO: This moves a lot of the proxy dependencies to this one function to make it easier to remove in the future
	static AActor* GetActorFromRowHandle(const UE::Editor::DataStorage::ICoreProvider* Storage, TWeakObjectPtr<UWorld> RepresentingWorld, 
		UE::Editor::DataStorage::RowHandle InRowHandle);

	// Alternative to GetActorFromRowHandle that uses a query context so it can be called from query callbacks
	static AActor* GetActorFromContext(const UE::Editor::DataStorage::IQueryContext& Context, UE::Editor::DataStorage::RowHandle Row, 
		const FTypedElementUObjectColumn& ObjectColumn, TWeakObjectPtr<UWorld> RepresentingWorld);
protected:

	bool CanRenameItem_Internal(const ISceneOutlinerTreeItem& Item) const;

	// FActorModeInteractive
	virtual void OnActorLabelChanged(AActor* ChangedActor) override;
	// FActorModeInteractive end
	virtual TUniquePtr<ISceneOutlinerHierarchy> CreateHierarchy() override;

	// Function to validate if the current drag/drop op is valid when it comes to the actor bridge component
	bool ValidateActorBridgeDragDrop(const ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload, FText& OutErrorMsg) const;

	// Called when the selection in TedsOutlinerImpl changes
	void OnTedsSelectionChanged(ESelectInfo::Type SelectionType);

	// Called when actors are attached to a parent actor via drag and drop
	virtual void OnActorsAttached(AActor* ParentActor, TArray<TWeakObjectPtr<AActor>> ChildActors) const override;
	
	void                             OnExternalDrop(const ISceneOutlinerTreeItem& DropTarget, const FDragDropOperation& Operation) const;	
	FSceneOutlinerDragValidationInfo ValidateExternalDrop(const ISceneOutlinerTreeItem& DropTarget, const FDragDropOperation& Operation) const;
protected:

	TSharedPtr<UE::Editor::Outliner::FTedsOutlinerImpl> TedsOutlinerImpl;

	UE::Editor::DataStorage::QueryHandle LabelUpdateQuery;
};
