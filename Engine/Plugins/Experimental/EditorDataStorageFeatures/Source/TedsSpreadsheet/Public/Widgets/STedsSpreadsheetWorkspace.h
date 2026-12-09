// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "TedsPinnedPropertyColumns.h"
#include "TedsQueryStackInterfaces.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/STedsPropertySpreadsheetViewer.h"

#define UE_API TEDSSPREADSHEET_API

class FExtender;
class FMenuBuilder;
class FSpawnTabArgs;
class FTabManager;
class FUICommandList;
class IDetailsView;
class SBorder;
class SDockTab;
class SVerticalBox;
class SWidget;
class UPackage;
struct FPropertyAndParent;
struct FPropertyChangedEvent;

namespace UE::Editor::DataStorage
{
	class STedsPropertyColumnPanel;
	class STedsPropertySpreadsheetViewer;
	class STedsSearchBox;
	
	/**
	 * A spreadsheet with two side panels, a property tree for choosing which columns to show
	 * and a details panel for editing the current row selection.
	 */
	class STedsSpreadsheetWorkspace : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STedsSpreadsheetWorkspace)
			: _ListSelectionMode(ESelectionMode::Type::Multi)
		{
		}
		
		// Unique name of this spreadsheet
		SLATE_ARGUMENT(FName, SpreadsheetIdentifier)
		
		// Query stack that will supply the rows to be displayed
		SLATE_ARGUMENT(TSharedPtr<QueryStack::IRowNode>, QueryStack)
		
		// TEDS column types to always show, ahead of any pinned property columns
		SLATE_ARGUMENT(TArray<TWeakObjectPtr<const UScriptStruct>>, Columns)
		
		// The primary column, which the spreadsheet is sorted by initially
		SLATE_ARGUMENT(TWeakObjectPtr<const UScriptStruct>, PrimaryColumn)
		
		/** Per-column metadata for the cell widgets built from Columns */
		SLATE_ARGUMENT(TArray<TSharedPtr<FColumnMetaData>>, ColumnMetaData)
		
		/** How to get from a row to the objects whose properties can become columns */
		SLATE_EVENT(FTedsGetPropertySources, GetPropertySources)
		
		/** Whether one property of a source may be shown */
		SLATE_EVENT(FTedsIsPropertyVisible, IsPropertyVisible)
		
		/** Whether a row's property may be read/selected/copied (Read) or edited/pasted over (Write) */
		SLATE_EVENT(FTedsIsRowPropertyAccessible, CellAccessibilityDelegate)

		/** How to resolve a pinned cell's owning row and property, abstracting away its source's representation */
		SLATE_EVENT(FTedsResolveCellOwnerAndProperty, ResolveCellOwnerAndProperty)

		/**
		 * A tab manager for the workspace to lay its panels out in. When set, the two side panels become 
		 * dockable tabs, if unset, a fixed splitter is created instead.
		 */
		SLATE_ARGUMENT(TSharedPtr<FTabManager>, TabManager)
		
		/** Optional additions to the toolbar above the panels */
		SLATE_ARGUMENT(TSharedPtr<FExtender>, ToolbarExtender)
		
		// The row selection mode for the grid
		SLATE_ARGUMENT(ESelectionMode::Type, ListSelectionMode)
		
		// The message to show in place of the grid when the query stack provides no rows
		SLATE_ATTRIBUTE(FText, EmptyRowsMessage)
		
		// Hint text in the empty search box
		SLATE_ATTRIBUTE(FText, SearchHintText)

		SLATE_END_ARGS()

	public:
		// The tabs the workspace registers on the tab manager
		static UE_API const FName GridTabId;
		static UE_API const FName ColumnsTabId;
		static UE_API const FName DetailsTabId;

		UE_API void Construct(const FArguments& InArgs);
		UE_API virtual ~STedsSpreadsheetWorkspace() override;

		/** The pinned columns shared by the grid and the column panel */
		TSharedPtr<FTedsPinnedPropertyColumns> GetPinnedColumns() const { return PinnedColumns; }
		
		/** The tab manager the panels were laid out in */
		TSharedPtr<FTabManager> GetTabManager() const { return TabManager; }

		/**
		 * Refresh the details, column, and save-state panels once, next frame, however many times it's asked.
		 * Triggered by a selection change or the grid's underlying row set changing.
		 */
		UE_API void RequestSelectionRefresh();

		/**
		 * Same as RequestSelectionRefresh(), but also rebuilds the details stack's card slots rather than
		 * just refreshing their contents.
		 */
		UE_API void RequestForceRefresh();

		UE_API virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	private:
		/** Construct the search box above the grid, and the grid below it */
		TSharedRef<SWidget> ConstructGridPanel();
		
		/** Assemble the tab layout for the panels */
		TSharedRef<SWidget> ConstructTabLayout(const TSharedRef<FTabManager>& InTabManager, FName LayoutName);
		
		/** Assemble the panels as a fixed splitter */
		TSharedRef<SWidget> ConstructSplitterLayout();
		
		/** Construct the toolbar above the panels */
		TSharedRef<SWidget> ConstructToolbar(const TSharedPtr<FExtender>& ToolbarExtender);
		
		/** Whether one row matches what is in the search box */
		bool DoesRowMatchSearch(RowHandle Row) const;
		
		void HandleSearchTextChanged(const FText& InSearchText);
		
		FRowHandleArrayView GetUnfilteredRows() const;
		TArray<RowHandle> GetSelectedRows() const;
		
		/** Save the packages the spreadsheet's rows live in */
		void HandleSaveClicked();

		/** The Save command: commits a pending cell edit, then saves if anything is dirty */
		void HandleSaveCommand();
		
		/** Whether any of the rows' packages have unsaved changes */
		bool CanSave() const;
		
		/** Recompute EditedPackages from the current rows and their property sources */
		void RefreshEditedPackages();
		
		void RegisterTabSpawners();
		
		static TSharedRef<SDockTab> MakeTabWidget(const FText& Label, const TSharedRef<SWidget>& Content);
		TSharedRef<SDockTab> SpawnTab_Grid(const FSpawnTabArgs& Args);
		TSharedRef<SDockTab> SpawnTab_Columns(const FSpawnTabArgs& Args);
		TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& Args);
		
		void FillWindowMenu(FMenuBuilder& MenuBuilder);
		
		/** Repopulate the column panel from the selected rows */
		void RefreshColumnPanel(bool bForceRefresh = false);
		bool IsDetailsPropertyVisible(const FPropertyAndParent& PropertyAndParent, FName Token) const;
		bool IsDetailsPropertyReadOnly(const FPropertyAndParent& PropertyAndParent, FName Token) const;
		
		/** Rebuild the details stack from the property sources of the selected rows */
		void RefreshDetails(bool bForceRefresh = false);

		/** Refreshes the details stack when one of its displayed objects is edited through other editor UI */
		void HandleObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);

		void HandleGridSelectionChanged(RowHandle Row, ESelectInfo::Type SelectInfo);
		
		/** Runs the refresh RequestSelectionRefresh asked for, once, then unregisters itself */
		EActiveTimerReturnType HandleSelectionRefreshTimer(double CurrentTime, float DeltaTime);

		TSharedPtr<FTedsPinnedPropertyColumns> PinnedColumns;

		/** Same delegate handed to the grid, kept here too so the details views can gate edits by it as well */
		FTedsIsRowPropertyAccessible CellAccessibilityDelegate;

		bool bSelectionRefreshPending = false;
		bool bForceDetailsRefreshPending = false;

		/** The caller's tab manager */
		TSharedPtr<FTabManager> TabManager;
		
		TSharedPtr<STedsPropertyColumnPanel> ColumnPanel;
		TSharedPtr<STedsPropertySpreadsheetViewer> Grid;
		TSharedPtr<SWidget> GridPanel;
		TSharedPtr<STedsSearchBox> SearchBox;
		
		TSharedPtr<QueryStack::IRowNode> SourceRowNode;
		/** The node representing what the grid is actually showing */
		TSharedPtr<QueryStack::IRowNode> SearchNode;
		
		TArray<FString> SearchTokens;
		
		/** The scrolling frame around DetailsContainer */
		TSharedPtr<SWidget> DetailsPanel;
		
		/** Holds one details view per property source of the selection */
		TSharedPtr<SVerticalBox> DetailsContainer;
		
		/** Details views by source token */
		TMap<FName, TSharedPtr<IDetailsView>> DetailsViewsByToken;

		/** Card border wrapping each details view, by source token. Its visibility is set on 
		 * refresh rather than from a bound TAttribute, since that attribute stops being re-polled 
		 * by Slate once nested this deep which leaves stale content visible. */
		TMap<FName, TSharedPtr<SBorder>> CardBordersByToken;

		/** The tokens laid out in DetailsContainer as of the last RefreshDetails() that rebuilt its slots */
		TArray<FName> DetailsContainerTokens;

		/** The objects currently shown across DetailsViewsByToken, rebuilt each RefreshDetails() */
		TArray<TWeakObjectPtr<UObject>> DetailsObjects;

		FDelegateHandle ObjectPropertyChangedHandle;

		/** The packages Save writes */
		TArray<TWeakObjectPtr<UPackage>> EditedPackages;

		/** Maps FTedsSpreadsheetCommands to their handlers */
		TSharedPtr<FUICommandList> CommandList;
	};
}

#undef UE_API
