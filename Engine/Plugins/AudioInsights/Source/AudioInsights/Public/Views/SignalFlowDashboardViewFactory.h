// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Messages/SignalFlowEntryKey.h"
#include "Settings/SignalFlowSettings.h"
#include "Templates/SharedPointer.h"
#include "Views/SSignalFlowGraph.h"
#include "Views/TableDashboardViewFactory.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Views/SListView.h"

#if WITH_EDITOR
#include "Views/AssetEditorContextMenuHelper.h"
#endif // WITH_EDITOR

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	class FSignalFlowTraceProvider;
	class FSignalFlowEntryNode;
	class FDummyConnectionNode;
	class ISignalFlowNode;

	struct FSignalFlowDashboardEntry;
	struct TreeDepthPair;

	class SSignalFlowDashboard : public SVerticalBox
	{
	public:
		UE_API virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
		virtual bool SupportsKeyboardFocus() const override { return true; }

		void SetOnKeyDownHandler(FOnKeyDown Handler) { OnKeyDownHandler = Handler; }

	private:
		FOnKeyDown OnKeyDownHandler;
	};

	class FSignalFlowDashboardViewFactory : public FTraceDashboardViewFactoryBase, public TSharedFromThis<FSignalFlowDashboardViewFactory>
	{
	public:
		UE_API FSignalFlowDashboardViewFactory();
		UE_API virtual ~FSignalFlowDashboardViewFactory();

		UE_API virtual FName GetName() const override;
		UE_API virtual FText GetDisplayName() const override;
		UE_API virtual FSlateIcon GetIcon() const override;
		UE_API virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		UE_API virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

		UE_API FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);
		UE_API void Reset();

	private:
		struct SRowWidget : public STableRow<TSharedPtr<FSignalFlowDashboardEntry>>
		{
			SLATE_BEGIN_ARGS(SRowWidget)
				: _Style(nullptr)
				{
				}
				SLATE_STYLE_ARGUMENT(FTableRowStyle, Style)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, TSharedPtr<FSignalFlowDashboardEntry> InData);

			TSharedPtr<FSignalFlowDashboardEntry> RowEntry;
		};

		const FTableRowStyle* GetRowStyle() const;

		void BindCommands();

		TSharedRef<SWidget> CreateToolbar();
		TSharedRef<SWidget> CreateToolbarSettingsMenu();
		TSharedRef<SWidget> CreateToolbarToggleControls();
		TSharedRef<SWidget> CreateToolbarButtonActions();

		TSharedRef<SWidget> OnGetSettingsMenuContent();
		void BuildHorizontalJustificationMenuContent(FMenuBuilder& OutMenuBuilder);
		void BuildVerticalJustificationMenuContent(FMenuBuilder& OutMenuBuilder);
		void BuildNodeDetailFiltersMenuContent(FMenuBuilder& OutMenuBuilder);
		void CreateAmpDisplayModeToggle(FMenuBuilder& OutMenuBuilder);

		FReply ScrollGraphViewToSelectedNode(const bool bResetZoom);
		void ToggleGraphOrientation();
		void ToggleShowNodeDetails();
		void TogglePauseGraphEnabled();
		void ToggleEnableAllNodeDetailFilters();
		void ToggleAnimateWires();
		void SetHorizontalJustification(const ESignalFlowHorizontalJustification Justification);
		void SetVerticalJustification(const ESignalFlowVerticalJustification Justification);

		bool CanPauseTimestamp() const;
		bool IsTimestampPaused() const;
		void ResetPauseTimestamp();

		TSharedPtr<FSignalFlowDashboardEntry> GetFilteredAudioDeviceEntry() const;

		TSharedRef<SWidget> CreateSelectionPanel();
		TSharedRef<SWidget> CreateGraphSection();
		TSharedRef<SListView<TSharedPtr<FSignalFlowDashboardEntry>>> CreateSelectableList(const FText& HeadingText, const TArray<TSharedPtr<FSignalFlowDashboardEntry>>& ListSource);

		void SetSearchBoxFilterText(const FText& NewText);
		void OnSelectionChanged(TSharedPtr<FSignalFlowDashboardEntry> SelectedItem, ESelectInfo::Type SelectInfo);
		void SetNewSelection(const TSharedPtr<FSignalFlowDashboardEntry>& InSelectedItem);

		virtual void ProcessEntries(EProcessReason Reason) override;
		void BuildSelectionMenus(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, const EProcessReason Reason);

		virtual void RefreshFilteredEntriesListView() override;
		void OnRequestGraphRefresh();
		void CreateFilteredNodeGraph(const FSignalFlowTraceProvider& Provider, TSharedPtr<FSignalFlowDashboardEntry> FilterFromEntry);
		
		void AddAllNodesToGraph();
		void AddFilteredInputsRecursive(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, TSharedPtr<FSignalFlowDashboardEntry> Entry, TSharedPtr<FSignalFlowDashboardEntry> ChildEntry, int32 TreeDepth, TSet<FSignalFlowEntryKey>& OutExistingEntryKeys);
		void AddFilteredOutputs(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, TSharedPtr<FSignalFlowDashboardEntry> Entry, int32 TreeDepth, TSet<FSignalFlowEntryKey>& OutExistingEntryKeys);
		void AddFilteredOutputsRecursive(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, TSharedPtr<FSignalFlowDashboardEntry> Entry, TSharedPtr<FSignalFlowDashboardEntry> ParentEntry, int32 TreeDepth, TSet<FSignalFlowEntryKey>& OutExistingEntryKeys);
		void CleanUpFilteredEntries(const TSet<FSignalFlowEntryKey>& EntriesToRemove);

		void CalculateFilteredGraphDepthStructure(TOptional<FSignalFlowEntryKey>& OutRootEntryKey, TArray<TreeDepthPair>& OutSortedTreeDepths) const;

		void CreateDummyInputs(const TArray<TreeDepthPair>& TreeDepthStructure);
		TSharedPtr<FDummyConnectionNode> CreateDummyConnectionNode(const TSharedPtr<FSignalFlowEntryNode>& InputNode, const TSharedPtr<ISignalFlowNode>& OutputNode, const TreeDepthPair& TreeDepthPair, const FSignalFlowEntryKey& ConnectionOutputNodeKey);
		
		void AssignNodeOrderRecursive(TSharedPtr<ISignalFlowNode> OutNode, const int32 Depth, int32& OutNodeProcessingOrder);
		void SortNodeInputs(TSharedPtr<ISignalFlowNode> OutNode);
		TreeDepthPair GetRealTreeDepthForNode(const TSharedPtr<ISignalFlowNode>& Node) const;
		void GetBranchMinTimestampAndTreeDepthRecursive(const TArray<FSignalFlowEntryKey>& NodeKeys, TreeDepthPair& OutMinTreeDepth, double& OutMinTimestamp) const;
		bool NodeIsOwnerOrSound(const ISignalFlowNode& Node) const;

		void FixUnassignedNodeOrders();
		void SortNodeOrder();

		void CalcXPositions();
		void CalcXPositionsForRows(const TArray<TArray<int32>>& NodeIndexRows, const EOrientation GraphOrientation, int32& OutGraphWidth);
		void PositionRowEquidistant(const TArray<int32>& NodeIndexRow);
		
		void CalcXPositionForNode(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos, const EOrientation GraphOrientation);
		void AlignNodeTowardsCenterX(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos);
		void AlignNodeTowardsLowestX(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos);
		void AlignNodeTowardsMaxX(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos);

#if WITH_EDITOR
		void OnReadEditorSettings(const FSignalFlowSettings& InSettings);
		void OnWriteEditorSettings(FSignalFlowSettings& OutSettings);
		TSharedPtr<SWidget> OnConstructContextMenu();
#endif // WITH_EDITOR

		TSharedPtr<FSignalFlowTraceProvider> SignalFlowProvider;
		TSharedPtr<SSignalFlowDashboard> DashboardWidget;

		TSharedPtr<SListView<TSharedPtr<FSignalFlowDashboardEntry>>> ActiveSourcesListView;
		TArray<TSharedPtr<FSignalFlowDashboardEntry>> ActiveSources;

		TSharedPtr<SListView<TSharedPtr<FSignalFlowDashboardEntry>>> ActiveBusesListView;
		TArray<TSharedPtr<FSignalFlowDashboardEntry>> ActiveBuses;

		TSharedPtr<SListView<TSharedPtr<FSignalFlowDashboardEntry>>> ActiveSubmixesListView;
		TArray<TSharedPtr<FSignalFlowDashboardEntry>> ActiveSubmixes;

		TSortedMap<FSignalFlowEntryKey, TSharedPtr<ISignalFlowNode>> FilteredEntries;
		TArray<TSharedPtr<ISignalFlowNode>> FilteredGraphNodes;
		TSharedPtr<SSignalFlowGraph> GraphWidgetContents;

		TSharedPtr<SScrollBox> GraphHorizontalScrollBox;
		TSharedPtr<SScrollBox> GraphVerticalScrollBox;

		TSharedPtr<FUICommandList> CommandList;

		TSharedPtr<FSignalFlowDashboardEntry> SelectedItem;
		FText SearchBoxFilterText;

		FSignalFlowNodeDetailFilterSettings NodeDetailFilters;

		ESignalFlowHorizontalJustification HorizontalGraphJustification = ESignalFlowHorizontalJustification::Top;
		ESignalFlowVerticalJustification VerticalGraphJustification = ESignalFlowVerticalJustification::Left;

		bool bGraphRequiresRefresh = false;
		bool bAutoFocusAfterGraphRefresh = false;
		bool bShowNodeDetails = false;
		bool bPauseGraphOnSelect = false;
		bool bDisplayAmpPeakInDb = true;
		bool bAnimateWires = true;

#if WITH_EDITOR
		FAssetEditorContextMenuHelper AssetContextMenuHelper;
#endif // WITH_EDITOR
	};
} // namespace UE::Audio::Insights

#undef UE_API
