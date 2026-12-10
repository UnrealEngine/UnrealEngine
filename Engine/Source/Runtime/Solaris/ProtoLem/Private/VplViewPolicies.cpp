// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VplViewPolicies.h"
#include "VplSnippetView.h"

/* IVplCursorControlPolicy
 *****************************************************************************/

namespace VplCursorControl_Impl
{
	static void GatherTextTiles_DepthFirst(const TArray<TSharedRef<Verse::FTile>>& InTiles, TArray<TSharedRef<Verse::FTile>>& OutDepthFristList, const int32 HierarchyDepth, const TSharedPtr<IVplCursorControlPolicy>& SelectionPolicy);
}

static void VplCursorControl_Impl::GatherTextTiles_DepthFirst(const TArray<TSharedRef<Verse::FTile>>& InTiles, TArray<TSharedRef<Verse::FTile>>& OutDepthFristList, const int32 HierarchyDepth, const TSharedPtr<IVplCursorControlPolicy>& SelectionPolicy)
{
	for (const TSharedRef<Verse::FTile>& SomeTile : InTiles)
	{
		if (SomeTile->IsGroup())
		{
			if (SelectionPolicy.IsValid() && SelectionPolicy->IsTileSelectable(SomeTile, HierarchyDepth))
			{
				OutDepthFristList.Add(SomeTile);
			}
			GatherTextTiles_DepthFirst(SomeTile->AsGroup().Tiles, OutDepthFristList, HierarchyDepth + 1, SelectionPolicy);
		}
		else
		{
			if (!SelectionPolicy.IsValid() || SelectionPolicy->IsTileSelectable(SomeTile, HierarchyDepth))
			{
				OutDepthFristList.Add(SomeTile);
			}
		}
	}
}

TArray<TSharedRef<Verse::FTile>> GatherTextTiles_DepthFirst(const TArray<TSharedRef<Verse::FTile>>& InTiles, const TSharedPtr<IVplCursorControlPolicy>& SelectionPolicy)
{
	TArray<TSharedRef<Verse::FTile>> OutDepthFirstList;
	VplCursorControl_Impl::GatherTextTiles_DepthFirst(InTiles, OutDepthFirstList, /*HierarchyDepth=*/0, SelectionPolicy);
	return OutDepthFirstList;
}

bool ISkipCosmeticNavPolicy::IsInterLineNavable(const TSharedRef<FTileLine> TargetLine) const
{
	TSharedPtr<Verse::FTile> LeadingTile;
	Verse::Vst::TNodePtr<Verse::Vst::Node> LeadingNode;

	if (TargetLine->GetTiles().Num() > 0)
	{
		LeadingTile = TargetLine->GetTiles()[0];
		LeadingNode = LeadingTile->GetVstNode();
	}

	bool bHasThenBodyTag = false;
	bool bHasElseBodyTag = false;
	if (LeadingNode && LeadingNode->GetElementType() == Verse::Vst::NodeType::FlowIf)
	{
		// Determine if children exist with The 'expression' or the 'else_expression' tag
		using ClauseTag = Verse::Vst::FlowIf::ClauseTag;
		for (int32 idx = 0; idx < LeadingNode->AccessChildren().Num(); idx++)
		{
			bHasThenBodyTag |= LeadingNode->AccessChildren()[idx]->GetTag<ClauseTag>() == ClauseTag::then_body && LeadingNode->AccessChildren()[idx]->GetElementType() != Verse::Vst::NodeType::Placeholder;
			bHasElseBodyTag |= LeadingNode->AccessChildren()[idx]->GetTag<ClauseTag>() == ClauseTag::else_body && LeadingNode->AccessChildren()[idx]->GetElementType() != Verse::Vst::NodeType::Placeholder;
		}
	}

	// Below is a list of cases where we want to ignore the interline
	const bool bLeadingNodeIgnoresInterline = LeadingNode && LeadingTile.IsValid() && (
		//TODO: (jcotton) keeping this until testing can confirm removing it hasn't caused other bugs
		// If/else without children (that are not placeholders) after the if
		//(LeadingNode->GetElementType() == Verse::Vst::NodeType::FlowIf && LeadingTile.IsValid() && LeadingTile->TileSkin == Verse::ETileSkin::ScopedConditional && !bHasThenBodyTag)
		
		// If/else withobHasTag1 are not placeholders) after the else
		(LeadingNode->GetElementType() == Verse::Vst::NodeType::FlowIf && LeadingTile.IsValid() && LeadingTile->TileSkin == Verse::ETileSkin::DividerTile && !bHasElseBodyTag)
		// PlaceholdbHasTag2lone on a line, if they are then they are representing an interline and we do not want to be able to land on them twice
		|| (LeadingNode->GetElementType() == Verse::Vst::NodeType::Placeholder)
		// Is this tile delegate whose first child is a placeholder? (since function delegates have a interline placeholder tile, we do not want to select the interline for the assignment)
		|| (LeadingNode->GetElementType() == Verse::Vst::NodeType::Assignment && LeadingNode->AccessChildren().Num() > 1 && LeadingNode->AccessChildren()[1]->GetElementType() == Verse::Vst::NodeType::Lambda && LeadingNode->AccessChildren()[1]->AccessChildren().Num() > 2 && LeadingNode->AccessChildren()[1]->AccessChildren()[2]->GetElementType() == Verse::Vst::NodeType::Placeholder && LeadingTile->TileSkin != Verse::ETileSkin::ScopeCloseTile)
		// Lambda where the only child is a placeholder (and we are not pointed at the scope close)
		|| (LeadingNode->GetElementType() == Verse::Vst::NodeType::Lambda && LeadingNode->AccessChildren()[2]->GetElementType() == Verse::Vst::NodeType::Placeholder && LeadingTile->TileSkin == Verse::ETileSkin::ScopeCloseTile && LeadingNode->AccessParent() && LeadingNode->AccessParent()->GetElementType() == Verse::Vst::NodeType::Assignment)
		// Since we have an interline placeholder, we should not select the interline of the lambda tile
		|| (LeadingNode->GetElementType() == Verse::Vst::NodeType::Lambda && LeadingNode->AccessChildren()[2]->GetElementType() == Verse::Vst::NodeType::Placeholder && LeadingTile->TileSkin != Verse::ETileSkin::ScopeCloseTile)
		// The interline between an Aux node and its parent should not be selectable as we do not want inserts inbetween them
		|| (LeadingNode->GetParent() && LeadingNode->GetParent()->GetAux() == LeadingNode)
		);

	const bool bIgnoreInterline = !LeadingTile.IsValid() || bLeadingNodeIgnoresInterline || LeadingTile->IsInterline();

	return !bIgnoreInterline;
}

TSharedPtr<Verse::FTile> ISkipCosmeticNavPolicy::FindTileStopForLine(const TSharedPtr<FTileLine> TargetLine, const float DesiredHorizontalAlignment, const TSharedPtr<IVplCursorControlPolicy>& SelectionPolicy)
{
	TSharedPtr<Verse::FTile> TileStop;

	const TArray<TSharedRef<Verse::FTile>> NavableTiles = GatherTextTiles_DepthFirst(TargetLine->GetTiles(), SelectionPolicy);
	if (NavableTiles.Num() > 0)
	{
		TileStop = NavableTiles.Last();

		for (const TSharedRef<Verse::FTile>& LineTile : NavableTiles)
		{
			const float TileCenterLine = TargetLine->GetIndentLevel() * CSnippetView::LineIndent + LineTile->GetLocalPosition().X + 0.5f * LineTile->GetDesiredLayoutSize().X;
			if (TileCenterLine >= DesiredHorizontalAlignment)
			{
				TileStop = LineTile;
				break;
			}
		}
	}

	return TileStop;
}

void ISkipCosmeticNavPolicy::HandleVerticalNav(const EVerticalNavDir NavDir, const CSnippetView& OriginalSnippet, const TArray<const CSnippetView*>& VerticallyAlignedSnippets, const float HorizontalAlignment, FVplCursorLocation& CurrentCursor_InOut)
{
	const FVplCursorLocation OriginalLoc = CurrentCursor_InOut;

	const bool bNavIsUp = (NavDir == IVplCursorControlPolicy::EVerticalNavDir::CursorNav_Up);
	const int32 DirIncrement = (bNavIsUp) ? -1 : +1;

	int32 SnippetIndex = VerticallyAlignedSnippets.Find(&OriginalSnippet);
	int32 LineIndex = FMath::Clamp(OriginalLoc.GetLineIndex(), 0, OriginalSnippet.Lines.Num() - 1);
	uint8 InterlineSelection = DirIncrement + (uint8)OriginalLoc.InterlineSelection;

	while (VerticallyAlignedSnippets.IsValidIndex(SnippetIndex))
	{
		for (const CSnippetView* Snippet = VerticallyAlignedSnippets[SnippetIndex]; Snippet && Snippet->Lines.IsValidIndex(LineIndex); LineIndex += DirIncrement)
		{
			const TSharedRef<FTileLine> Line = Snippet->Lines[LineIndex];

			for (; InterlineSelection >= 0 && InterlineSelection <= (uint8)FVplCursorLocation::EInterlineSelection::Interline; InterlineSelection += DirIncrement)
			{
				const bool bInterlineSelection = (InterlineSelection == (uint8)FVplCursorLocation::EInterlineSelection::Interline);
				if (bInterlineSelection)
				{
					if (IsInterLineNavable(Line))
					{
						CurrentCursor_InOut.Line = Snippet->Lines[LineIndex];
						CurrentCursor_InOut.InterlineSelection = FVplCursorLocation::EInterlineSelection::Interline;
						CurrentCursor_InOut.Tile = Line->GetTiles()[0];
						return;
					}
				}
				else
				{
					TSharedPtr<Verse::FTile> TileStop = FindTileStopForLine(Line, HorizontalAlignment, SharedThis(this));
					if (TileStop)
					{
						CurrentCursor_InOut.Line = Snippet->Lines[LineIndex];
						CurrentCursor_InOut.InterlineSelection = FVplCursorLocation::EInterlineSelection::LeadingNode;
						CurrentCursor_InOut.Tile = TileStop;
						return;
					}
				}
			}
			InterlineSelection = (InterlineSelection + (uint8)FVplCursorLocation::EInterlineSelection::InterlineSelection_MAX) % ((uint8)FVplCursorLocation::EInterlineSelection::InterlineSelection_MAX);
		}

		SnippetIndex += DirIncrement;
		const CSnippetView* NextSnippet = VerticallyAlignedSnippets.IsValidIndex(SnippetIndex) ? VerticallyAlignedSnippets[SnippetIndex] : nullptr;
		LineIndex = (bNavIsUp && NextSnippet) ? NextSnippet->Lines.Num() - 1 : 0;
	}
}

void IRootTileOnlyNavPolicy::HandleVerticalNav(const EVerticalNavDir NavDir, const CSnippetView& OriginalSnippet,
	const TArray<const CSnippetView*>& VerticallyAlignedSnippets, const float HorizontalAlignment,
	FVplCursorLocation& CurrentCursor_InOut)
{
	/*NOTE: (YiLiangSiew) Basically, the stuff you type in the NTM search field is the first snippet in the vertically aligned
	snippets, and the completions form the second snippet. i.e. If I typed in the following code in the NTM search field:

	```
	Proc():int=
		return
	```

	And there were 10 completions, each occupying a single line:
	the first snippet would have 3 lines:
	- Interline
	- Line with a bunch of tiles for the assignment of the `PrePostCall`
	- Second line for the `return` statement

	And the second snippet would have 11 lines:
	- Interline
	- One line for each completion (if some completions spanned multiple lines, there would be more lines)
	*/
	const bool bNavIsUp = (NavDir == IVplCursorControlPolicy::EVerticalNavDir::CursorNav_Up);
	const int32 DirIncrement = (bNavIsUp) ? -1 : +1;
	int32 LineIndex = FMath::Clamp(CurrentCursor_InOut.GetLineIndex(), 0, OriginalSnippet.Lines.Num() - 1) + DirIncrement;
	int32 SnippetIndex = VerticallyAlignedSnippets.Find(&OriginalSnippet);
	while (VerticallyAlignedSnippets.IsValidIndex(SnippetIndex))
	{
		for (const CSnippetView* Snippet = VerticallyAlignedSnippets[SnippetIndex];
			 Snippet && Snippet->Lines.IsValidIndex(LineIndex); LineIndex += DirIncrement)
		{
			const TSharedRef<FTileLine> Line = Snippet->Lines[LineIndex];
			/*
			  NOTE: (YiLiangSiew) Check if the tile in question is within a scope/indent level. (i.e. like

			  ```
			  Proc():void=
				  stub{}
			  ```

			  If it is, the stub should not be selectable since it's not really a valid completion. (For the NTM).
			*/
			int32 ScopesOpened = 0;
			for (const TSharedRef<FTileLine>& CurLine : Snippet->Lines)
			{
				ScopesOpened += CurLine->GetScopesOpened().Num();
				ScopesOpened -= CurLine->GetScopesClosed().Num();
				if (CurLine->GetLineIndex() == LineIndex)
				{
					break;
				}
			}
			// NOTE: (YiLiangSiew) If we're on the tile itself that opened the scope, we still allow for it to be selected
			// i.e. like the `for` tile.
			if (ScopesOpened != 0 && Line->GetScopesOpened().Num() != ScopesOpened)
			{
				continue;
			}
			const TArray<TSharedRef<Verse::FTile>> SelectableTiles = GatherTextTiles_DepthFirst(Line->GetTiles(), SharedThis(this));
			if (SelectableTiles.Num() > 0)
			{
				CurrentCursor_InOut.Line = Line;
				CurrentCursor_InOut.InterlineSelection = FVplCursorLocation::EInterlineSelection::LeadingNode;
				CurrentCursor_InOut.Tile = SelectableTiles[0];
				return;
			}
		}
		SnippetIndex += DirIncrement;
		const CSnippetView* NextSnippet =
			VerticallyAlignedSnippets.IsValidIndex(SnippetIndex) ? VerticallyAlignedSnippets[SnippetIndex] : nullptr;
		LineIndex = (bNavIsUp && NextSnippet) ? NextSnippet->Lines.Num() - 1 : 0;
	}
}

bool ISkipCosmeticNavPolicy::HandleLeftMouseDownNav(const CSnippetView& OriginalSnippet, FVplCursorLocation& CursorLoc, const FTileTraceResult& HoveredLoc)
{
	const CSnippetView* HoveredSnippet = HoveredLoc.TraceSnippet;
	// If a node is hovered, selected it
	if (HoveredSnippet && HoveredLoc.Tile.IsValid())
	{
		//@sree we should maybe have the HoveredLoc also consider text tiles when testing for overlap 
		const TSharedRef<FTileLine> Line = HoveredSnippet->Lines[HoveredLoc.GetLineIndex()];
		const TArray<TSharedRef<Verse::FTile>> TextTilesLeftToRight = GatherTextTiles_DepthFirst(Line->GetTiles(), SharedThis(this));

		// search for the first text tile that shares the same Vst node
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& HoveredNode = HoveredLoc.Tile->GetVstNode(); 
		for (int32 i = 0; i < TextTilesLeftToRight.Num(); ++i)
		{
			if (HoveredNode == TextTilesLeftToRight[i]->GetVstNode())
			{
				CursorLoc.Tile = TextTilesLeftToRight[i];
				CursorLoc.Line = HoveredLoc.Line;
				CursorLoc.InterlineSelection = FVplCursorLocation::EInterlineSelection::LeadingNode;
				return true;
			}
		}
	}
	// If only a line is hovered, select the interline
	else if (HoveredLoc.GetLineIndex() != INDEX_NONE && HoveredSnippet && HoveredSnippet->Lines.Num() > HoveredLoc.GetLineIndex())
	{
		CursorLoc.Line = HoveredLoc.Line;

		// check if node allows interline selection, if not there should be a placeholder to select on the next line
		if (IsInterLineNavable(OriginalSnippet.Lines[HoveredLoc.GetLineIndex()]))
		{
			CursorLoc.InterlineSelection = FVplCursorLocation::EInterlineSelection::Interline;		
		}
		else
		{
			CursorLoc.InterlineSelection = FVplCursorLocation::FVplCursorLocation::EInterlineSelection::LeadingNode;
			if (CursorLoc.GetLineIndex() < HoveredSnippet->Lines.Num() - 1)
			{
				CursorLoc.Line = HoveredSnippet->Lines[CursorLoc.GetLineIndex() + 1];
			}
		}

		CursorLoc.Tile = HoveredSnippet->Lines[CursorLoc.GetLineIndex()]->GetTiles()[0];
		return true;
	}
	return false;
}

bool IRootTileOnlyNavPolicy::HandleLeftMouseDownNav(
	const CSnippetView& OriginalSnippet, FVplCursorLocation& CursorLoc, const FTileTraceResult& HoveredLoc)
{
	const CSnippetView* HoveredSnippet = HoveredLoc.TraceSnippet;
	if (HoveredLoc.GetLineIndex() != INDEX_NONE && HoveredSnippet && HoveredSnippet->Lines.Num() > HoveredLoc.GetLineIndex())
	{
		const TSharedRef<FTileLine> TileLine = HoveredSnippet->Lines[HoveredLoc.GetLineIndex()];
		const TArray<TSharedRef<Verse::FTile>> SelectableTiles = GatherTextTiles_DepthFirst(TileLine->GetTiles(), SharedThis(this));
        if (SelectableTiles.Num() > 0)
		{
			CursorLoc.Line = TileLine;
			CursorLoc.InterlineSelection = FVplCursorLocation::EInterlineSelection::LeadingNode;
			CursorLoc.Tile = SelectableTiles[0];
			return true;
		}	 
	}
	return false;
}
