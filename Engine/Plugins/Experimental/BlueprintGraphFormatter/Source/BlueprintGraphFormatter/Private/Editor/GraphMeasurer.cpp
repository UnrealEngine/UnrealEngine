// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintGraphFormatterApi.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphEditor.h"
#include "Layout/GraphSnapshot.h"
#include "Layout/GraphSnapshotBuilder.h"
#include "SlateGraphGeometryProvider.h"

TArray<FBlueprintGraphNodeLayout> FBlueprintGraphFormatterApi::MeasureGraph(UEdGraph* Graph)
{
	TArray<FBlueprintGraphNodeLayout> Layouts;
	if (!Graph)
	{
		return Layouts;
	}

	SGraphPanel* Panel = nullptr;
	if (FSlateApplication::IsInitialized())
	{
		const TSharedPtr<SGraphEditor> GraphEditor = SGraphEditor::FindGraphEditorForGraph(Graph);
		Panel = GraphEditor.IsValid() ? GraphEditor->GetGraphPanel() : nullptr;
	}

	FSlateGraphGeometryProvider Geometry(Panel);
	FGraphSnapshot Snapshot;
	FGraphSnapshotBuilder::Build(Graph, TSet<UEdGraphNode*>(), Geometry, Snapshot);

	Layouts.Reserve(Snapshot.Nodes.Num());
	for (int32 NodeIndex = 0; NodeIndex < Snapshot.Nodes.Num(); ++NodeIndex)
	{
		const FFormatNode& Node = Snapshot.Nodes[NodeIndex];
		UEdGraphNode* SourceNode = Snapshot.SourceNodes[NodeIndex].Get();
		if (!SourceNode)
		{
			continue;
		}

		FBlueprintGraphNodeLayout& Layout = Layouts.AddDefaulted_GetRef();
		Layout.Node = SourceNode;
		Layout.Position = FIntPoint(SourceNode->NodePosX, SourceNode->NodePosY);
		Layout.Size = FVector2D(Node.Size);
		Layout.CommentTitleBarHeight = Node.TitleBarHeight;
		// The snapshot measures a comment box's bubble whether or not it shows, since a format may turn it on.
		Layout.BubbleHeight = Node.Kind == EFormatNodeKind::Comment && !Node.bBubbleVisible ? 0.0f : Node.BubbleHeight;
		Layout.bEstimated = Node.bUsedHeuristicGeometry;

		// Ids count every pin that is not hidden, the way BlueprintToolset numbers them. The snapshot also treats a
		// collapsed advanced pin as hidden: it keeps its id here but is not drawn, so it gets no entry.
		int32 Inputs = 0;
		int32 Outputs = 0;
		for (int32 PinIndex : Node.Pins)
		{
			const FFormatPin& Pin = Snapshot.Pins[PinIndex];
			const UEdGraphPin* SourcePin = Snapshot.SourcePins[PinIndex];
			if (!SourcePin || SourcePin->bHidden)
			{
				continue;
			}
			const int32 IndexId = Pin.bOutput ? Outputs++ : Inputs++;
			if (Pin.bHidden)
			{
				continue;
			}
			FBlueprintGraphPinLayout& PinLayout = Layout.Pins.AddDefaulted_GetRef();
			PinLayout.Name = SourcePin->PinName.ToString();
			PinLayout.IndexId = IndexId;
			PinLayout.Direction = SourcePin->Direction;
			PinLayout.AttachPoint = FVector2D(Pin.Offset);
		}
	}
	return Layouts;
}
