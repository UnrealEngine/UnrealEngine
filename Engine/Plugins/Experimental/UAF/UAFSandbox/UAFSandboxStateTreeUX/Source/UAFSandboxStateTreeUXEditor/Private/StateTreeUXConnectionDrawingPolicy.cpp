// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXConnectionDrawingPolicy.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/ArrangedChildren.h"
#include "Misc/Optional.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "SGraphNode.h"
#include "StateTreeState.h"
#include "StateTree.h"
#include "StateTreeUXGraph.h"
#include "StateTreeUXGraphLayout.h"
#include "StateTreeUXSelection.h"
#include "StateTreeUXWireGeometry.h"
#include "StateTreeViewModel.h"
#include "Styling/CoreStyle.h"
#include "UAFSandboxStateTreeUXStyle.h"

namespace UE::UAF::StateTreeUX
{
namespace ConnectionDrawingPrivate
{
	// In graph units, from the design (graph.css and StateGraphPanel.vue)
	constexpr float WireThickness = 1.5f;
	constexpr float PipStroke = 1.4f;

	/**
	 * The arrowhead marker: a 10-unit triangle drawn 7 units wide, its tip 9 units past the reference point that sits
	 * on the wire's end, so the tip overshoots the end by 0.7 and the base sits 6.3 back, 3.5 either side.
	 */
	constexpr double ArrowTipPast = 0.7;
	constexpr double ArrowBaseBack = 6.3;
	constexpr double ArrowHalfWidth = 3.5;

	/** Unrelated wires drop back while something is selected; their pips a little less, so the numbers stay legible. */
	constexpr float MutedWireOpacity = 0.22f;
	constexpr float MutedPipOpacity = 0.3f;
}

FStateTreeUXConnectionDrawingPolicy::FStateTreeUXConnectionDrawingPolicy(int32 InBackLayerID, int32 InFrontLayerID, float InZoomFactor, const FSlateRect& InClippingRect, FSlateWindowElementList& InDrawElements, UUAFSandboxStateTreeUXGraph* InGraph)
	: FConnectionDrawingPolicy(InBackLayerID, InFrontLayerID, InZoomFactor, InClippingRect, InDrawElements)
	, Graph(InGraph)
{
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Graph ? Graph->GetViewModel() : nullptr)
	{
		const UStateTree* StateTree = ViewModel->GetStateTree();
		if (StateTree && TransitionSelection::HasSelection(*StateTree))
		{
			SelectedTransition = TransitionSelection::GetSelected(*StateTree);
		}
		else
		{
			TArray<UStateTreeState*> Selected;
			ViewModel->GetSelectedStates(Selected);
			SelectedStates.Append(Selected);
		}
	}
}

void FStateTreeUXConnectionDrawingPolicy::DetermineWiringStyle(UEdGraphPin* OutputPin, UEdGraphPin* InputPin, FConnectionParams& Params)
{
	// Only the preview while dragging a new transition reaches here: faint until it is over a card, then the design's cyan
	Params.WireColor = bPreviewValid ? FStyle::Color("Drop") : FStyle::Color("TextDim");
	Params.WireThickness = 2.0f;
}

void FStateTreeUXConnectionDrawingPolicy::DrawPreviewConnector(const FGeometry& PinGeometry, const FVector2f& StartPoint, const FVector2f& EndPoint, UEdGraphPin* Pin)
{
	// The cards are known in graph units; the pointer is turned back into graph units to find the card under it
	bPreviewValid = false;
	const UEdGraphNode* SourceNode = Pin ? Pin->GetOwningNode() : nullptr;
	if (Graph && ZoomFactor > 0.0f)
	{
		const FVector2D GraphPoint((EndPoint - ScreenOrigin) / ZoomFactor);
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			const UUAFSandboxStateTreeUXGraphNode* StateNode = Cast<UUAFSandboxStateTreeUXGraphNode>(Node);
			const UStateTreeState* State = StateNode ? StateNode->State.Get() : nullptr;
			if (State == nullptr || State->Parent == nullptr || Node == SourceNode)
			{
				continue;
			}
			const FVector2D Position(StateNode->NodePosX, StateNode->NodePosY);
			const double Bottom = StateNode->bContainer ? Position.Y + GraphLayout::ContainerHeaderHeight : Position.Y + StateNode->Size.Y;
			if (GraphPoint.X >= Position.X && GraphPoint.X <= Position.X + StateNode->Size.X && GraphPoint.Y >= Position.Y && GraphPoint.Y <= Bottom)
			{
				bPreviewValid = true;
				break;
			}
		}
	}
	FConnectionDrawingPolicy::DrawPreviewConnector(PinGeometry, StartPoint, EndPoint, Pin);
}

void FStateTreeUXConnectionDrawingPolicy::DrawConnection(int32 LayerId, const FVector2f& Start, const FVector2f& End, const FConnectionParams& Params)
{
	if (bPreviewValid)
	{
		FConnectionDrawingPolicy::DrawConnection(LayerId, Start, End, Params);
		return;
	}

	// Dashed 6 on, 4 off (in graph units) along the same curve the solid preview takes
	const FVector2f Tangent = ComputeSplineTangent(Start, End);
	constexpr int32 Samples = 48;
	const float Dash = 6.0f * ZoomFactor;
	const float Gap = 4.0f * ZoomFactor;
	TArray<FVector2f> Run;
	float Travelled = 0.0f;
	FVector2f Previous = Start;
	for (int32 Index = 0; Index <= Samples; ++Index)
	{
		const float T = static_cast<float>(Index) / Samples;
		const FVector2f Point = FMath::CubicInterp(Start, Tangent, End, Tangent, T);
		Travelled += FVector2f::Distance(Point, Previous);
		const bool bOn = FMath::Fmod(Travelled, Dash + Gap) < Dash;
		if (bOn)
		{
			Run.Add(Point);
		}
		else if (Run.Num() > 1)
		{
			FSlateDrawElement::MakeLines(DrawElementsList, LayerId, FPaintGeometry(), Run, ESlateDrawEffect::None, Params.WireColor, true, Params.WireThickness);
			Run.Reset();
		}
		else
		{
			Run.Reset();
		}
		Previous = Point;
	}
	if (Run.Num() > 1)
	{
		FSlateDrawElement::MakeLines(DrawElementsList, LayerId, FPaintGeometry(), Run, ESlateDrawEffect::None, Params.WireColor, true, Params.WireThickness);
	}
}

void FStateTreeUXConnectionDrawingPolicy::Draw(TMap<TSharedRef<SWidget>, FArrangedWidget>& InPinGeometries, FArrangedChildren& ArrangedNodes)
{
	using namespace ConnectionDrawingPrivate;
	if (Graph == nullptr)
	{
		return;
	}

	// Wires are routed in graph units when the graph is built; any arranged card gives the graph-to-screen mapping
	TOptional<FVector2f> GraphOrigin;
	for (int32 Index = 0; Index < ArrangedNodes.Num() && !GraphOrigin.IsSet(); ++Index)
	{
		const FArrangedWidget& Arranged = ArrangedNodes[Index];
		if (const UEdGraphNode* Node = StaticCastSharedRef<SGraphNode>(Arranged.Widget)->GetNodeObj())
		{
			GraphOrigin = FVector2f(Arranged.Geometry.GetAbsolutePosition()) - FVector2f(Node->NodePosX, Node->NodePosY) * ZoomFactor;
		}
	}
	if (!GraphOrigin.IsSet())
	{
		return;
	}
	ScreenOrigin = *GraphOrigin;

	const FLinearColor BaseColor = FStyle::Color("GraphWire");
	const FLinearColor RelatedColor = FStyle::Color("GraphWireRelated");
	const FLinearColor SelectedColor = FStyle::Color("SelectRing");
	const bool bTransitionSelected = SelectedTransition.IsValid();
	const bool bAnySelection = !SelectedStates.IsEmpty() || bTransitionSelected;
	for (int32 WireIndex = 0; WireIndex < Graph->Wires.Num(); ++WireIndex)
	{
		const FStateTreeUXGraphWire& Wire = Graph->Wires[WireIndex];
		if (Wire.Points.Num() < 2)
		{
			continue;
		}

		// Subdued on selection, not removed: unrelated wires drop back so the selected state's flow, or the selected
		// transition's wire, stands out
		const int32 SelectedPip = bTransitionSelected ? Wire.TransitionIDs.IndexOfByKey(SelectedTransition) : INDEX_NONE;
		const bool bSelectedWire = SelectedPip != INDEX_NONE;
		const bool bHovered = Graph->HoveredWire == WireIndex;
		const bool bRelated = bSelectedWire || (!bTransitionSelected && bAnySelection && IsRelatedToSelection(Wire.Source.Get(), Wire.Target.Get()));
		const bool bMuted = bAnySelection && !bRelated && !bHovered;
		const FLinearColor WireColor = bSelectedWire ? SelectedColor : bRelated ? RelatedColor : bHovered ? FLinearColor::White : BaseColor;
		const FLinearColor Color = WireColor.CopyWithNewOpacity(bMuted ? MutedWireOpacity : 1.0f);
		const float Thickness = bSelectedWire ? 4.0f : bHovered ? 2.6f : WireThickness;

		if (bSelectedWire)
		{
			// A soft glow under the selected wire, as the design's drop shadow does
			DrawLine(Wire.Points, SelectedColor.CopyWithNewOpacity(0.25f), WireLayerID, 9.0f);
		}

		// The pieces are the wire already cut at its crossings (and, with arrows, behind each chevron group)
		const bool bChevrons = Graph->bShowArrows && !Wire.ChevronPieces.IsEmpty();
		const TArray<TArray<FVector2D>>& Pieces = bChevrons ? Wire.ChevronPieces : Wire.Pieces;
		if (Pieces.IsEmpty())
		{
			DrawLine(Wire.Points, Color, WireLayerID, Thickness);
		}
		for (const TArray<FVector2D>& Piece : Pieces)
		{
			DrawLine(Piece, Color, WireLayerID, Thickness);
		}
		if (bChevrons)
		{
			for (const TArray<FVector2D>& Mark : Wire.ChevronMarks)
			{
				DrawLine(Mark, Color, WireLayerID, Thickness);
			}
		}
		DrawArrowhead(Wire.Points, Color, bSelectedWire ? 12.0 / 7.0 : 1.0);
		const int32 EmphasisedPip = bSelectedWire ? SelectedPip : (bHovered ? Graph->HoveredPip : INDEX_NONE);
		DrawPips(Wire.Pips, Wire.PriorityNumbers, WireColor.CopyWithNewOpacity(bMuted ? MutedPipOpacity : 1.0f), EmphasisedPip, bSelectedWire ? SelectedColor : FLinearColor::White);
	}
}

FVector2f FStateTreeUXConnectionDrawingPolicy::ToScreen(const FVector2D& GraphPoint) const
{
	return ScreenOrigin + FVector2f(GraphPoint) * ZoomFactor;
}

void FStateTreeUXConnectionDrawingPolicy::DrawLine(TConstArrayView<FVector2D> GraphPoints, const FLinearColor& Color, int32 LayerId, float Thickness)
{
	if (GraphPoints.Num() < 2)
	{
		return;
	}
	TArray<FVector2f> ScreenPoints;
	ScreenPoints.Reserve(GraphPoints.Num());
	for (const FVector2D& Point : GraphPoints)
	{
		ScreenPoints.Add(ToScreen(Point));
	}
	FSlateDrawElement::MakeLines(DrawElementsList, LayerId, FPaintGeometry(), ScreenPoints, ESlateDrawEffect::None, Color, true, FMath::Max(1.0f, Thickness * ZoomFactor));
}

void FStateTreeUXConnectionDrawingPolicy::DrawArrowhead(TConstArrayView<FVector2D> Points, const FLinearColor& Color, double Scale)
{
	using namespace ConnectionDrawingPrivate;

	// Oriented along the last leg, whichever face the wire arrives on
	FVector2D Direction = FVector2D::ZeroVector;
	for (int32 Index = Points.Num() - 1; Index > 0 && Direction.IsZero(); --Index)
	{
		Direction = (Points[Index] - Points[Index - 1]).GetSafeNormal();
	}
	if (Direction.IsZero())
	{
		return;
	}
	const FVector2D End = Points.Last();
	const FVector2D Across(-Direction.Y, Direction.X);
	const FVector2D Base = End - Direction * (ArrowBaseBack * Scale);
	const FVector2f Corners[3] = { ToScreen(End + Direction * (ArrowTipPast * Scale)), ToScreen(Base + Across * (ArrowHalfWidth * Scale)), ToScreen(Base - Across * (ArrowHalfWidth * Scale)) };

	// Filled from one-pixel rows, the technique the pips use, since rounded-box brushes wash over the graph; each row
	// spans where its middle line cuts the triangle's edges
	const float Top = FMath::FloorToFloat(FMath::Min3(Corners[0].Y, Corners[1].Y, Corners[2].Y));
	const float Bottom = FMath::CeilToFloat(FMath::Max3(Corners[0].Y, Corners[1].Y, Corners[2].Y));
	for (float RowY = Top; RowY < Bottom; RowY += 1.0f)
	{
		const float Middle = RowY + 0.5f;
		float Left = TNumericLimits<float>::Max();
		float Right = TNumericLimits<float>::Lowest();
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const FVector2f& A = Corners[Edge];
			const FVector2f& B = Corners[(Edge + 1) % 3];
			if ((A.Y <= Middle && B.Y > Middle) || (B.Y <= Middle && A.Y > Middle))
			{
				const float X = A.X + (Middle - A.Y) * (B.X - A.X) / (B.Y - A.Y);
				Left = FMath::Min(Left, X);
				Right = FMath::Max(Right, X);
			}
		}
		if (Right > Left)
		{
			FSlateDrawElement::MakeBox(DrawElementsList, ArrowLayerID, FPaintGeometry(FVector2f(Left, RowY), FVector2f(Right - Left, 1.0f), 1.0f), FStyle::SolidBrush(), ESlateDrawEffect::None, Color);
		}
	}

	// An anti-aliased outline smooths the rows' stepped edges
	TArray<FVector2f> Outline({ Corners[0], Corners[1], Corners[2], Corners[0] });
	FSlateDrawElement::MakeLines(DrawElementsList, ArrowLayerID, FPaintGeometry(), Outline, ESlateDrawEffect::None, Color, true, 1.0f);
}

void FStateTreeUXConnectionDrawingPolicy::DrawPips(TConstArrayView<FVector2D> Centres, const TArray<int32>& PriorityNumbers, const FLinearColor& Color, int32 EmphasisedPip, const FLinearColor& EmphasisColor)
{
	const float Radius = static_cast<float>(WireGeometry::PipRadius) * ZoomFactor;
	// The number is set at graph size in a geometry scaled by the zoom, so it stays legible and centred at any zoom
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", 7);
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	for (int32 Index = 0; Index < Centres.Num() && Index < PriorityNumbers.Num(); ++Index)
	{
		const FVector2f Centre = ToScreen(Centres[Index]);
		// Rounded-box brushes wash over anything drawn inside them whatever its layer, so a pip is drawn from plain
		// pieces: a disc of one-pixel rows, a ring of line segments, then the number on top
		for (float RowY = -Radius; RowY < Radius; RowY += 1.0f)
		{
			const float RowMiddle = RowY + 0.5f;
			const float HalfWidth = FMath::Sqrt(FMath::Max(0.0f, Radius * Radius - RowMiddle * RowMiddle));
			FSlateDrawElement::MakeBox(DrawElementsList, ArrowLayerID + 3, FPaintGeometry(Centre + FVector2f(-HalfWidth, RowY), FVector2f(HalfWidth * 2.0f, 1.0f), 1.0f), FStyle::SolidBrush(), ESlateDrawEffect::None, FStyle::Color("GraphPipFill").CopyWithNewOpacity(Color.A));
		}
		TArray<FVector2f> Ring;
		constexpr int32 RingSegments = 24;
		for (int32 Segment = 0; Segment <= RingSegments; ++Segment)
		{
			const float Angle = 2.0f * UE_PI * Segment / RingSegments;
			Ring.Add(Centre + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * (Radius - 0.5f));
		}
		const bool bEmphasised = Index == EmphasisedPip;
		FSlateDrawElement::MakeLines(DrawElementsList, ArrowLayerID + 4, FPaintGeometry(), Ring, ESlateDrawEffect::None, bEmphasised ? EmphasisColor : Color, true, FMath::Max(1.0f, (bEmphasised ? 2.6f : ConnectionDrawingPrivate::PipStroke) * ZoomFactor));

		const FString Number = FString::FromInt(PriorityNumbers[Index]);
		// The number sits above the fill with room around it, centred by its measured size
		const FVector2f TextSize = FontMeasure->Measure(Number, Font);
		const FVector2f TextBox = (TextSize + FVector2f(8.0f, 4.0f)) * ZoomFactor;
		FSlateDrawElement::MakeText(DrawElementsList, ArrowLayerID + 5, FPaintGeometry(Centre - TextSize * (ZoomFactor * 0.5f), TextBox, ZoomFactor), Number, Font, ESlateDrawEffect::None, FStyle::Color("GraphPipText").CopyWithNewOpacity(Color.A));
	}
}

bool FStateTreeUXConnectionDrawingPolicy::IsRelatedToSelection(const UStateTreeState* Source, const UStateTreeState* Target) const
{
	auto IsInSelectedSubtree = [this](const UStateTreeState* State)
	{
		for (const UStateTreeState* Current = State; Current; Current = Current->Parent)
		{
			if (SelectedStates.Contains(Current))
			{
				return true;
			}
		}
		return false;
	};
	return IsInSelectedSubtree(Source) || IsInSelectedSubtree(Target);
}
}
