// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "VplTile.h"
#include "Templates/SharedPointer.h"
#include "VplModel.h" // for FVstNode
#include "VplTile.h"
#include "VplSnippetView.h"

class CSnippetView;
//ass FTileLine;

/* IVplCursorControlPolicy
 *****************************************************************************/

struct FVplCursorLocation
{
	TSharedPtr<FTileLine> Line;
	TSharedPtr<Verse::FTile> Tile;
	FVector2D MouseLocation = FVector2D(0.0f, 0.0f);

	enum class EInterlineSelection : uint8
	{
		LeadingNode = 0,
		Interline,

		InterlineSelection_MAX
	};

	int32 GetLineIndex() const 
	{
		return Line.IsValid() ? Line->GetLineIndex() : INDEX_NONE; 
	}

	EInterlineSelection InterlineSelection{ EInterlineSelection::LeadingNode };
};

struct FTileTraceResult
{
	/** Hovered line */
	TSharedPtr<FTileLine> Line;
	/** The tile that is hovered */
	TSharedPtr<Verse::FTile> Tile;
	/** The tile fragment within the tile that is hovered */
	int32 TileFragIndex{ INDEX_NONE };
	/** The snippet the trace belongs too */
	const CSnippetView* TraceSnippet = nullptr;

	int32 GetLineIndex() const 
	{
		return Line.IsValid() ? Line->GetLineIndex() : INDEX_NONE; 
	}
};

class IVplCursorControlPolicy : public TSharedFromThis<IVplCursorControlPolicy>
{
public:
	virtual ~IVplCursorControlPolicy() = default;

	enum class EVerticalNavDir : uint8
	{
		CursorNav_Up,
		CursorNave_Down
	};

	virtual bool IsTileSelectable(TSharedRef<Verse::FTile> Tile, const int32 TileDepth) const = 0;
	virtual bool IsInterLineNavable() const = 0;
	virtual void HandleVerticalNav(const EVerticalNavDir NavDir, const CSnippetView& CurrentSnippet, const TArray<const CSnippetView*>& VerticallyAlignedSnippets, const float HorizontalAlignment, FVplCursorLocation& CurrentCursor_InOut) = 0;
	virtual bool HandleLeftMouseDownNav(const CSnippetView& OriginalSnippet, FVplCursorLocation& CursorLoc, const FTileTraceResult& HoveredLoc) = 0;
};

TArray<TSharedRef<Verse::FTile>> GatherTextTiles_DepthFirst(const TArray<TSharedRef<Verse::FTile>>& InTiles, const TSharedPtr<IVplCursorControlPolicy>& SelectionPolicy);

class ISkipCosmeticNavPolicy : public IVplCursorControlPolicy
{
public:
	virtual bool IsTileSelectable(TSharedRef<Verse::FTile> Tile, const int32 /*TileDepth*/) const override
	{
		return !Tile->IsCosmeticOnly() && (Tile->IsText() || Tile->IsInterline() || Tile->IsScopeClose() || Tile->IsImage());
	}

	virtual bool IsInterLineNavable() const override
	{
		return true;
	}

	virtual void HandleVerticalNav(const EVerticalNavDir NavDir, const CSnippetView& CurrentSnippet, const TArray<const CSnippetView*>& VerticallyAlignedSnippets, const float HorizontalAlignment, FVplCursorLocation& CurrentCursor_InOut) override;
	virtual bool HandleLeftMouseDownNav(const CSnippetView& OriginalSnippet, FVplCursorLocation& CursorLoc, const FTileTraceResult& HoveredLoc) override;

	static TSharedPtr<Verse::FTile> FindTileStopForLine(const TSharedPtr<FTileLine> TargetLine, const float DesiredHorizontalAlignment, const TSharedPtr<IVplCursorControlPolicy>& SelectionPolicy);
private:
	bool IsInterLineNavable(const TSharedRef<FTileLine> TargetLine) const;
};

class IRootTileOnlyNavPolicy : public IVplCursorControlPolicy
{
public:
	virtual bool IsTileSelectable(TSharedRef<Verse::FTile> Tile, const int32 TileDepth) const override
	{
		Verse::Vst::TNodeRef<Verse::FVstNode> TileNode = Tile->GetVstNode();
		return (TileDepth == 0) && !Tile->IsScopeClose() && !Tile->IsInterline();
	}

	virtual bool IsInterLineNavable() const override
	{
		return false;
	}

	virtual void HandleVerticalNav(const EVerticalNavDir NavDir, const CSnippetView& CurrentSnippet, const TArray<const CSnippetView*>& VerticallyAlignedSnippets, const float HorizontalAlignment, FVplCursorLocation& CurrentCursor_InOut) override;
	virtual bool HandleLeftMouseDownNav(const CSnippetView& OriginalSnippet, FVplCursorLocation& CursorLoc, const FTileTraceResult& HoveredLoc) override; 
};
