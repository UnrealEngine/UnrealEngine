// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Delegates/IDelegateInstance.h"
#include "IPropertyTypeCustomization.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Views/SListView.h"

class IDetailLayoutBuilder;
class IPropertyHandle;
struct FDataflowToolNodeSnapshot;
struct FDataflowToolNodeSnapshotSet;

class FDataflowToolNodeSnapshotCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	/**
	 * Reusable single-row widget for one FDataflowToolNodeSnapshot.
	 *
	 * @param Snapshot      Snapshot to render. Must remain valid for the lifetime of the returned widget.
	 * @param IsEditable    Reports whether the widget can be edited. Drives Slate IsEnabled on the row.
	 * @param OnPreChange   Called before any user-initiated edit (typically Modify() on the owning object).
	 * @param OnPostChange  Called after any user-initiated edit (typically MarkPackageDirty() / Invalidate()).
	 */
	static TSharedRef<SWidget> BuildWidget(
		FDataflowToolNodeSnapshot* Snapshot,
		TFunction<bool()>          IsEditable,
		TFunction<void()>          OnPreChange,
		TFunction<void()>          OnPostChange);

	virtual void CustomizeHeader(
		TSharedRef<IPropertyHandle> PropertyHandle,
		FDetailWidgetRow& HeaderRow,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual void CustomizeChildren(
		TSharedRef<IPropertyHandle> PropertyHandle,
		IDetailChildrenBuilder& ChildBuilder,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override
	{
	}
};

/**
 * Shared list-view widget builder for FDataflowToolNodeSnapshotSet.
 *
 * The builder is data-source agnostic: it takes lambdas for set access, editability, and change notification,
 * so it can render a node-owned set (driven by an outer details view's read-only state) or an asset-side override set 
 * (which stays editable independently of the outer view).
 *
 * Subscribes to FDataflowToolNodeSnapshotSet::OnSnapshotSetChanged so external mutations are reflected without an explicit RequestForceRefresh.
 */
class FDataflowSnapshotSetListViewBuilder
{
public:
	using FGetSnapshotSet = TFunction<FDataflowToolNodeSnapshotSet*()>;
	using FIsEditable     = TFunction<bool()>;
	using FNotifyChange   = TFunction<void()>;
	using FIsOwnerAlive   = TFunction<bool()>;

	~FDataflowSnapshotSetListViewBuilder();

	/**
	 * InIsOwnerAlive gates the change-notification callback. Wraps the caller's own TWeakPtr<Owner>::IsValid so the builder stays owner-type agnostic.
	 *
	 * InOnActiveSnapshotChanged fires only for edits that change which snapshot the node resolves to (activate, delete) - not for display-only edits such as rename or lock.
	 * Owners use it for work that must not happen on every keystroke, such as relaunching a tool bound to this node.
	 *
	 * The builder must be destroyed no later than its owner: the callback checks owner liveness, not builder liveness, and would UAF if the builder were reset while the owner outlived it.
	 */
	void Initialize(
		FIsOwnerAlive    InIsOwnerAlive,
		FGetSnapshotSet  InGetSnapshotSet,
		FIsEditable      InIsEditable,
		FNotifyChange    InOnPreChange,
		FNotifyChange    InOnPostChange,
		FNotifyChange    InOnActiveSnapshotChanged);

	/** Detach the change-notification subscription. Call this BEFORE mutating storage that may destroy the currently-subscribed FDataflowToolNodeSnapshotSet (e.g. removing the property bag entry that holds it).
	 * After the mutation, Initialize()/SubscribeIfNeeded() will
	 *  re-attach to whatever the data source now returns.
	 */
	void Unsubscribe();

	TSharedRef<SWidget> BuildListViewWidget();
	FText GetHeaderText() const;

private:
	/** Non-owning wrapper around a snapshot stored in the rendered set. SListView requires a TSharedPtr item type. */
	struct FSnapshotEntry
	{
		FDataflowToolNodeSnapshot* Snapshot = nullptr;
		explicit FSnapshotEntry(FDataflowToolNodeSnapshot* InSnapshot) : Snapshot(InSnapshot) {}
	};
	using FSnapshotItem = TSharedPtr<FSnapshotEntry>;

	FGetSnapshotSet GetSnapshotSetFn;
	FIsEditable     IsEditableFn;
	FNotifyChange   OnPreChangeFn;
	FNotifyChange   OnPostChangeFn;
	FNotifyChange   OnActiveSnapshotChangedFn;
	FIsOwnerAlive   IsOwnerAliveFn;

	TArray<FSnapshotItem>                ListItems;
	TSharedPtr<SListView<FSnapshotItem>> ListView;
	FSnapshotItem                        SelectedItem;

	/** Compare-only. Never dereferenced — the set may have been destroyed (bag entry removed,
	 *  TMap rehashed). Used to detect whether the resolver still points at the same set. */
	FDataflowToolNodeSnapshotSet* SubscribedSet = nullptr;
	FDelegateHandle               SubscriptionHandle;

	void  SubscribeIfNeeded();
	void  OnExternalSetChanged(FDataflowToolNodeSnapshotSet& Set);

	bool  IsEditable() const;
	void  NotifyActiveSnapshotChanged();
	TSharedPtr<SWidget> OnContextMenuOpening();
	void  RefreshView();
	void  RefreshListItems();
	int32 GetSnapshotIndex(FSnapshotItem Item) const;
	bool  IsActiveSnapshot(FSnapshotItem Item) const;
	TSharedRef<ITableRow> OnGenerateRow(FSnapshotItem Item, const TSharedRef<STableViewBase>& OwnerTable);
	void  OnSelectionChanged(FSnapshotItem Item, ESelectInfo::Type SelectInfo);
};

class FDataflowToolNodeSnapshotSetCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(
		TSharedRef<IPropertyHandle> PropertyHandle,
		FDetailWidgetRow& HeaderRow,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual void CustomizeChildren(
		TSharedRef<IPropertyHandle> PropertyHandle,
		IDetailChildrenBuilder& ChildBuilder,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;

private:
	FDataflowSnapshotSetListViewBuilder Builder;
};

#endif // WITH_EDITOR
