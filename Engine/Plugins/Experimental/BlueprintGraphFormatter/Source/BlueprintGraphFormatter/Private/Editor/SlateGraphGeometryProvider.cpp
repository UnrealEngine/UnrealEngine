// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlateGraphGeometryProvider.h"

#include "BlueprintGraphFormatterLog.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphEditor.h"
#include "K2Node_Knot.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/ArrangedWidget.h"
#include "Misc/App.h"
#include "NodeFactory.h"
#include "SGraphNode.h"
#include "SGraphPanel.h"
#include "SGraphPin.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	/** Arranges the widget tree from the node down and records where every descendant landed. */
	void CollectGeometries(const TSharedRef<SWidget>& Widget, const FGeometry& Geometry, TMap<const SWidget*, FGeometry>& Out)
	{
		Out.Add(&Widget.Get(), Geometry);
		FArrangedChildren Children(EVisibility::All);
		Widget->ArrangeChildren(Geometry, Children);
		for (int32 i = 0; i < Children.Num(); ++i)
		{
			const FArrangedWidget& Child = Children[i];
			CollectGeometries(Child.Widget, Child.Geometry, Out);
		}
	}
}

TOptional<TPair<FVector2f, FVector2f>> FSlateGraphGeometryProvider::KnotGeometry;

bool FSlateGraphGeometryProvider::IsZoomedOut() const
{
	// Zoomed out, the panel's widgets lay out in low detail and do not describe the 1:1 layout.
	return Panel && Panel->GetCurrentLOD() <= EGraphRenderingLOD::LowDetail;
}

bool FSlateGraphGeometryProvider::ShouldUsePanelWidgets() const
{
	// The panel's widgets only matter when it draws something a plain widget does not: hidden pins, and only while
	// zoomed in. Every other graph is measured on off screen widgets, so its result does not depend on zoom.
	return Panel && !IsZoomedOut() && Panel->GetPinVisibility() != SGraphEditor::Pin_Show;
}

const FSlateGraphGeometryProvider::FMeasuredNode* FSlateGraphGeometryProvider::Measure(const UEdGraphNode* Node)
{
	if (!Node)
	{
		return nullptr;
	}
	if (const FMeasuredNode* Known = Measured.Find(Node->NodeGuid))
	{
		return Known->Widget.IsValid() ? Known : nullptr;
	}
	FMeasuredNode& Entry = Measured.Add(Node->NodeGuid);
	if (ShouldUsePanelWidgets())
	{
		Entry.Widget = Panel->GetNodeWidgetFromGuid(Node->NodeGuid);
	}
	// Build the node's widget off screen and measure that. The panel's own widgets change with zoom (low detail
	// hides parts) and with a stale layout, which made the same graph format differently from press to press.
	// Comments and reroutes are built too: a comment's title bar height sets the padding of every box, and a
	// reroute's real size decides the room it takes in a block; estimates there made headless differ from the key.
	if (!Entry.Widget.IsValid() && FSlateApplication::IsInitialized() && FApp::CanEverRender())
	{
		Entry.Widget = FNodeFactory::CreateNodeWidget(const_cast<UEdGraphNode*>(Node));
	}
	if (!Entry.Widget.IsValid())
	{
		return nullptr;
	}
	// The frame only refreshes widgets on screen, at that frame's zoom; one fresh prepass per node measures it now.
	Entry.Widget->SlatePrepass(1.0f);
	const FGeometry Root = FGeometry::MakeRoot(Entry.Widget->GetDesiredSize(), FSlateLayoutTransform());
	CollectGeometries(Entry.Widget.ToSharedRef(), Root, Entry.Geometries);
	RememberKnotGeometry(Node, Entry);
	return &Entry;
}

void FSlateGraphGeometryProvider::RememberKnotGeometry(const UEdGraphNode* Node, const FMeasuredNode& Entry)
{
	const UK2Node_Knot* Knot = Cast<UK2Node_Knot>(Node);
	if (!Knot || !Knot->GetInputPin())
	{
		return;
	}
	const FVector2f Size(Entry.Widget->GetDesiredSize());
	const TSharedPtr<SGraphPin> PinWidget = Entry.Widget->FindWidgetForPin(Knot->GetInputPin());
	const FGeometry* PinGeometry = PinWidget.IsValid() ? Entry.Geometries.Find(PinWidget.Get()) : nullptr;
	if (Size.GetMax() <= 0.001f || !PinGeometry)
	{
		return;
	}
	// A reroute's wires meet at its horizontal center, on the pin's row.
	const FVector2f PinOffset(Size.X * 0.5f, PinGeometry->GetAbsolutePosition().Y + PinGeometry->GetLocalSize().Y * 0.5f);
	KnotGeometry = TPair<FVector2f, FVector2f>(Size, PinOffset);
}

bool FSlateGraphGeometryProvider::GetKnotGeometry(FVector2f& OutSize, FVector2f& OutPinOffset)
{
	// A graph with no reroute has given nothing to measure yet, so a reroute is built for the purpose: the first press
	// then plans with the real pin row instead of the estimate, and the second press finds nothing to move.
	if (!KnotGeometry.IsSet() && FSlateApplication::IsInitialized() && FApp::CanEverRender())
	{
		UEdGraph* Scratch = NewObject<UEdGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		Scratch->Schema = UEdGraphSchema_K2::StaticClass();
		UK2Node_Knot* Knot = NewObject<UK2Node_Knot>(Scratch, NAME_None, RF_Transient);
		Knot->CreateNewGuid();
		Scratch->AddNode(Knot, false, false);
		Knot->AllocateDefaultPins();
		Measure(Knot);
	}
	if (!KnotGeometry.IsSet())
	{
		return false;
	}
	OutSize = KnotGeometry->Key;
	OutPinOffset = KnotGeometry->Value;
	return true;
}

bool FSlateGraphGeometryProvider::GetNodeSize(const UEdGraphNode* Node, FVector2f& OutSize)
{
	const FMeasuredNode* Entry = Measure(Node);
	if (!Entry)
	{
		return false;
	}
	const FVector2f Size(Entry->Widget->GetDesiredSize());
	if (Size.GetMax() <= 0.001f)
	{
		return false;
	}
	OutSize = Size;
	return true;
}

bool FSlateGraphGeometryProvider::GetPinOffset(const UEdGraphPin* Pin, FVector2f& OutOffset)
{
	if (!Pin)
	{
		return false;
	}
	const FMeasuredNode* Entry = Measure(Pin->GetOwningNode());
	if (!Entry)
	{
		return false;
	}
	const TSharedPtr<SGraphPin> PinWidget = Entry->Widget->FindWidgetForPin(const_cast<UEdGraphPin*>(Pin));
	if (!PinWidget.IsValid())
	{
		return false;
	}
	// The offset the pin caches is written on tick, only for drawn pins and at that frame's zoom; the fresh
	// arrangement is current for every pin.
	const FGeometry* PinGeometry = Entry->Geometries.Find(PinWidget.Get());
	if (!PinGeometry)
	{
		return false;
	}
	// Same convention as the drawn offset: pin left edge, vertical center.
	const FVector2f TopLeft(PinGeometry->GetAbsolutePosition());
	OutOffset = TopLeft + FVector2f(0.f, PinGeometry->GetLocalSize().Y * 0.5f);
	return true;
}

bool FSlateGraphGeometryProvider::GetCommentTitleBarHeight(const UEdGraphNode_Comment* Comment, float& OutHeight)
{
	const FMeasuredNode* Entry = Measure(Comment);
	if (!Entry)
	{
		return false;
	}
	// For comment widgets the marquee size is the title bar: full width by title height.
	const float Height = Entry->Widget->GetDesiredSizeForMarquee2f().Y;
	if (Height <= 0.001f)
	{
		return false;
	}
	OutHeight = Height;
	return true;
}

TFunction<float(float)> FSlateGraphGeometryProvider::MakeCommentTitleHeightFunction(const UEdGraphNode_Comment* Comment, float MeasuredHeight)
{
	if (!Comment || !FSlateApplication::IsInitialized())
	{
		return nullptr;
	}
	// The title wraps at the box width, so a box that gets narrower grows a taller title. Wrapped text height is
	// measured on a scratch text block with the title's own style; the measured widget's height calibrates
	// everything the scratch block does not draw.
	FInlineEditableTextBlockStyle Style = FAppStyle::Get().GetWidgetStyle<FInlineEditableTextBlockStyle>("Graph.CommentBlock.TitleInlineEditableText");
	// SGraphNodeComment draws the title at the comment's own font size.
	Style.TextStyle.Font.Size = static_cast<float>(Comment->GetFontSize());
	const FString Title = Comment->NodeComment;
	// The comment widget wraps its title this far inside the box edge.
	constexpr float WrapInset = 32.f;
	const auto TextHeight = [Style, Title](float BoxWidth)
	{
		const TSharedRef<STextBlock> Text = SNew(STextBlock)
			.Text(FText::FromString(Title))
			.TextStyle(&Style.TextStyle)
			.WrapTextAt(FMath::Max(1.f, BoxWidth - WrapInset));
		Text->SlatePrepass(1.f);
		return Text->GetDesiredSize().Y;
	};
	// An off screen comment widget has never been ticked, so its title bar measures the title on one line whatever
	// the box width; a panel widget measures it wrapped. The calibration takes whichever reading leaves the bar's
	// own padding, a small non-negative amount, so the function stays exact in both cases.
	const float OneLine = TextHeight(1.0e6f);
	const float ChromeWrapped = MeasuredHeight - TextHeight(static_cast<float>(Comment->NodeWidth));
	const float ChromeUnwrapped = MeasuredHeight - OneLine;
	const auto IsPadding = [](float Value) { return Value >= 0.f && Value <= 64.f; };
	const float Chrome = IsPadding(ChromeWrapped) ? ChromeWrapped : (IsPadding(ChromeUnwrapped) ? ChromeUnwrapped : FMath::Max(0.f, ChromeUnwrapped));
	UE_LOGF(LogBlueprintGraphFormatter, Verbose, "Comment title calibration '%ls': measured %.1f at width %d, wrapped text %.1f, one line %.1f, chrome %.1f.",
		*Comment->NodeComment.Left(24), MeasuredHeight, Comment->NodeWidth, TextHeight(static_cast<float>(Comment->NodeWidth)), OneLine, Chrome);
	return [TextHeight, Chrome](float BoxWidth)
	{
		return FMath::Max(0.f, Chrome + TextHeight(BoxWidth));
	};
}

bool FSlateGraphGeometryProvider::GetCommentBubbleHeight(const UEdGraphNode_Comment* Comment, float& OutHeight)
{
	if (!Comment || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	// The bubble's text box does not wrap: one line per line of the comment, in the bubble's own text style.
	const FEditableTextBoxStyle& BoxStyle = FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("Graph.CommentBubble.EditableText");
	const TSharedRef<STextBlock> Text = SNew(STextBlock)
		.Text(FText::FromString(Comment->NodeComment))
		.TextStyle(&BoxStyle.TextStyle);
	Text->SlatePrepass(1.f);
	// Around the text: the box padding, the bubble margin, and the arrow SCommentBubble draws toward the comment.
	constexpr float BubbleArrowHeight = 8.f;
	const FMargin BubbleMargin = FAppStyle::GetMargin(TEXT("Graph.Node.Comment.BubbleWidgetMargin"));
	OutHeight = Text->GetDesiredSize().Y + BoxStyle.Padding.GetTotalSpaceAlong<Orient_Vertical>() + BubbleMargin.GetTotalSpaceAlong<Orient_Vertical>() + BubbleArrowHeight;
	return OutHeight > 0.f;
}

bool FSlateGraphGeometryProvider::GetNodeBubbleHeight(const UEdGraphNode* Node, float& OutHeight)
{
	const FMeasuredNode* Entry = Measure(Node);
	if (!Entry)
	{
		return false;
	}
	// The bubble is a child widget that hangs above the node by its own desired height, arrow included.
	static const FName BubbleType(TEXT("SCommentBubble"));
	for (const TPair<const SWidget*, FGeometry>& Pair : Entry->Geometries)
	{
		if (Pair.Key->GetType() == BubbleType)
		{
			const float Height = Pair.Key->GetDesiredSize().Y;
			if (Height > 0.001f)
			{
				OutHeight = Height;
				return true;
			}
		}
	}
	return false;
}
