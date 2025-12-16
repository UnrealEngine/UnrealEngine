// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/Delegate.h"
#include "Messages/SignalFlowEntryKey.h"
#include "Widgets/SCanvas.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	struct FSignalFlowDashboardEntry;
	class ISignalFlowNode;

	DECLARE_DELEGATE_OneParam(FOnSignalFlowNodeSelected, TSharedPtr<FSignalFlowDashboardEntry>);

	class SSignalFlowGraphNode : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSignalFlowGraphNode)
			: _Entry(nullptr),
			_ListSource(nullptr),
			_DisplayName(),
			_PositionInGraph(FVector2d::ZeroVector),
			_XPos(0.0f),
			_YPos(0.0f),
			_IsSelected(false),
			_GraphOrientation(EOrientation::Orient_Vertical)
		{
		}

		SLATE_ARGUMENT(TSharedPtr<FSignalFlowDashboardEntry>, Entry)
		SLATE_ARGUMENT(TArray<TSharedPtr<ISignalFlowNode>>*, ListSource)
		SLATE_ARGUMENT(FText, DisplayName)
		SLATE_ATTRIBUTE(FVector2d, PositionInGraph)
		SLATE_ATTRIBUTE(float, XPos)
		SLATE_ATTRIBUTE(float, YPos)
		SLATE_ATTRIBUTE(bool, IsSelected)
		SLATE_ATTRIBUTE(EOrientation, GraphOrientation)
		SLATE_EVENT(FOnSignalFlowNodeSelected, OnNodeSelected)

		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		UE_API virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;

		UE_API FVector2D GetLocalInputPos() const;
		UE_API FVector2D GetLocalOutputPos() const;

		UE_API FVector2D UpdatePositionInGraph();
		UE_API FVector2D GetCachedPositionInGraph() const;

		float GetXPos() const { return XPos.Get(); }
		float GetYPos() const { return YPos.Get(); }

		void SetXPos(const float Pos) { XPos = Pos; }
		void SetYPos(const float Pos) { YPos = Pos; }

	private:
		TSharedPtr<FSignalFlowDashboardEntry> Entry;
		TAttribute<FVector2d> PositionInGraph;
		TAttribute<float> XPos;
		TAttribute<float> YPos;
		TAttribute<bool> IsSelected;
		TAttribute<EOrientation> GraphOrientation;

		FOnSignalFlowNodeSelected OnNodeSelected;
		FVector2d CachedPositionInGraph = FVector2d::Zero();
	};

	class SSignalFlowGraph : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSignalFlowGraph)
			: _ListSource(nullptr)
		{
		}

		SLATE_ARGUMENT(TArray<TSharedPtr<ISignalFlowNode>>*, ListSource)
		SLATE_ATTRIBUTE(TSharedPtr<FSignalFlowDashboardEntry>, SelectedItem)
		SLATE_EVENT(FOnSignalFlowNodeSelected, OnNodeSelected)

		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);
		UE_API void RefreshGraph();

		UE_API virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

		UE_API virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
		UE_API virtual bool SupportsKeyboardFocus() const override { return true; }

	protected:
		UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;

	private:
		int32 OnPaintConnections(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const;
		void CreateGraphNode(const TSharedPtr<ISignalFlowNode>& Node, const float MinXPos, const float MaxXPos, const int32 DepthTracker, TArray<FSignalFlowEntryKey>& OutRemainingNodeKeys);

		TSharedPtr<SCanvas> Canvas;

		TMap<FSignalFlowEntryKey, TSharedPtr<SSignalFlowGraphNode>> NodeWidgets;
		TMap<FSignalFlowEntryKey, FSignalFlowEntryKey> DummyEntryToOutNode;

		TArray<TSharedPtr<ISignalFlowNode>>* ListSource;
		TAttribute<TSharedPtr<FSignalFlowDashboardEntry>> SelectedItem;

		FOnSignalFlowNodeSelected OnNodeSelected;
		EOrientation Orientation = EOrientation::Orient_Vertical;

		bool bNeedsRefresh = false;
	};
} // namespace UE::Audio::Insights

#undef UE_API