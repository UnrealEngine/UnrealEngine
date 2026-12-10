// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/NavigationSimulationOverlay.h"

#include "Framework/Application/SlateApplication.h"
#include "Models/WidgetReflectorNode.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/WidgetReflectorStyle.h"


#define LOCTEXT_NAMESPACE "SlateNavigationSimulationOverlay"


//***********************************************************
//SSlateNavigationSimulationOverlay

namespace NavigationSimulationOverlay
{
	static const FName FocusRectangleBrush = TEXT("FocusRectangle");
	static const FName DebugBorderBrush = TEXT("Debug.Border");
	static const FName SymbolsDownArrow = TEXT("Symbols.DownArrow");
	static const FName SymbolsUpArrow = TEXT("Symbols.UpArrow");
	static const FName SymbolsRightArrow = TEXT("Symbols.RightArrow");
	static const FName SymbolsLeftArrow = TEXT("Symbols.LeftArrow");

	struct FOverlayBrushes
	{
		FOverlayBrushes()
		{
			const ISlateStyle& CoreStyle = FCoreStyle::Get();
			FocusBrush = CoreStyle.GetBrush(FocusRectangleBrush);
			DebugBrush = CoreStyle.GetBrush(DebugBorderBrush);

			const ISlateStyle& ReflectorStyle = FWidgetReflectorStyle::Get();
			LeftArrowBrush = ReflectorStyle.GetBrush(NavigationSimulationOverlay::SymbolsLeftArrow);
			RightArrowBrush = ReflectorStyle.GetBrush(NavigationSimulationOverlay::SymbolsRightArrow);
			UpArrowBrush = ReflectorStyle.GetBrush(NavigationSimulationOverlay::SymbolsUpArrow);
			DownArrowBrush = ReflectorStyle.GetBrush(NavigationSimulationOverlay::SymbolsDownArrow);

			ArrowSize = UpArrowBrush->ImageSize;
		}

		const FSlateBrush* FocusBrush;
		const FSlateBrush* DebugBrush;
		const FSlateBrush* LeftArrowBrush;
		const FSlateBrush* RightArrowBrush;
		const FSlateBrush* UpArrowBrush;
		const FSlateBrush* DownArrowBrush;
		FVector2f ArrowSize;
	};

	struct FPaintNode
	{
		TArray<FVector2f> SourcePoints;
		FVector2f SourceCenterPoint;
		FLinearColor Color;
		FVector2f Direction;
		const FSlateBrush* ArrowBrush = nullptr;

		static FPaintNode MakePaintNode(const FNavigationSimulationWidgetNodeItem& NodeItem, const FPaintGeometry& PaintGeometry, const FOverlayBrushes& Brushes)
		{
			FPaintNode PaintNode;

			const FVector2f TopLeft = FVector2f::ZeroVector;
			const FVector2f BottomRight = FVector2f(PaintGeometry.GetLocalSize());
			const FVector2f TopRight = FVector2f(BottomRight.X, TopLeft.Y);
			const FVector2f BottomLeft = FVector2f(TopLeft.X, BottomRight.Y);
			switch (NodeItem.NavigationType)
			{
			case EUINavigation::Up:
			{
				PaintNode.Direction = {0.f, 1.f};
				PaintNode.SourcePoints.Add(TopLeft);
				PaintNode.SourcePoints.Add(TopRight);
				PaintNode.SourceCenterPoint = FVector2f(TopRight.X / 2.f, TopRight.Y);
				PaintNode.Color = FLinearColor::Red;
				PaintNode.ArrowBrush = Brushes.UpArrowBrush;
				break;
			}
			case EUINavigation::Down:
			{
				PaintNode.Direction = {0.f, -1.f};
				PaintNode.SourcePoints.Add(BottomLeft);
				PaintNode.SourcePoints.Add(BottomRight);
				PaintNode.SourceCenterPoint = FVector2f(BottomRight.X / 2.f, BottomRight.Y);
				PaintNode.Color = FLinearColor::Blue;
				PaintNode.ArrowBrush = Brushes.DownArrowBrush;
				break;
			}
			case EUINavigation::Left:
			{
				PaintNode.Direction = {1.f, 0.f};
				PaintNode.SourcePoints.Add(TopLeft);
				PaintNode.SourcePoints.Add(BottomLeft);
				PaintNode.SourceCenterPoint = FVector2f(BottomLeft.X, BottomRight.Y / 2.f);
				PaintNode.Color = FColor::Cyan;
				PaintNode.ArrowBrush = Brushes.LeftArrowBrush;
				break;
			}
			case EUINavigation::Right:
			{
				PaintNode.Direction = {-1.f, 0.f};
				PaintNode.SourcePoints.Add(TopRight);
				PaintNode.SourcePoints.Add(BottomRight);
				PaintNode.SourceCenterPoint = FVector2f(BottomRight.X, BottomRight.Y / 2.f);
				PaintNode.Color = FLinearColor::Yellow;
				PaintNode.ArrowBrush = Brushes.RightArrowBrush;
			}
			break;
			}
			return PaintNode;
		}
	};

	struct FWidgetGeometryMap
	{
		TMap<FNavigationSimulationWidgetInfo::TPointerAsInt, FPaintGeometry> Map;

		const FPaintGeometry* GetGeometry(const TSharedRef<const SWidget>& Widget)
		{
			const FNavigationSimulationWidgetInfo::TPointerAsInt WidgetPtr = FWidgetReflectorNodeUtils::GetWidgetAddress(Widget);
			if (const FPaintGeometry* FoundGeometry = Map.Find(WidgetPtr))
			{
				return FoundGeometry;
			}

			TSharedPtr<SWindow> WidgetWindow = FSlateApplication::Get().FindWidgetWindow(Widget);
			if (!WidgetWindow.IsValid())
			{
				return nullptr;
			}

			while (WidgetWindow->GetParentWidget().IsValid())
			{
				TSharedRef<SWidget> CurrentWidget = WidgetWindow->GetParentWidget().ToSharedRef();
				TSharedPtr<SWindow> ParentWidgetWindow = FSlateApplication::Get().FindWidgetWindow(CurrentWidget);
				if (!ParentWidgetWindow.IsValid())
				{
					break;
				}
				WidgetWindow = ParentWidgetWindow;
			}

			TSharedRef<SWindow> CurrentWindowRef = WidgetWindow.ToSharedRef();

			FWidgetPath WidgetPath;
			if (FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget, WidgetPath))
			{
				FArrangedWidget ArrangedWidget = WidgetPath.FindArrangedWidget(Widget).Get(FArrangedWidget::GetNullWidget());
				ArrangedWidget.Geometry.AppendTransform(FSlateLayoutTransform(Inverse(CurrentWindowRef->GetPositionInScreen())));

				const FVector2f InflateAmount = FVector2f(1, 1) / FVector2f(ArrangedWidget.Geometry.GetAccumulatedRenderTransform().GetMatrix().GetScale().GetVector());
				FPaintGeometry PaintGeometry = ArrangedWidget.Geometry.ToInflatedPaintGeometry(InflateAmount);

				Map.Add(WidgetPtr, PaintGeometry);
				return Map.Find(WidgetPtr);
			}

			return nullptr;
		}

		const FPaintGeometry* GetGeometry(const FNavigationSimulationWidgetInfo& WidgetInfo, const FGeometry& AllottedGeometry, const FVector2f& RootDrawOffset)
		{
			if (const FPaintGeometry* FoundGeometry = Map.Find(WidgetInfo.WidgetPtr))
			{
				return FoundGeometry;
			}

			if (WidgetInfo.bHasGeometry)
			{
				const FVector2f InflateAmount = FVector2f(1, 1) / FVector2f(WidgetInfo.WidgetGeometry.GetAccumulatedRenderTransform().GetMatrix().GetScale().GetVector());
				const FVector2f NewLocalOffset = RootDrawOffset + WidgetInfo.WidgetGeometry.GetAccumulatedLayoutTransform().GetTranslation();
				const FVector2f NewLocalSize =TransformPoint(WidgetInfo.WidgetGeometry.GetAccumulatedLayoutTransform().GetScale(), WidgetInfo.WidgetGeometry.GetLocalSize());

				Map.Add(WidgetInfo.WidgetPtr, AllottedGeometry.ToPaintGeometry(NewLocalSize, FSlateLayoutTransform(NewLocalOffset)));
				return Map.Find(WidgetInfo.WidgetPtr);
			}

			return nullptr;
		}
	};

	void Paint(
		const NavigationSimulationOverlay::FOverlayBrushes& Brushes
		, const FNavigationSimulationWidgetNodePtr& NodePtr
		, TFunctionRef<TOptional<FPaintGeometry>(const FNavigationSimulationWidgetInfo&)> GetGeometry
		, FSlateWindowElementList& OutDrawElements
		, int32 LayerId)
	{
		const TOptional<FPaintGeometry> SourcePaintGeometry = GetGeometry(NodePtr->NavigationSource);
		if (!SourcePaintGeometry.IsSet())
		{
			return;
		}

		const FScale2D SourceScale = SourcePaintGeometry->GetAccumulatedRenderTransform().GetMatrix().GetScale();

		for (const FNavigationSimulationWidgetNodeItem& NodeItem : NodePtr->Simulations)
		{
			const bool bCanPaint = NodeItem.NavigationType == EUINavigation::Down
				|| NodeItem.NavigationType == EUINavigation::Up
				|| NodeItem.NavigationType == EUINavigation::Left
				|| NodeItem.NavigationType == EUINavigation::Right;
			if (!NodeItem.Destination.IsWidgetExplicitlyNull() && bCanPaint)
			{
				const FPaintNode PaintNode = FPaintNode::MakePaintNode(NodeItem, SourcePaintGeometry.GetValue(), Brushes);

				FSlateDrawElement::MakeLines(
					OutDrawElements,
					LayerId,
					SourcePaintGeometry.GetValue(),
					PaintNode.SourcePoints,
					ESlateDrawEffect::None,
					PaintNode.Color,
					false,
					1.f
				);


				const TOptional<FPaintGeometry> DestinationPaintGeometry = GetGeometry(NodeItem.Destination);
				if (DestinationPaintGeometry.IsSet())
				{
					const FVector2f DestinationSize = TransformPoint(DestinationPaintGeometry->GetAccumulatedRenderTransform().GetMatrix().GetScale(), DestinationPaintGeometry->GetLocalSize());

					FVector2f DestinationCenter = FVector2f(DestinationPaintGeometry->GetAccumulatedRenderTransform().GetTranslation() - SourcePaintGeometry->GetAccumulatedRenderTransform().GetTranslation());
					DestinationCenter += DestinationSize / 2.f;

					FVector2f ScaledDestinationCenter = SourceScale.Inverse().TransformPoint(DestinationCenter);

					TArray<FVector2f> DestinationPoints;
					DestinationPoints.Add(PaintNode.SourceCenterPoint);
					DestinationPoints.Add(ScaledDestinationCenter);

					FSlateDrawElement::MakeLines(
						OutDrawElements,
						LayerId,
						SourcePaintGeometry.GetValue(),
						DestinationPoints,
						ESlateDrawEffect::None,
						PaintNode.Color,
						false,
						1.f
					);

					const FVector2f IconPaintSize = TransformPoint(DestinationPaintGeometry->GetAccumulatedRenderTransform().GetMatrix().GetScale(), PaintNode.ArrowBrush->ImageSize / 2.f);
					const FVector2f IconPaintOffset = TransformPoint(DestinationPaintGeometry->GetAccumulatedRenderTransform().GetMatrix().GetScale(), PaintNode.ArrowBrush->ImageSize * PaintNode.Direction / 6.f);
					const FVector2f IconPaintRootLocation = FVector2f(DestinationPaintGeometry->GetAccumulatedRenderTransform().GetTranslation());
					const FVector2f IconPaintLocation = IconPaintRootLocation - (IconPaintSize/2.f) + (DestinationSize / 2.f) + (IconPaintOffset);

					FGeometry ArrowGeometry = FGeometry::MakeRoot(IconPaintSize, FSlateLayoutTransform(1.f, IconPaintLocation));
					FSlateDrawElement::MakeBox(
						OutDrawElements,
						LayerId,
						ArrowGeometry.ToPaintGeometry(),
						PaintNode.ArrowBrush,
						ESlateDrawEffect::None,
						PaintNode.Color
					);
				}
			}
		}
	}
}

int32 FNavigationSimulationOverlay::PaintSnapshotNode(const TArray<FNavigationSimulationWidgetNodePtr>& NodeToPaint, const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FVector2D& RootDrawOffset)
{
	++LayerId;

	NavigationSimulationOverlay::FWidgetGeometryMap GeometryMap;

	const NavigationSimulationOverlay::FOverlayBrushes OverlayBrushes;
	for (const FNavigationSimulationWidgetNodePtr& NodePtr : NodeToPaint)
	{
		auto GetGeometry = [&GeometryMap, &AllottedGeometry, RootDrawOffset](const FNavigationSimulationWidgetInfo& Info) -> TOptional<FPaintGeometry>
		{
			if (Info.bHasGeometry)
			{
				if (const FPaintGeometry* PaintGeometry = GeometryMap.GetGeometry(Info, AllottedGeometry, FVector2f(RootDrawOffset)))
				{
					return TOptional<FPaintGeometry>(*PaintGeometry);
				}
				else
				{
					UE_LOGF(LogSlate, Warning, "Slate Navigation Simulation missing paint geometry for snapshot widget %ls", *(Info.WidgetTypeAndShortName.ToString()));
				}
			}
			return TOptional<FPaintGeometry>();
		};

		NavigationSimulationOverlay::Paint(OverlayBrushes, NodePtr, GetGeometry, OutDrawElements, LayerId);
	}
	return LayerId;
}

int32 FNavigationSimulationOverlay::PaintLiveNode(const TArray<FNavigationSimulationWidgetNodePtr>& NodeToPaint, const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId)
{
	++LayerId;

	NavigationSimulationOverlay::FWidgetGeometryMap GeometryMap;

	const NavigationSimulationOverlay::FOverlayBrushes OverlayBrushes;
	for (const FNavigationSimulationWidgetNodePtr& NodePtr : NodeToPaint)
	{
		auto GetGeometry = [&GeometryMap](const FNavigationSimulationWidgetInfo& Info) -> TOptional<FPaintGeometry>
		{
			if (TSharedPtr<const SWidget> WidgetLive = Info.WidgetLive.Pin())
			{
				if (const FPaintGeometry* PaintGeometry = GeometryMap.GetGeometry(WidgetLive.ToSharedRef()))
				{
					return TOptional<FPaintGeometry>(*PaintGeometry);
				}
				else
				{
					UE_LOGF(LogSlate, Warning, "Slate Navigation Simulation missing paint geometry for live widget %ls", *(Info.WidgetTypeAndShortName.ToString()));
				}
			}
			return TOptional<FPaintGeometry>();
		};

		NavigationSimulationOverlay::Paint(OverlayBrushes, NodePtr, GetGeometry, OutDrawElements, LayerId);

	}
	return LayerId;
}

#undef LOCTEXT_NAMESPACE
