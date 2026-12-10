// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Effect.h"
#include "WritableSignal.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxDefs.h"
#include "Widgets/SCompoundWidget.h"
#include "TedsFeatureOrchestrator.h"
#include "TedsFeatureOrchestratorSpaceModel.h"
#include "TedsFeatureContextStore.h"
#include "UObject/StrongObjectPtr.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "UObject/Object.h"
#include "FeatureOrchestratorPane.generated.h"

class FMenuBuilder;
class FMultiBox;
class SDockTab;
class UToolMenu;

namespace UE::Editor::DataStorage::FeatureOrchestrator
{
	class FFeatureOrchestratorTabLayout;
	struct FMenuHoist;
	class SFeatureOrchestratorPane;
}

USTRUCT()
struct FFeatureOrchestratorPanelConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

	FFeatureOrchestratorPanelConstructor();
	virtual ~FFeatureOrchestratorPanelConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments
	) override;
};

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/**
 * An Orchestrator View: the features available for a target, laid out by the Feature Space the user picked.
 *
 * The spaces are kept by its space model (FFeatureSpaceModel), which the pane shows in its tabs: it restores the layout
 * the model computes whenever that changes, and hands the model the user's rearrangements. Space pickers and menus read
 * the model and change it directly.
 *
 * The pane is a scope of its own in the Editor Scope Tree, under the scope it is built in. What hosts it is read from
 * there: FFeatureOrchestratorHostScope gives the document tab it is shown in, and features read what else their host
 * published through GetScopeRow().
 *
 * Every pane of a document tab sets its menu bar on the same tab manager, the one FGlobalTabmanager takes the document
 * tab's menu from. The pane visible claims it, and with it has the windows of its floated tabs shown. The panes' own tab
 * managers (FFeatureOrchestratorTabManager) aren't known to FGlobalTabmanager.
 */
class SFeatureOrchestratorPane : public SCompoundWidget
	, public IFeatureContext
{
public:
	SLATE_BEGIN_ARGS(SFeatureOrchestratorPane)
		: _DataStorage(nullptr)
		, _AllFeaturesQuery(InvalidQueryHandle)
		, _TargetRow(InvalidRowHandle)
		, _WidgetRow(InvalidRowHandle)
	{}
		SLATE_ARGUMENT(ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(QueryHandle, AllFeaturesQuery)
		SLATE_ARGUMENT(RowHandle, TargetRow)
		SLATE_ARGUMENT(RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual ~SFeatureOrchestratorPane() override;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** Fills the Window menu's section of its own: the spaces. Called by the menu's dynamic section. */
	void PopulateWindowMenu(UToolMenu* Menu);

	// IFeatureContext Interface
	virtual ICoreProvider* GetStorage() const override { return DataStorage; }
	virtual RowHandle GetContextRow() const override { return WidgetRow; }
	virtual RowHandle GetTargetRow() const override { return TargetRow; }
	virtual RowHandle GetScopeRow() const override { return ScopeRow; }
	virtual void AddContextObject(UObject* InObject) override;
	virtual bool RemoveContextObject(UObject* InObject) override;
	virtual void RegisterTab(FTabRegistration Registration) override;
	virtual void UnregisterTab(FName TabId) override;
	virtual void OpenTab(FName TabId) override;
	virtual void CloseTab(FName TabId) override;
	virtual bool IsTabOpen(FName TabId) const override;
	virtual void RegisterFeatureSpace(FFeatureSpaceDefinition Definition) override;
	virtual void UnregisterFeatureSpace(FName SpaceId, EFeatureSpaceLocation Location = EFeatureSpaceLocation::BuiltIn) override;
	virtual void RegisterMenuContribution(FMenuContribution Contribution) override;
	virtual void UnregisterMenuContribution(FName ContributionId) override;
	// ~IFeatureContext Interface

protected:
	// IFeatureContext Interface
	virtual IContextSignalRegistry& GetSignalRegistry() const override;
	// ~IFeatureContext Interface

private:
	void CreateFeatureInstances(QueryHandle AllFeaturesQuery);
	void IntegrateFeatureFactories();
	void OnEffectDirtied(TWeakPtr<Signals::FEffect> WeakEffect);

	/** Takes the features away again, so they undo what they did to the pane, which is going. */
	void RemoveAllAvailability();

	/** Applies the features' changes made since the last flush: the space, then the tabs opened. */
	void Flush();

	// Feature Spaces

	/** Restores the layout the space model wants, unless it is the one the tabs have. */
	void ApplySpaceLayout(const TSharedPtr<FTabManager::FLayout>& Layout);

	/** What tells one applied layout from another: the layout, and the tabs registered, which a restore places. */
	FString MakeLayoutKey(const FTabManager::FLayout& Layout) const;

	/** The user rearranged the tabs: the space model keeps it as their arrangement of the active space. */
	void HandleLayoutChanged();
	void HandleRegisteredTabsChanged();

	TSharedRef<SWidget> MakeWindowMenu();

	/** Makes this pane's spaces and menus the ones its host shows: called when it becomes the pane its document tab shows. */
	void ShowSpacesInHost();

	// Menu bar
	void ClaimMenuBar();
	void BuildMenuBar();
	bool IsMenuBarClaimant() const;

	/**
	 * Shows the menu bar on the hoist's tab manager and makes it the one every pane of the document tab shows, on its own
	 * tab manager too. Null clears it.
	 */
	static void SetHoistMenuBar(FMenuHoist& Hoist, const TSharedPtr<FMultiBox>& MultiBox, const TSharedPtr<SWidget>& Widget);

public:
	/** The context the pane's menus are generated with: the pane, its contributions and the menu bar's name. */
	FToolMenuContext MakeMenuContext() const;

	/** The pane's Window menu entry, which lists its tabs and spaces. */
	FToolMenuEntry MakeWindowMenuEntry() const;

private:


	ICoreProvider* DataStorage = nullptr;
	RowHandle TargetRow = InvalidRowHandle;
	RowHandle WidgetRow = InvalidRowHandle;

	/**
	 * Whether the pane removes its widget row when it goes, in place of the TEDS widget container that would have removed
	 * it first. Set when the row was going to be removed with the widget.
	 */
	bool bOwnsWidgetRow = false;

	/** This pane's scope in the Editor Scope Tree. Removed with the pane. */
	RowHandle ScopeRow = InvalidRowHandle;

	TMap<UE::Editor::DataStorage::RowHandle, Signals::FEffect::FPtr> FeatureFactoryEffects;
	TArray<Signals::FEffect::FPtr> DirtyEffects;

	/** Owns the context objects and the signals derived from them. */
	TStrongObjectPtr<UTedsFeatureContextStore> ContextStore;

	/** The layout the features' tabs are spawned into, which is this pane's content. */
	TSharedPtr<FFeatureOrchestratorTabLayout> TabLayout;

	/** The tabs the features registered, which the space model reads. Kept from the tab layout's changes. */
	Signals::TWritableSignal<TSet<FName>>::FPtr RegisteredTabIds = MakeShared<Signals::TWritableSignal<TSet<FName>>>();

	/** The spaces of this pane: the only place they are kept. */
	TSharedPtr<FFeatureSpaceModel> SpaceModel;

	/** Restores the space model's layout to apply. Run in Flush when the layout, or anything it is computed from, changed. */
	Signals::FEffect::FPtr ApplySpaceLayoutEffect;

	/** The key of the layout the tabs have, from MakeLayoutKey. */
	FString AppliedLayoutKey;

	/** What the features contribute to the pane's menus and its host's toolbars. */
	TSharedRef<FFeatureMenuModel> MenuModel = MakeShared<FFeatureMenuModel>();

	/** The revision of the menu model the menu bar was generated from; unset until it is. */
	TOptional<uint64> BuiltMenuBarRevision;

	/** The ToolMenus menu bar the pane's menus are generated as, from its host. */
	FName MenuBarName;

	/** Adds the host's objects to the context of the pane's menus, from its host. */
	TFunction<void(FToolMenuContext&)> HostAddMenuContext;

	/** Where the menu bar is shown: shared with the document tab's other panes. Null without a document tab. */
	TSharedPtr<FMenuHoist> MenuHoist;

	TWeakPtr<SDockTab> OwnerTab;

	/** The host's signal of the space model shown, from FFeatureOrchestratorHostScope, if it has one. Set while this is the pane shown. */
	Signals::TWritableSignal<TSharedPtr<FFeatureSpaceModel>>::FPtr HostShownSpaceModel;

	/** The host's signal of the menus it shows, from FFeatureOrchestratorHostScope. Null when it shows none. */
	Signals::TWritableSignal<TSharedPtr<FFeatureMenuModel>>::FPtr HostShownMenuModel;

	/** The host's signal of the target it shows, from FFeatureOrchestratorHostScope. Null when the pane drawn is the one shown. */
	Signals::TWritableSignal<RowHandle>::FPtr HostShownTarget;

	bool bTearingDown = false;
};

}
