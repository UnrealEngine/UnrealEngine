// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "VplSharedTypes.h" // for FTileRange
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Syntax/VstNode.h"

// Forward declarations
namespace Verse
{
	namespace Vst
	{
		struct Node;
		struct Snippet;
	}
	class CSnippetModel;
	class FTile;
	struct FSprite;
}
class FVplThemeManager;
class FSlateFontMeasure;
class FTileRange;

namespace uLang
{
	namespace VerseAssist
	{
		struct SCompletionItem;
	}
	class CSemanticProgram;
}

/* FLine
 *****************************************************************************/

/** A line of code */
class FTileLine
{
public:
	FTileLine(const TSharedPtr<Verse::FTile>& InTile, int32 InIndent)
		: LineIndex(-1)
		, IndentLevel(InIndent)
		, Baseline(0.0f)
		, Tiles()
	{
		if (InTile.IsValid())
		{
			Tiles.Add(InTile.ToSharedRef());
		}
	}

	FVector2D ComputeRootTileOffset_SnippetSpace() const;
	int32 GetLineIndex() const { return LineIndex; }
	void  UpdateLineIndex(int32 NewIndex) { LineIndex = NewIndex; }
	int32 GetIndentLevel() const { return IndentLevel; }
	float GetBaseline() const { return Baseline; }
	void  UpdateBaseline(float NewBaseline) { Baseline = NewBaseline; }
	const TArray<TSharedRef<Verse::FTile>>& GetTiles() const { return Tiles; }
	TArray<TSharedRef<Verse::FTile>>& AccessTiles() { return Tiles; }
	void AppendScopeOpen(const TSharedRef<Verse::FTile>& InTile) { ScopesOpened.Add(InTile); }
	const TArray<TWeakPtr<Verse::FTile>>& GetScopesOpened() const { return ScopesOpened; }
	void AppendScopeClose(const TSharedRef<Verse::FTile>& InTile) { ScopesClosed.Add(InTile); }
	const TArray<TWeakPtr<Verse::FTile>>& GetScopesClosed() const { return ScopesClosed; }

private:
	int32 LineIndex;
	int32 IndentLevel;
	float Baseline;
	TArray<TSharedRef<Verse::FTile>> Tiles;
	TArray<TWeakPtr<Verse::FTile>> ScopesOpened;
	TArray<TWeakPtr<Verse::FTile>> ScopesClosed;
};

/* CSnippetView
 *****************************************************************************/

class CSnippetView
{
public:
	using CVstToTile = TMap<Verse::Vst::TNodeRef<Verse::Vst::Node>, FTileRange, FDefaultSetAllocator, TSRefMapKeyFuncs<Verse::Vst::TNodeRef<Verse::Vst::Node>, FTileRange>>;

	CSnippetView();

	Verse::CSnippetModel* SnippetModelPtr{ nullptr };
	TArray<TSharedRef<FTileLine>> Lines;
	TArray<TSharedPtr<Verse::FSprite>> Sprites;
	CVstToTile VstToTile;
	FVector2D DesiredSizeSu{ 0,0 };

	struct FSemanticInfo
	{
		uLang::TSPtr<uLang::CSemanticProgram> SemanticProgram;
	};
	DECLARE_DELEGATE_RetVal(FSemanticInfo, FSemanticInfoGetter);
	FSemanticInfoGetter SemanticInfoDelegate;

	FTileRange TilesToHighlight;

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& GetVst() const;
	Verse::Vst::TNodeRef<Verse::Vst::Snippet> GetMutableVst() const;
	const FVector2D GetBoardSpacePosition() const;

	float GetLineNumbersPadding() const
	{
		return LineNumbersPadding;
	}

	void RebuildView(const float DpiScale);
	void RebuildView(const float DpiScale, const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram);

	/// Specialized version of RebuildView that is called when building the New Tile Menu instead.
	/// This allows us to customize look/feel a little more easily.
	void RebuildNTMView(const float DpiScale, const uLang::TArray<uLang::VerseAssist::SCompletionItem>& Completions, const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram);
	void RebuildNTMView(const float DpiScale, const uLang::TArray<uLang::VerseAssist::SCompletionItem>& Completions);

	void RecomputeLayout(const float DpiScale);
	void AddNodeToParent(const Verse::Vst::TNodeRef<Verse::Vst::Node>& ExistingParent, const Verse::Vst::TNodeRef<Verse::Vst::Node>& ChildBeingAdded);

	static const float ScopeWireWidth;
	static const float LineIndent;
	static const float InterLinePadding;
	static const float MinTileHeight;
	static const float ScopeCloseTileHeight;
	static const float EmptyLineWidth;
	static const float EmptyLineHeight;

private:
	float LineNumbersPadding = 0.0f;
	const TSharedRef<FSlateFontMeasure> FontMeasureService;
};
