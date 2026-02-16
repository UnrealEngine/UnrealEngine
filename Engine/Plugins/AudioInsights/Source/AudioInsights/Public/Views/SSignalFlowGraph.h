// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/Delegate.h"
#include "Messages/SignalFlowEntryKey.h"
#include "Widgets/SCanvas.h"
#include "Widgets/SCompoundWidget.h"

#if WITH_EDITOR
#include "Views/AssetEditorContextMenuHelper.h"
#endif // WITH_EDITOR

#define UE_API AUDIOINSIGHTS_API

struct FSignalFlowNodeDetailFilterSettings;

class SBorder;
class SHorizontalBox;
class SScrollBox;
class SVerticalBox;

#if WITH_EDITOR
class IMenu;
#endif // WITH_EDITOR

namespace UE::Audio::Insights
{
	struct FSignalFlowDashboardEntry;
	class ISignalFlowNode;

	DECLARE_DELEGATE_OneParam(FOnSignalFlowNodeSelected, TSharedPtr<FSignalFlowDashboardEntry>);

#if WITH_EDITOR
	DECLARE_DELEGATE_TwoParams(FOnSignalFlowNodeContextMenuOpened, const FPointerEvent&, const TSharedPtr<FSignalFlowDashboardEntry>);
#endif // WITH_EDITOR

	namespace SSignalFlowGraphStyle
	{
		UE_API FSlateColor GetNodeAccentColor(const ESignalFlowEntryType NodeType);
	}

	class SSignalFlowGraphNode : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSignalFlowGraphNode)
			: _Entry(nullptr),
			_NodeDetailFilterSettings(nullptr),
			_DisplayName(),
			_PositionInGraph(FVector2d::ZeroVector),
			_XPos(0.0f),
			_YPos(0.0f),
			_ZoomScaleFactor(1.0f),
			_IsSelected(false),
			_ShowNodeDetails(false),
			_DisplayAmpPeakInDb(true),
#if WITH_EDITOR
			_GraphIsDraggingToMove(false),
#endif // WITH_EDITOR
			_GraphOrientation(EOrientation::Orient_Vertical)
		{
		}

		SLATE_ARGUMENT(TSharedPtr<FSignalFlowDashboardEntry>, Entry)
		SLATE_ARGUMENT(FSignalFlowNodeDetailFilterSettings*, NodeDetailFilterSettings)
		SLATE_ARGUMENT(FText, DisplayName)
		SLATE_ATTRIBUTE(FVector2d, PositionInGraph)
		SLATE_ATTRIBUTE(float, XPos)
		SLATE_ATTRIBUTE(float, YPos)
		SLATE_ATTRIBUTE(float, ZoomScaleFactor)
		SLATE_ATTRIBUTE(bool, IsSelected)
		SLATE_ATTRIBUTE(bool, ShowNodeDetails)
		SLATE_ATTRIBUTE(bool, DisplayAmpPeakInDb)

#if WITH_EDITOR
		SLATE_ATTRIBUTE(bool, GraphIsDraggingToMove)
#endif // WITH_EDITOR

		SLATE_ATTRIBUTE(EOrientation, GraphOrientation)
		SLATE_EVENT(FOnSignalFlowNodeSelected, OnNodeSelected)

#if WITH_EDITOR
		SLATE_EVENT(FOnSignalFlowNodeContextMenuOpened, OnOpenContextMenu)
#endif // WITH_EDITOR

		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		UE_API virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

#if WITH_EDITOR
		UE_API virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
#endif // WITH_EDITOR

		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;

		UE_API FVector2D GetLocalInputPos() const;
		UE_API FVector2D GetLocalOutputPos() const;

		UE_API void UpdateNodeLayout();
		UE_API FVector2D GetCachedPositionInGraph() const;

		const FSignalFlowEntryKey& GetNodeEntryKey() const { return NodeEntryKey; }
		const TSharedPtr<FSignalFlowDashboardEntry> GetEntry() const { return Entry; }

		float GetXPos() const { return XPos.Get(); }
		float GetYPos() const { return YPos.Get(); }

		void SetXPos(const float Pos) { XPos = Pos; }
		void SetYPos(const float Pos) { YPos = Pos; }

	private:
		TSharedRef<SHorizontalBox> CreateNodeName(const SSignalFlowGraphNode::FArguments& InArgs);
		TSharedRef<SVerticalBox> CreateNodeDetails() const;
		TSharedRef<SHorizontalBox> CreateNodeDetailsRow(const ESignalFlowNodeDetailParam ParamType) const;

		bool NodeDetailsExpanderArrowIsEnabled() const;

		TSharedPtr<FSignalFlowDashboardEntry> Entry;
		TAttribute<FVector2d> PositionInGraph;
		TAttribute<float> XPos;
		TAttribute<float> YPos;
		TAttribute<float> ZoomScaleFactor;
		TAttribute<bool> IsSelected;
		TAttribute<bool> ShowNodeDetails;
		TAttribute<bool> DisplayAmpPeakInDb;
		TAttribute<EOrientation> GraphOrientation;

		FOnSignalFlowNodeSelected OnNodeSelected;

#if WITH_EDITOR
		FOnSignalFlowNodeContextMenuOpened OnOpenContextMenu;
		TAttribute<bool> GraphIsDraggingToMove;
#endif // WITH_EDITOR

		FVector2d CachedPositionInGraph = FVector2d::Zero();
		FSignalFlowEntryKey NodeEntryKey;

		FSignalFlowNodeDetailFilterSettings* NodeDetailFilterSettings = nullptr;

		TSharedPtr<SBorder> SelectedNodeBorder;
		TSharedPtr<SBorder> NodeBorder;

		bool bNodeDetailsAreExpanded = true;
	};

	class SSignalFlowGraphSendLabel : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSignalFlowGraphSendLabel)
			: _SendReceiverEntryKey(),
			_SenderPositionInGraph(FVector2d::ZeroVector),
			_ReceiverPositionInGraph(FVector2d::ZeroVector),
			_SendLevel(),
			_GraphOrientation(EOrientation::Orient_Vertical),
			_ZoomScaleFactor(1.0f)
		{
		}

		SLATE_ARGUMENT(FSignalFlowEntryKey, SendReceiverEntryKey)
		SLATE_ATTRIBUTE(FVector2d, SenderPositionInGraph)
		SLATE_ATTRIBUTE(FVector2d, ReceiverPositionInGraph)
		SLATE_ATTRIBUTE(TOptional<float>, SendLevel)
		SLATE_ATTRIBUTE(EOrientation, GraphOrientation)
		SLATE_ATTRIBUTE(float, ZoomScaleFactor)

		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
		
		UE_API void UpdateLabelLayout();
		UE_API FVector2D GetCachedPositionInGraph() const;

		const FSignalFlowEntryKey& GetSendReceiverEntryKey() const { return SendReceiverEntryKey; }

	private:
		FSignalFlowEntryKey SendReceiverEntryKey;
		TAttribute<FVector2d> SenderPositionInGraph;
		TAttribute<FVector2d> ReceiverPositionInGraph;
		TAttribute<TOptional<float>> SendLevel;
		TAttribute<EOrientation> GraphOrientation;
		TAttribute<float> ZoomScaleFactor;

		FVector2d CachedPositionInGraph = FVector2d::Zero();

		TSharedPtr<SBorder> LabelBorder;
	};

	class SSignalFlowGraph : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSignalFlowGraph)
			: _ListSource(nullptr)
			, _NodeDetailFilterSettings(nullptr)
			, _ShowNodeDetails(false)
			, _DisplayAmpPeakInDb(true)
			, _AnimateWires(true)
		{
		}

		SLATE_ARGUMENT(TArray<TSharedPtr<ISignalFlowNode>>*, ListSource)
		SLATE_ARGUMENT(FSignalFlowNodeDetailFilterSettings*, NodeDetailFilterSettings)

		SLATE_ATTRIBUTE(TSharedPtr<FSignalFlowDashboardEntry>, SelectedItem)
		SLATE_ATTRIBUTE(TSharedPtr<FSignalFlowDashboardEntry>, ActiveAudioDeviceEntry)
		SLATE_ATTRIBUTE(TWeakPtr<SScrollBox>, HorizontalScrollBox)
		SLATE_ATTRIBUTE(TWeakPtr<SScrollBox>, VerticalScrollBox)
		SLATE_ATTRIBUTE(bool, ShowNodeDetails)
		SLATE_ATTRIBUTE(bool, DisplayAmpPeakInDb)
		SLATE_ATTRIBUTE(bool, AnimateWires)

		SLATE_EVENT(FOnSignalFlowNodeSelected, OnNodeSelected)

		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);
		void SetHorizontalScrollBox(const TWeakPtr<SScrollBox> ScrollBox) { HorizontalScrollBox = ScrollBox; }
		void SetVerticalScrollBox(const TWeakPtr<SScrollBox> ScrollBox) { VerticalScrollBox = ScrollBox; }

		UE_API void RefreshGraph();
		UE_API void ResetGraph();

		UE_API void ToggleOrientation();
		EOrientation GetGraphOrientation() const { return Orientation; }

		UE_API void SetWireAnimationSettings(const float AmpPowerFactor, const float WireThicknessScalarMax);

		UE_API void ResetZoom();

		UE_API TSharedPtr<SSignalFlowGraphNode> FindNodeWidget(const FSignalFlowEntryKey& NodeEntryKey) const;

		UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		UE_API virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
		
		UE_API virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		UE_API virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		UE_API virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		UE_API virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		UE_API virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		UE_API virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;
	protected:
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;

	private:
		int32 OnPaintConnections(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const;

		int32 AnimateWire(const FGeometry& AllottedGeometry,
							FSlateWindowElementList& OutDrawElements,
							int32 LayerId,
							const TSharedPtr<FSignalFlowDashboardEntry>& Entry,
							const FVector2D& ConnectionStartPos,
							const FVector2D& ConnectionEndPos,
							const float SendLevel) const;

		void CollectAmplitudeConnectionPoints(const float Amplitude,
												const FVector2D& ConnectionStartPos,
												const FVector2D& StartDirection,
												const FVector2D& ConnectionEndPos,
												const FVector2D& EndDirection,
												const float Prop,
												TArray<FVector2D>& OutTopPoints,
												TArray<FVector2D>& OutBottomPoints,
												FVector2D& OutLastPoint) const;

		struct FGraphLimits
		{
			float MinPos = TNumericLimits<float>::Max();
			float MaxPos = TNumericLimits<float>::Lowest();

			bool IsValid() const
			{
				return MinPos != TNumericLimits<float>::Max() && MaxPos != TNumericLimits<float>::Lowest();
			}
		};

		FGraphLimits GetGraphWidthLimits() const;
		void CreateGraphNodes(TArray<FSignalFlowEntryKey>& OutRemainingNodeKeys, const FGraphLimits& GraphWidthLimits, TArray<struct TreeDepthPair>& OutTreeDepthStructure);
		void CreateSendLabels();
		void CleanUpOldWidgets(const TArray<FSignalFlowEntryKey>& NodeKeysToRemove);
		
		void MaintainOldViewportPosition(const FVector2D& OriginalSize, const FGraphLimits& NewGraphWidthLimits, const TArray<struct TreeDepthPair>& NewTreeDepthOrder);
		float CalculateGraphSizeIncreaseAtRight(const FGraphLimits& NewGraphWidthLimits) const;
		float CalculateGraphSizeIncreaseAtBottom(const TArray<TreeDepthPair>& NewTreeDepthOrder, const float OriginalGraphHeight, const float OriginalViewportPosY) const;

		void CreateGraphNode(const TSharedPtr<ISignalFlowNode>& Node, const float MinXPos, const float MaxXPos, const int32 DepthTracker, TArray<FSignalFlowEntryKey>& OutRemainingNodeKeys);
		void CreateSendLabelWidget(const FSignalFlowEntryKey& SenderEntryKey, const FSignalFlowEntryKey& ReceiverEntryKey);

		enum class ENodeConnectionType : uint8
		{
			Input,
			Output
		};

		TSharedPtr<SSignalFlowGraphNode> FindRealNode(const FSignalFlowEntryKey& EntryKey, const ENodeConnectionType ConnectionType) const;
		TOptional<FSignalFlowEntryKey> FindRealNodeKey(const FSignalFlowEntryKey& EntryKey, const ENodeConnectionType ConnectionType) const;

		TSharedPtr<SSignalFlowGraphSendLabel> FindSendLabel(const FSignalFlowEntryKey& SenderKey, const FSignalFlowEntryKey& ReceiverKey) const;
		const TSharedPtr<SSignalFlowGraphSendLabel>* FindSendLabelInList(const TArray<TSharedPtr<SSignalFlowGraphSendLabel>>& SendLabelWidgets, const FSignalFlowEntryKey& ReceiverKey) const;

		enum class EAnimationResult : uint8
		{
			InProgress,
			Complete
		};

		EAnimationResult AnimateScrollTo(const TSharedRef<SScrollBox>& ScrollBox, const FVector2D& ScrollToPos, const float DeltaTime);

#if WITH_EDITOR
		void OnRequestedContextMenu(const FPointerEvent& MouseEvent, const TSharedPtr<FSignalFlowDashboardEntry> Entry);
#endif // WITH_EDITOR

		TSharedPtr<SCanvas> Canvas;

		TMap<FSignalFlowEntryKey, TSharedPtr<SSignalFlowGraphNode>> NodeWidgets;

		struct FConnectedNodeKeys
		{
			FSignalFlowEntryKey RealInputKey;
			FSignalFlowEntryKey RealOutputKey;
		};

		TMap<FSignalFlowEntryKey, FConnectedNodeKeys> DummyToRealConnectionKeys;
		TMultiMap<FSignalFlowEntryKey, TSharedPtr<SSignalFlowGraphSendLabel>> SendLevelWidgets;

		TArray<TSharedPtr<ISignalFlowNode>>* ListSource = nullptr;
		FSignalFlowNodeDetailFilterSettings* NodeDetailFilterSettings = nullptr;

		TAttribute<TSharedPtr<FSignalFlowDashboardEntry>> SelectedItem;
		TAttribute<TSharedPtr<FSignalFlowDashboardEntry>> ActiveAudioDeviceEntry;
		TAttribute<bool> ShowNodeDetails;
		TAttribute<bool> DisplayAmpPeakInDb;
		TAttribute<bool> AnimateWires;

		TAttribute<TWeakPtr<SScrollBox>> HorizontalScrollBox;
		TAttribute<TWeakPtr<SScrollBox>> VerticalScrollBox;

		FOnSignalFlowNodeSelected OnNodeSelected;

#if WITH_EDITOR
		TSharedPtr<IMenu> GraphContextMenu;
		FAssetEditorContextMenuHelper AssetContextMenuHelper;
#endif // WITH_EDITOR

		EOrientation Orientation = EOrientation::Orient_Vertical;

		FGraphLimits CachedGraphWidthLimits;
		TArray<struct TreeDepthPair> CachedTreeDepthPairs;
		float ZoomScaleFactor = 1.0f;
		float WireSplineAmplitudePowerFactor = 0.4f;
		float WireSplineThicknessScalarMax = 14.0f;

		bool bNeedsRefresh = false;
		bool bAnimateZoom = false;
		bool bIsDraggingToMove = false;
	};
} // namespace UE::Audio::Insights

#undef UE_API