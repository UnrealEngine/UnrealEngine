// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimTree/UAFAnimTreeGraphEditorUtils.h"

#include "AnimNode/UAFAnimTreeEdGraph.h"
#include "AnimNode/UAFAnimTreeEdGraphNode.h"
#include "AnimNode/UAFAnimTreeEdGraphOutputNode.h"
#include "AssetRegistry/AssetData.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "Editor/AssetReferenceFilter.h"
#include "Misc/PackageName.h"
#include "Misc/StringOutputDevice.h"
#include "SGraphNode.h"
#include "SNodePanel.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAFAnimNodeDescFactory.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define LOCTEXT_NAMESPACE "UAFAnimTreeGraphEditorUtils"

namespace UE::UAF::AnimNodeEditor::AnimTreeGraph
{
	using UncookedOnly::AnimTreeGraph::BuildNodesFromDesc;
	using UncookedOnly::AnimTreeGraph::BuildNodesFromDescEx;
	using UncookedOnly::AnimTreeGraph::CanReferenceAsset;
	using UncookedOnly::AnimTreeGraph::CreateNodeForAsset;
	using UncookedOnly::AnimTreeGraph::FUAFAnimNodeDescFactoryBridge;
	using UncookedOnly::AnimTreeGraph::MakeGraphReferenceFilter;
	using UncookedOnly::AnimTreeGraph::SelectNodes;

	namespace Private
	{
		// Clearance left between neighbouring nodes for auto layout
		static constexpr float ColumnGap = 60.0f;
		static constexpr float RowGap = 40.0f;

		// Estimated Node size for autolayout when nodes haven't been rendered
		static constexpr float EstimatedNodeWidth = 320.0f;
		static constexpr float EstimatedNodeHeight = 120.0f;

		// Frames the re-measure pass waits for widgets to turn up before settling for the estimated positions.
		static constexpr int32 MaxRemeasureFrames = 10;

		/** Child nodes feeding Node, in pin order. */
		static void GatherChildNodes(const UEdGraphNode& Node, TArray<UUAFAnimTreeEdGraphNode*>& OutChildren)
		{
			OutChildren.Reset();

			for (const UEdGraphPin* Pin : Node.Pins)
			{
				if (Pin == nullptr || Pin->Direction != EGPD_Input || Pin->LinkedTo.IsEmpty())
				{
					continue;
				}

				if (const UEdGraphPin* LinkedPin = Pin->LinkedTo[0])
				{
					if (UUAFAnimTreeEdGraphNode* ChildNode = Cast<UUAFAnimTreeEdGraphNode>(LinkedPin->GetOwningNodeUnchecked()))
					{
						OutChildren.Add(ChildNode);
					}
				}
			}
		}

		/**
		 * A node's size as it is drawn, or an estimate when it has no widget to measure yet.
		 */
		static FVector2f GetNodeSize(const UEdGraphNode& Node, bool& bOutMeasured)
		{
			if (const TSharedPtr<SGraphNode> NodeWidget = Node.DEPRECATED_NodeWidget.Pin())
			{
				const FVector2f DrawnSize = FVector2f(NodeWidget->GetDesiredSize());

				// A widget that exists but has not been through a Slate prepass yet measures zero.
				if (DrawnSize.X > 0.0f && DrawnSize.Y > 0.0f)
				{
					bOutMeasured = true;
					return DrawnSize;
				}
			}

			bOutMeasured = false;
			return FVector2f(EstimatedNodeWidth, EstimatedNodeHeight);
		}

		/** What the layout worked out about one node before it committed any positions. */
		struct FPlacedNode
		{
			/** Distance from the root, which is the column the node lands in. */
			int32 Depth = 0;

			FVector2f Size = FVector2f::ZeroVector;

			/** False when Size is an estimate, which means the layout is worth running again once the node is drawn. */
			bool bMeasured = false;
		};

		struct FLayoutContext
		{
			TMap<UEdGraphNode*, FPlacedNode> PlacedNodes;
		};

		/**
		 * Places Node's subtree with the top of its band at Top, giving every node in it its Y. Returns the band's height.
		 *
		 * Each child subtree takes a contiguous band of rows sized to the whole subtree, and the next child starts below
		 * all of the previous child's band, so sibling subtrees never interleave. The node itself sits level with the top
		 * of its first child's band, so its first input pin runs straight across to what feeds it.
		 * 
		 */
		static float PlaceSubtree(UEdGraphNode& Node, int32 Depth, float Top, FLayoutContext& Context)
		{
			// A node reachable twice - fan-out is a compile error, but a migrated or pasted graph can contain it - keeps
			// its first placement and adds no height to the second parent's band.
			if (Context.PlacedNodes.Contains(&Node))
			{
				return 0.0f;
			}

			bool bMeasured = false;
			const FVector2f Size = GetNodeSize(Node, bMeasured);
			Context.PlacedNodes.Add(&Node, FPlacedNode{ Depth, Size, bMeasured });

			TArray<UUAFAnimTreeEdGraphNode*> Children;
			GatherChildNodes(Node, Children);

			float ChildrenHeight = 0.0f;
			for (UUAFAnimTreeEdGraphNode* Child : Children)
			{
				const float ChildHeight = PlaceSubtree(*Child, Depth + 1, Top + ChildrenHeight, Context);
				if (ChildHeight > 0.0f)
				{
					ChildrenHeight += ChildHeight + RowGap;
				}
			}
			if (ChildrenHeight > 0.0f)
			{
				// The loop leaves a gap after the last band, which is clearance this band does not need to claim.
				ChildrenHeight -= RowGap;
			}

			Node.Modify();
			Node.NodePosY = FMath::RoundToInt(Top);

			// A node taller than everything feeding it is what sets its band's height, or the next sibling would overlap it.
			return FMath::Max(Size.Y, ChildrenHeight);
		}

		/**
		 * Gives every node its X, with each column's right edges aligned.
		 *
		 * Right edges because that is where the output pin sits, so poses always leave a column from the same line. A
		 * column is as wide as its widest node, which keeps one expanded node from spacing out the whole tree.
		 */
		static void PlaceColumns(const FLayoutContext& Context)
		{
			TMap<int32, float> ColumnWidths;
			int32 MaxDepth = 0;
			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				float& ColumnWidth = ColumnWidths.FindOrAdd(Placed.Value.Depth, 0.0f);
				ColumnWidth = FMath::Max(ColumnWidth, Placed.Value.Size.X);
				MaxDepth = FMath::Max(MaxDepth, Placed.Value.Depth);
			}

			// Depth grows leftwards: depth 0 is the root, on the right hand side of the tree.
			TArray<float> ColumnRightEdges;
			ColumnRightEdges.Reserve(MaxDepth + 1);

			float RightEdge = 0.0f;
			for (int32 Depth = 0; Depth <= MaxDepth; ++Depth)
			{
				ColumnRightEdges.Add(RightEdge);
				RightEdge -= ColumnWidths.FindRef(Depth) + ColumnGap;
			}

			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				Placed.Key->NodePosX = FMath::RoundToInt(ColumnRightEdges[Placed.Value.Depth] - Placed.Value.Size.X);
			}
		}

		/** Shifts every node the layout pass touched so Root ends up at the given position. */
		static void TranslateLayout(const FLayoutContext& Context, const UEdGraphNode& Root, int32 RootPosX, int32 RootPosY)
		{
			const int32 OffsetX = RootPosX - Root.NodePosX;
			const int32 OffsetY = RootPosY - Root.NodePosY;

			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				Placed.Key->NodePosX += OffsetX;
				Placed.Key->NodePosY += OffsetY;
			}
		}

		/**
		 * Arranges everything feeding Root, leaving Root itself where it is.
		 *
		 * @return true if every node placed could be measured, false if any of them had to be estimated.
		 * 
		 * TODO: AutoLayout code needs to be refactored and cleaned up:
		 *  issues:
		 *     the way nodes without sizes are handled is not great
		 *     delayed retriggering of layout doesn't transact, so might not be easily undoable
		 *     it's generally messy generated code
		 * 
		 */
		static bool LayoutFrom(UEdGraphNode& Root)
		{
			const int32 RootPosX = Root.NodePosX;
			const int32 RootPosY = Root.NodePosY;

			FLayoutContext Context;
			PlaceSubtree(Root, 0, /*Top*/ 0.0f, Context);
			PlaceColumns(Context);
			TranslateLayout(Context, Root, RootPosX, RootPosY);

			for (const TPair<UEdGraphNode*, FPlacedNode>& Placed : Context.PlacedNodes)
			{
				if (!Placed.Value.bMeasured)
				{
					return false;
				}
			}

			return true;
		}

		/**
		 * Runs the layout again on later frames, until the nodes it placed have been drawn and can be measured.
		 *
		 * A node the caller has only just created has no widget yet, so the first pass can do no better than estimate
		 * its size. Widgets appear a frame after the graph is notified and Slate takes another to measure them, so this
		 * keeps retrying and settles for the estimated positions if they never turn up. No notify is needed once they
		 * move: SNodePanel reads node positions afresh every time it arranges.
		 */
		static void ScheduleRemeasuredLayout(UEdGraphNode& Root)
		{
			// todo: look into using a widget specific ticker that only ticks on widget visibility
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[WeakRoot = TWeakObjectPtr<UEdGraphNode>(&Root), FramesLeft = MaxRemeasureFrames](float) mutable
				{
					UEdGraphNode* RootNode = WeakRoot.Get();
					if (RootNode == nullptr || RootNode->GetGraph() == nullptr)
					{
						return false;
					}

					--FramesLeft;
					return !LayoutFrom(*RootNode) && FramesLeft > 0;
				}));
		}

		/** Parses PastedText as an FUAFAnimNodeDescEx, as the details panel writes it when copying that property. */
		static bool TryParseDescEx(const FString& PastedText, FUAFAnimNodeDescEx& OutDescEx)
		{
			// Struct text is parenthesised. Checking first keeps ImportText from logging about obviously wrong input.
			const FString Trimmed = PastedText.TrimStartAndEnd();
			if (!Trimmed.StartsWith(TEXT("(")))
			{
				return false;
			}

			FStringOutputDevice Errors;
			const TCHAR* Buffer = *Trimmed;
			FUAFAnimNodeDescEx::StaticStruct()->ImportText(Buffer, &OutDescEx, nullptr, PPF_None, &Errors, FUAFAnimNodeDescEx::StaticStruct()->GetName());

			return Errors.IsEmpty() && OutDescEx.Get().IsValid();
		}

		/** Parses PastedText as a bare descriptor, the form FInstancedStruct exports: /Script/Module.Struct(...). */
		static TInstancedStruct<FUAFAnimNodeDesc> TryParseDesc(const FString& PastedText)
		{
			TInstancedStruct<FUAFAnimNodeDesc> Result;

			const FString Trimmed = PastedText.TrimStartAndEnd();
			if (!Trimmed.StartsWith(TEXT("/Script/")))
			{
				return Result;
			}

			FStringOutputDevice Errors;
			FInstancedStruct Parsed;
			const TCHAR* Buffer = *Trimmed;
			FInstancedStruct::StaticStruct()->ImportText(Buffer, &Parsed, nullptr, PPF_None, &Errors, FInstancedStruct::StaticStruct()->GetName());

			const UScriptStruct* ParsedStruct = Parsed.GetScriptStruct();
			if (!Errors.IsEmpty() || ParsedStruct == nullptr || !ParsedStruct->IsChildOf(FUAFAnimNodeDesc::StaticStruct()))
			{
				return Result;
			}

			Result.InitializeAsScriptStruct(ParsedStruct, Parsed.GetMemory());
			return Result;
		}

		/**
		 * Resolves PastedText as asset references. Copying an object property or a content browser entry gives
		 * Class'/Game/Path.Asset', one per line, which ExportTextPathToObjectPath reduces to a plain object path.
		 *
		 * Assets the graph's owning asset may not legally reference are skipped, so pasting an asset reaches exactly
		 * what dropping one does - see GatherDroppableAssets in the schema, which applies the same filter.
		 */
		static void ResolvePastedAssets(const UEdGraph& Graph, const FString& PastedText, TArray<UObject*>& OutAssets)
		{
			TArray<FString> Lines;
			PastedText.ParseIntoArrayLines(Lines);

			const TSharedPtr<IAssetReferenceFilter> ReferenceFilter = MakeGraphReferenceFilter(&Graph);

			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.IsEmpty())
				{
					continue;
				}

				const FString ObjectPath = FPackageName::ExportTextPathToObjectPath(Trimmed);
				if (!FPackageName::IsValidObjectPath(ObjectPath))
				{
					continue;
				}

				// Only load once the path looks plausible: pasting arbitrary text should not hit the asset registry.
				if (UObject* Asset = FSoftObjectPath(ObjectPath).TryLoad())
				{
					if (CanReferenceAsset(ReferenceFilter, FAssetData(Asset))
						&& FUAFAnimNodeDescFactoryBridge::CanMakeNodeFromAsset(Asset))
					{
						OutAssets.Add(Asset);
					}
				}
			}
		}
	}

	bool SetNodeAsset(UUAFAnimTreeEdGraphNode& Node, UObject* Asset)
	{
		const TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Desc = FUAFAnimNodeDescFactoryBridge::MakeDesc(Asset, Node.NodeData);
		if (!Desc.IsValid())
		{
			// The node selector offers only assets that the factory allows, so a registered asset refused here has
			// registry data that is out of date, which the author needs to hear about. An unregistered asset makes no
			// node at all, so the refusal message does not apply to it
			if (Asset != nullptr && FUAFAnimNodeDataFactory::IsAssetRegistered(Asset->GetClass()))
			{
				// A graph node allows modifiers, see CreateUAFAnimNodeDescFromObjectWithSettings
				FUAFAnimNodeDataFactory::SpawnAssetRefusedNotification(Asset, FUAFAnimNodeDataFactory::FAssetFilterContext());
			}
			return false;
		}

		const bool bDescTypeChanged = Desc.GetScriptStruct() != Node.NodeData.GetScriptStruct();

		const FScopedTransaction Transaction(LOCTEXT("SetNodeAssetTransaction", "Set Node Asset"));
		Node.Modify();
		Node.NodeData = Desc;
		Node.SanitizeChildNodeEntries();

		// Only when the type changed, since a different type can declare different child node entries. Rebuilding pins
		// leaves the open panel holding widgets for pins that no longer exist, so it has to be told to rebuild too.
		if (bDescTypeChanged)
		{
			Node.ReconstructNode();

			if (UEdGraph* Graph = Node.GetGraph())
			{
				Graph->NotifyGraphChanged();
			}
		}

		Node.MarkGraphModifiedForCompile();

		return true;
	}

	FString ExportNodesToText(const TSet<UObject*>& Selection)
	{
		// The output node is not copyable, and neither is anything from another kind of graph, so filter first: passing
		// the raw selection would export the output node and then paste a second one in.
		TSet<UObject*> Copyable;
		Copyable.Reserve(Selection.Num());

		for (UObject* SelectedObject : Selection)
		{
			const UEdGraphNode* Node = Cast<UUAFAnimTreeEdGraphNode>(SelectedObject);
			if (Node != nullptr && Node->CanDuplicateNode())
			{
				Copyable.Add(SelectedObject);
			}
		}

		if (Copyable.IsEmpty())
		{
			return FString();
		}

		FString ExportedText;
		FEdGraphUtilities::ExportNodesToText(Copyable, ExportedText);
		return ExportedText;
	}

	bool CanPasteText(const UUAFAnimTreeEdGraph& Graph, const FString& PastedText)
	{
		if (PastedText.IsEmpty())
		{
			return false;
		}

		if (FEdGraphUtilities::CanImportNodesFromText(&Graph, PastedText))
		{
			return true;
		}

		FUAFAnimNodeDescEx DescEx;
		if (Private::TryParseDescEx(PastedText, DescEx))
		{
			return true;
		}

		if (Private::TryParseDesc(PastedText).IsValid())
		{
			return true;
		}

		TArray<UObject*> Assets;
		Private::ResolvePastedAssets(Graph, PastedText, Assets);
		return !Assets.IsEmpty();
	}

	FGraphBuildResult PasteText(UUAFAnimTreeEdGraph& Graph, const FVector2f& Location, const FString& PastedText)
	{
		FGraphBuildResult Result;

		if (FEdGraphUtilities::CanImportNodesFromText(&Graph, PastedText))
		{
			TSet<UEdGraphNode*> PastedNodes;
			FEdGraphUtilities::ImportNodesFromText(&Graph, PastedText, PastedNodes);

			FVector2f Center = FVector2f::ZeroVector;
			for (UEdGraphNode* PastedNode : PastedNodes)
			{
				Center += FVector2f(static_cast<float>(PastedNode->NodePosX), static_cast<float>(PastedNode->NodePosY));
			}
			if (!PastedNodes.IsEmpty())
			{
				Center /= static_cast<float>(PastedNodes.Num());
			}

			for (UEdGraphNode* PastedNode : PastedNodes)
			{
				// A fresh guid per node, or the copies collide with their originals.
				PastedNode->CreateNewGuid();
				PastedNode->NodePosX = FMath::RoundToInt(PastedNode->NodePosX - Center.X + Location.X);
				PastedNode->NodePosY = FMath::RoundToInt(PastedNode->NodePosY - Center.Y + Location.Y);
				PastedNode->SnapToGrid(SNodePanel::GetSnapGridSize());

				if (UUAFAnimTreeEdGraphNode* AnimNode = Cast<UUAFAnimTreeEdGraphNode>(PastedNode))
				{
					Result.CreatedNodes.Add(AnimNode);
					Result.RootNode = AnimNode;
				}
			}

			FEdGraphUtilities::PostProcessPastedNodes(PastedNodes);
			SelectNodes(Graph, Result.CreatedNodes);
			return Result;
		}

		// The descriptor paths build from scratch with no positions of their own, so they need laying out where the
		// user asked; the node path already carries relative positions and has been recentered above.
		bool bNeedsLayout = false;

		FUAFAnimNodeDescEx DescEx;
		if (Private::TryParseDescEx(PastedText, DescEx))
		{
			Result = BuildNodesFromDescEx(Graph, DescEx);
			bNeedsLayout = true;
		}
		else if (const TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Desc = Private::TryParseDesc(PastedText); Desc.IsValid())
		{
			Result = BuildNodesFromDesc(Graph, Desc);
			bNeedsLayout = true;
		}
		else
		{
			TArray<UObject*> Assets;
			Private::ResolvePastedAssets(Graph, PastedText, Assets);

			FVector2f AssetLocation = Location;
			for (UObject* Asset : Assets)
			{
				if (UUAFAnimTreeEdGraphNode* Node = CreateNodeForAsset(Graph, Asset, AssetLocation))
				{
					Result.CreatedNodes.Add(Node);
					Result.RootNode = Node;
					AssetLocation.Y += Private::EstimatedNodeHeight + Private::RowGap;
				}
			}
		}

		if (bNeedsLayout && Result.RootNode != nullptr)
		{
			LayoutSubtree(*Result.RootNode, Location);
		}

		SelectNodes(Graph, Result.CreatedNodes);

		return Result;
	}

	void RefreshNodeCompilerMessageWidgets(const UUAFAnimTreeEdGraph& Graph)
	{
		for (const UEdGraphNode* Node : Graph.Nodes)
		{
			if (Node == nullptr)
			{
				continue;
			}

			// DEPRECATED_NodeWidget is the only route to refresh the messages panel on a node
			// FBlueprintEditor::OnBlueprintChanged does exactly this after a compile for the same reason
			if (const TSharedPtr<SGraphNode> NodeWidget = Node->DEPRECATED_NodeWidget.Pin())
			{
				NodeWidget->RefreshErrorInfo();
			}
		}
	}

	void LayoutGraph(UUAFAnimTreeEdGraph& Graph)
	{
		if (UUAFAnimTreeEdGraphOutputNode* OutputNode = Graph.FindOutputNode())
		{
			LayoutSubtreeInPlace(*OutputNode);
		}
	}

	void LayoutSubtree(UUAFAnimTreeEdGraphNode& Root, const FVector2f& RootTopLeft)
	{
		Root.Modify();
		Root.NodePosX = FMath::RoundToInt(RootTopLeft.X);
		Root.NodePosY = FMath::RoundToInt(RootTopLeft.Y);

		LayoutSubtreeInPlace(Root);
	}

	void LayoutSubtreeInPlace(UEdGraphNode& Root)
	{
		if (!Private::LayoutFrom(Root))
		{
			Private::ScheduleRemeasuredLayout(Root);
		}
	}
}

#undef LOCTEXT_NAMESPACE
