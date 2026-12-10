// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VplSnippetView.h"
#include "VplFormatter.h"
#include "VerseAssist.h"
#include "VplTile.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h" // for FSlateFontMeasure
#include "VplSharedTypes.h" // for FTileLoc, etc.
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Syntax/VstPrint.h"
#include "uLang/LSP/LSP.h"
#include "ULangUEUtils.h"

DEFINE_LOG_CATEGORY_STATIC(LogSnippetView, Log, All);

#define LOCTEXT_NAMESPACE "ProtoLem"

/* Formatters
 *****************************************************************************/

bool IsRHSTypeSpecDecendent(const Verse::Vst::TNodePtr<Verse::Vst::Node>& FromNode, int32 SearchDepth)
{
	if (SearchDepth == 0)
		return false;

	if (FromNode->AccessParent())
		if (FromNode->AccessParent()->GetElementType() == Verse::Vst::NodeType::TypeSpec)
			if (FromNode->AccessParent()->AccessChildren()[0] != FromNode && FromNode->AccessParent()->GetAux() != FromNode)
				return true;
			else
				return false; 
		else
			return IsRHSTypeSpecDecendent(FromNode->AccessParent()->GetSharedSelf(), SearchDepth - 1);
	else
		return false;
}

bool CheckForTypeDecendance(const Verse::Vst::TNodePtr<Verse::Vst::Node>& FromNode, int32 SearchDepth, Verse::Vst::NodeType NodeType)
{
	if (SearchDepth == 0)
		return false;

	if (FromNode->AccessParent())
		if (FromNode->AccessParent()->GetElementType() == NodeType)
			return true;
		else
			return CheckForTypeDecendance(FromNode->AccessParent()->GetSharedSelf(), SearchDepth - 1, NodeType);
	else
		return false; 
}

struct FKeywords
{
	const FText Where            = LOCTEXT("Where"            , "where");
	const FText Var              = LOCTEXT("Var"              , "var");
	const FText Set              = LOCTEXT("Set"              , "set");
	const FText Define           = LOCTEXT("Define"           , "=");
	const FText DefineNoTypeSpec = LOCTEXT("DefineNoTypeSpec" , ":=");
	const FText Assign           = LOCTEXT("Assign"           , "=");
	const FText AddAssign        = LOCTEXT("AddAssign"        , "+=");
	const FText SubAssign        = LOCTEXT("SubAssign"        , "-=");
	const FText MulAssign        = LOCTEXT("MulAssign"        , "*=");
	const FText DivAssign        = LOCTEXT("DivAssign"        , "/=");
	const FText TypeSpec         = LOCTEXT("TypeSpec"         , ":");
	const FText If               = LOCTEXT("ControlIf"        , "  if");
	const FText SoloIf           = LOCTEXT("ControlSoloIf"    , "  if  ");
	const FText SoloElseIf       = LOCTEXT("ControlSoloElseIf", "  else if  ");
	const FText Then             = LOCTEXT("ControlThen"      , " then");
	const FText Else             = LOCTEXT("ControlElse"      , " else ");
	const FText ElseIf           = LOCTEXT("ControlElseIf"    , " else if");
	const FText For              = LOCTEXT("ControlFor"       , "for");
	const FText In               = LOCTEXT("In"               , "in");
	const FText Not              = LOCTEXT("Not"              , "  not");
	const FText QMark            = LOCTEXT("QMark"            , "  ?   ");
	const FText Hat              = LOCTEXT("Hat"              , " ^   ");
	const FText Op_lt            = LOCTEXT("BinaryOp_lt"      , "<");
	const FText Op_lteq          = LOCTEXT("BinaryOp_lteq"    , "<=");
	const FText Op_gt            = LOCTEXT("BinaryOp_gt"      , ">");
	const FText Op_gteq          = LOCTEXT("BinaryOp_gteq"    , ">=");
	const FText Op_eq            = LOCTEXT("BinaryOp_eq"      , " = ");
	const FText Op_noteq         = LOCTEXT("BinaryOp_noteq"   , "<>");
	const FText Op_and           = LOCTEXT("BinaryOp_and"     , "and");
	const FText Op_xor           = LOCTEXT("BinaryOp_xor"     , "xor");
	const FText Op_or            = LOCTEXT("BinaryOp_or"      , "or");
	const FText Op_add           = LOCTEXT("BinaryOp_add"     , "+");
	const FText Op_sub           = LOCTEXT("BinaryOp_sub"     , "-");
	const FText Op_mul           = LOCTEXT("BinaryOp_mul"     , "x");
	const FText Op_div           = LOCTEXT("BinaryOp_div"     , "\u00F7");
	const FText Op_range         = LOCTEXT("BinaryOp_range"   , "..");
	const FText Op_arrow         = LOCTEXT("BinaryOp_arrow"   , "->");
	const FText Op_escape        = LOCTEXT("UnaryOp_escape"   , "&");
	const FText LBrace           = LOCTEXT("LBrace"           , "{");
	const FText RBrace           = LOCTEXT("RBrace"           , "}");
	const FText LBracket         = LOCTEXT("LBracket"         , "[");
	const FText RBracket         = LOCTEXT("RBracket"         , "]");
	const FText LParen           = LOCTEXT("LParen"           , "(");
	const FText RParen           = LOCTEXT("RParen"           , ") ");
	const FText Comma            = LOCTEXT("Comma"            , ",");
	const FText Dot              = LOCTEXT("Dot"              , ".");
	const FText EndOfScope       = LOCTEXT("EndOfScope"       , "--");
	const FText Fn               = LOCTEXT("fn"               , "  \u0192n");
	const FText RArrow           = LOCTEXT("RArrow"           , "->");
	const FText RDoubleArrow     = LOCTEXT("RDoubleArrow"     , "=>");
	const FText Return           = LOCTEXT("return"           , "return ");
	const FText Break            = LOCTEXT("break"            , "break"); 
	const FText Continue         = LOCTEXT("continue"         , "continue");
    const FText Placeholder      = LOCTEXT("Placeholder"      , "...");
	const FText QualBegin        = LOCTEXT("QualBegin"        , "(");
	const FText QualEnd          = LOCTEXT("QualEnd"          , ":)");
    const FText Space            = LOCTEXT("Space"            , " ");
    const FText DoubleSpace      = LOCTEXT("DoubleSpace"      , "  ");
} Keywords;

namespace Formatter
{

using namespace Verse::Vst;

static const FFormatter DefaultFormatter(NodeType::Placeholder, // Doesn't matter in this case
	{ {FFmt_Intrinsic() }, {FFmt_Child::Run()} }
);

static const uint8_t Macro_ResNone = 0;
static const uint8_t Macro_ResOf = 1;

TArray<FFormatter> Formatters{

	FFormatter(NodeType::Project, {
		{FFmt_Child::Run()}
	}),

	FFormatter(NodeType::Package, {
		{FFmt_Child::Run()}
	}),

	FFormatter(NodeType::Module, {
		{FFmt_Child::Run()}
	}),

	FFormatter(NodeType::Snippet, {
		{FFmt_Child::Run()}
	}),

	FFormatter(NodeType::Assignment, {
		{FFmt_Text(Keywords.Set)},
		{FFmt_Child()},
		{	
			FFmt_TextChooser({Keywords.Assign, Keywords.AddAssign, Keywords.SubAssign, Keywords.MulAssign, Keywords.DivAssign}, false),
			FFmt_Child()
		}
	}),

	FFormatter(NodeType::TypeSpec, {
		{FFmt_Child()}, {FFmt_Img(Verse::ETileSkin::TypeArrow, FVector2D(32.0f, 32.0f))}, {FFmt_Child()}
	}),

	FFormatter(NodeType::BinaryOpLogicalOr, {
		{FFmt_Child()},
		{
			FFmt_TextChooser({Keywords.Op_or, Keywords.Op_and}, true),
			FFmt_Child()
		}
	}),

	FFormatter(NodeType::BinaryOpLogicalAnd, {
		{FFmt_Child()},
		{
			FFmt_TextChooser({Keywords.Op_and, Keywords.Op_or}, true),
			FFmt_Child()
		}
	}),

	FFormatter(NodeType::PrefixOpLogicalNot, {
		{ Keywords.Not, FFmt_Child()}
	}),

	FFormatter(NodeType::BinaryOpCompare, {
		{FFmt_Child()}, {FFmt_TextChooser({Keywords.Op_lt, Keywords.Op_lteq, Keywords.Op_gt, Keywords.Op_gteq, Keywords.Op_eq, Keywords.Op_noteq}, false), FFmt_Child()}
	}),

	FFormatter(NodeType::BinaryOpArrow, {
		{FFmt_Child()}, {FFmt_Text(Keywords.Op_arrow, true), FFmt_Child()}
	}),

	FFormatter(NodeType::BinaryOpAddSub, {
		{FText::GetEmpty()} ,{{FFmt_Override(true).AddOverride(NodeType::Operator)}}
	}),

	FFormatter(NodeType::BinaryOpMulDivInfix, {
		{FText::GetEmpty()} , {FFmt_Child()}, {FFmt_Override(true).AddOverride(NodeType::Operator)}
	}),

	FFormatter(NodeType::BinaryOpRange, {
		{FText::GetEmpty()} , {FFmt_Child()}, {FFmt_Text(Keywords.Op_range, true), FFmt_Child()}
	}),

	FFormatter(NodeType::PrePostCall, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::Identifier, {
		{FFmt_Text(Keywords.Space, false, true), FFmt_Intrinsic(), FFmt_Text(Keywords.Space, false, true)}
	}),
	
	FFormatter(NodeType::Operator, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::FlowIf, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::IntLiteral, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::FloatLiteral, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::CharLiteral, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::StringLiteral, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::PathLiteral, {
		{FFmt_Intrinsic()}
	}),
		
	FFormatter(NodeType::Interpolant, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::InterpolatedString, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::Lambda, {
		{FFmt_Child()},
		{FFmt_Text(Keywords.RDoubleArrow), FFmt_Child()}
	}),

	FFormatter(NodeType::Control, {
		{FFmt_TextChooser({Keywords.Return, Keywords.Break, Keywords.Continue, Keywords.Continue}, false, false)}, {FFmt_Child::Run()}
	}),

	FFormatter(NodeType::Macro, {
		// Macro Name
		{FFmt_Override(false).AddOverride(NodeType::Identifier)},
		//     {...}
		{FFmt_Override(true).AddOverride(NodeType::Clause)},
	}),

	FFormatter(NodeType::Clause, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::Parens, {
		{ FFmt_Text(Keywords.LParen, false, false), FFmt_Child(), FFmt_Text(Keywords.RParen, false, true)}
	}),

	FFormatter(NodeType::Commas, {
		{FFmt_Child()}
	}),

	FFormatter(NodeType::Placeholder, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::ParseError, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::Escape, {
		{FFmt_Text(Keywords.Op_escape, true)},
		{FFmt_Child()}
	}),
	
	FFormatter(NodeType::Comment, {
		{FFmt_Intrinsic()}
	}),

	FFormatter(NodeType::Where, {
		{FFmt_Child()},
		{
			FFmt_Text(Keywords.Where, true),
			FFmt_Child::Run()
		}
	}),

	FFormatter(NodeType::Mutation, {
		{FFmt_TextChooser({Keywords.Var, Keywords.Set}, true, false)}, {FFmt_Child()}
	}),
	
	FFormatter(NodeType::Definition, {
		{FFmt_Child()},
		{	
			FFmt_TextChooser({Keywords.DefineNoTypeSpec, Keywords.Define}, false),
			FFmt_Child()
		}
	})
};
}
/* VplSnippetView_Impl
 *****************************************************************************/

namespace VplSnippetView_Impl
{
	static Verse::Vst::TNodePtr<Verse::Vst::Node> FindParentForChild(const Verse::Vst::TNodeRef<Verse::Vst::Node>& RootNode, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child);

	struct FTileGenTarget
	{
		friend struct FNodeGuard;
		const CSnippetView::FSemanticInfo& SemanticInfo;
		CSnippetView::CVstToTile& VstToTile;

		TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> NodesCommentsHaveBeenGeneratedFor;

		bool bNewLinePending = true;
		TArray<TSharedRef<FTileLine>>& OutLines;
		TArray<TWeakPtr<Verse::FTile>> TargetStack;

		TArray<TSharedRef<Verse::FTile>>& GetTopOfStack() { return TargetStack.Num() > 0 && TargetStack.Last().Pin()->IsGroup() ? TargetStack.Last().Pin()->AsGroup().Tiles : OutLines.Last()->AccessTiles(); }

		FTileGenTarget(TArray<TSharedRef<FTileLine>>& Lines, CSnippetView::CVstToTile& InVstToTile, const CSnippetView::FSemanticInfo& InSemanticInfo)
			: SemanticInfo( InSemanticInfo )
			, VstToTile(InVstToTile)
			, OutLines(Lines)
		{
		}

		void AppendTile(const TSharedRef<Verse::FTile>& Tile)
		{
			GetTopOfStack().Add(Tile);
			if (Tile->IsGroup())
			{
				TargetStack.Push(Tile);
			}
		}

		void PopStack()
		{
			if (TargetStack.Num() > 0)
			{
				TargetStack.Pop();
			}
		}
				
		void GenerateComments(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, int32 IndentLevel);
		void GenerateCommentTiles(const Verse::Vst::NodeArray& Comments, int32 IndentLevel);
		
		void NewLine(const TSharedRef<Verse::FTile>& RootTile, int32 IndentLevel, bool bForceScopeOpen = false)
		{	
			//TODO: (jcotton) There is currently confusion in VV over scopes that represent 'tiles' we are still stacking on and 'scopes' that are real Verse-Scopes... 
			// For example, if we added newlines to 'a:int = 5 + 3 + 4 + 7' we would get:
			// 
			// a:int = {5 + 
			// | 3 + 4 
			// | | + 7
			// | |_ 
			// |_ }
			// 
			// These 'scopes' represent tiles being stacked on, not Verse-Scopes. We are planning on getting some kind of 'ripped' tile to represent code which has been manually newline-formatted
			// to differentiate this case from actual scopes. ie:
			//
			// normal tile start -> | a:int = {5 + |<- ripped tile end
			// ripped tile start -> | 3 + 4 |		<- ripped tile end
			// ripped tile start -> | + 7 } |		<- normal tile end
			
			//TODO: Write tests to ensure this works in all cases.
			if (TargetStack.Num() != 0 && TargetStack[0].IsValid() && OutLines.Last()->GetScopesOpened().Num() == 0)
			{
				OutLines.Last()->AppendScopeOpen(TargetStack[0].Pin().ToSharedRef());
			}

			// start a new line.
			OutLines.Emplace(MakeShared<FTileLine>(RootTile, IndentLevel));
			OutLines.Last()->UpdateLineIndex(OutLines.Num() - 1);

			// record scope open
			if (bForceScopeOpen)
			{
				OutLines.Last()->AppendScopeOpen(RootTile);
			}
			// record scope close
			else if (RootTile->IsScopeClose() || RootTile->IsDivider())
			{
				OutLines.Last()->AppendScopeClose(RootTile);
			}

			// if we have an AuxTile before this Tile, make sure to add a matching ScopeClose for the Aux's ScopeOpen created in GenerateTile()
			if (OutLines.Num() > 2)
			{
				Verse::Vst::Node* Node = OutLines[OutLines.Num() - 2]->AccessTiles()[0]->GetVstNode();
				if(bool IsAux = Node->GetParent() && Node->GetParent()->GetAux() == Node) OutLines.Last()->AppendScopeClose(OutLines[OutLines.Num() - 2]->AccessTiles()[0]);
			}

			// if we added a group tile, generate into its children
			TargetStack.Reset();
			if (RootTile->IsGroup())
			{
				TargetStack.Push(StaticCastSharedRef<Verse::FTileGroup>(RootTile));
			}
		}

		bool IsEmpty() const
		{
			return TargetStack.Num() <= 0 && OutLines.Num() <= 0;
		}
	};

	struct FNodeGuard
	{
		FTileGenTarget& TargetStack;
		Verse::Vst::Node const& Node;

		FNodeGuard(FTileGenTarget& InTargetStack, Verse::Vst::Node const& InNode)
			: TargetStack(InTargetStack)
			, Node(InNode)
		{
		}

		~FNodeGuard()
		{
			TargetStack.bNewLinePending = TargetStack.bNewLinePending || Node.HasNewLinesAfter();
		}
	};

	static TSharedRef<Verse::FTile> MakeScopeCloseTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& ForNode);
	static TSharedRef<Verse::FTile> MakeInterlineTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& ForNode);

	/**
	 * Distribute Vst nodes across multiple lines based on wrapping information
	 * present in the Vst itself.
	 *
	 * @param FromNode        Generate for this node
	 * @param OutFragments    Stack new fragments/tiles here, unless we create a new line
	 * @param OutLines        Append lines here
	 */
	static FTileLoc GenerateTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, FTileGenTarget& TargetStack, const int32 IndentLevel, Verse::ETileSkin TileType, TFunctionRef<void()> InnerTileGen = []() {}, bool bBold = false);

	void FTileGenTarget::GenerateCommentTiles(const Verse::Vst::NodeArray& Comments, int32 IndentLevel)
	{
		for (Verse::Vst::TNodeRef<Verse::Vst::Node> CommentNode : Comments)
		{
			if (NodesCommentsHaveBeenGeneratedFor.Contains(CommentNode))
			{
				continue;
			}
			
			NodesCommentsHaveBeenGeneratedFor.Add(CommentNode);

			bNewLinePending = true;
			const FTileLoc LastTileLoc = GenerateTile(CommentNode, *this, IndentLevel, Verse::ETileSkin::DefaultTile, []() {}, true);
			VstToTile.Add(CommentNode, FTileRange(LastTileLoc, LastTileLoc));
			bNewLinePending = true;
		}
	}

	void FTileGenTarget::GenerateComments(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, int32 IndentLevel)
	{
		GenerateCommentTiles(FromNode->GetPrefixComments(), IndentLevel);
		GenerateCommentTiles(FromNode->GetPostfixComments(), IndentLevel);

		for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : FromNode->AccessChildren())
		{
			if (Child->HasNewLinesAfter())
			{
				return;
			}

			GenerateComments(Child, IndentLevel);
		}
	}

	/**
	 * Specialized version of `GenerateTile` that is called when generating a new tile for the New Tile Menu.
	 * This has some customizations for how tiles are drawn as opposed to the main IDE VPL view.
	 *
	 * @param FromNode				A pointer to the node to generate a new tile for.
	 * @param Completion			The metadata about this completion item to render in the NTM.
	 * @param TargetStack			The stack for new fragments and tiles.
	 * @param IndentLevel			The current indentation level for the tiles.
	 * @param TileType				The type of tile that is to be created.
	 *
	 * @return						The locus of the new tile that has been generated.
	 */
	static FTileLoc GenerateNTMTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const uLang::VerseAssist::SCompletionItem& Completion, FTileGenTarget& TargetStack, const int32 IndentLevel, Verse::ETileSkin TileType, TFunctionRef<void()> InnerTileGen);
	static FTileLoc BeginTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, FTileGenTarget& TargetStack, const int32 IndentLevel, Verse::ETileSkin TileType, bool bBold = false);
	static void EndTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const FTileLoc& FirstTileLoc, FTileGenTarget& TargetStack, const int32 IndentLevel, bool bDontClearTS = false);

	static bool DetermineIfTileHasDot(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const CSnippetView::FSemanticInfo& SemanticInfo);
	static Verse::ETileSkin DetermineTileSkin(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const CSnippetView::FSemanticInfo& SemanticInfo, bool bIsFirstTile = false, bool bIsRoundedTile = false);
	static Verse::ETileSkin DetermineTextTileSkin(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, bool bIsFirstTile);
	static void ApplyFormatter(const Formatter::FFormatter& Fmter, const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const TSharedRef<Verse::FTileGroup>& FromNodeTileGroup, FTileGenTarget& TargetStack, const int32 IndentLevel);

	static int32 IndexOfLastIdent(const Verse::Vst::Node* FromNode);

	struct FPrepassReturn
	{
		FVector2D TileRenderSize;
		FVector2D TileLayoutSize;
		float LineHeight;
	};

	static FVector2D PrepassLines(FSlateFontMeasure& FontMeasureService, TArray<TSharedRef<FTileLine>>& Lines, const float PrepassScale);
	static bool IsEndOfScopeLine(const TArray<TSharedRef<Verse::FTile>>& Tiles);
	static FPrepassReturn PrepassTiles(FSlateFontMeasure& FontMeasureService, const TArray<TSharedRef<Verse::FTile>>& Tiles, int32 Depth, const float PrepassScale, const float InversePrepassScale, float LineHeightAtParent, FVector2D TileScalar = FVector2D(EForceInit::ForceInitToZero));
	static void ArrangeLines(TArray<TSharedRef<FTileLine>>& Lines);
	static void ArrangeTiles(const TArray<TSharedRef<Verse::FTile>>& Tiles, const float AvailableSpaceY, FVector2D CurrentLowerLeft);

	static void VerifyFormatters(const TArray<Formatter::FFormatter>& VerifyMe);
}

Verse::Vst::TNodePtr<Verse::Vst::Node> VplSnippetView_Impl::FindParentForChild(const Verse::Vst::TNodeRef<Verse::Vst::Node>& RootNode, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child)
{
	for (const Verse::Vst::TNodePtr<Verse::Vst::Node> SomeChild : RootNode->GetChildren())
	{
		if (SomeChild == Child)
		{
			return RootNode;
		}
	}

	for (const Verse::Vst::TNodePtr<Verse::Vst::Node> SomeChild : RootNode->GetChildren())
	{
		if (const Verse::Vst::TNodePtr<Verse::Vst::Node> FoundParent = FindParentForChild(SomeChild.AsRef(), Child))
		{
			return FoundParent;
		}
	}

	return Verse::Vst::TNodePtr<Verse::Vst::Node>();
}

TSharedRef<Verse::FTile> VplSnippetView_Impl::MakeScopeCloseTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& ForNode)
{
	const FVplThemeManager::FTileTripple *ColorTripple = &FVplThemeManager::Get()->GetColorTripple(ForNode);

	if (ForNode->GetElementType() == Verse::EVstNodeType::Clause && ensureMsgf(ForNode->GetParent(), TEXT("A clause is not valid without a parent")))
	{
		ColorTripple = &FVplThemeManager::Get()->GetColorTripple(ForNode->AccessParent()->GetSharedSelf());
	}

	const TSharedRef<Verse::FTile> ScopeCloseTile = MakeShared<Verse::FScopeClose>(ForNode, Verse::ETileSkin::ScopeCloseTile, ColorTripple);

	return ScopeCloseTile;
}

TSharedRef<Verse::FTile> VplSnippetView_Impl::MakeInterlineTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& ForNode)
{
	const FVplThemeManager::FTileTripple *ColorTripple = &FVplThemeManager::Get()->GetColorTripple(ForNode);

	const TSharedRef<Verse::FTile> InterlineTile = MakeShared<Verse::FInterline>(ForNode, Verse::ETileSkin::InterlineTile, ColorTripple);

	return InterlineTile;
}

static FTileLoc VplSnippetView_Impl::BeginTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, FTileGenTarget& TargetStack, const int32 IndentLevel, Verse::ETileSkin TileType, bool bBold)
{
	// Start a new tile on a new line
	const bool bIsPlaceholder = FromNode->GetElementType() == Verse::Vst::NodeType::Placeholder;
	const TSharedRef<Verse::FTileGroup> NewTileRef = MakeShared<Verse::FTileGroup>(FromNode, bIsPlaceholder, TileType, &FVplThemeManager::Get()->GetDefaultColor());
	Verse::FTileGroup& NewTile = NewTileRef->AsGroup();
	NewTileRef->SetHasDot(DetermineIfTileHasDot(FromNode, TargetStack.SemanticInfo));
	FTileLoc FirstTileLoc;

	const Verse::Vst::TNodeRef<Verse::Vst::Node>& Vst = FromNode;
	const uLang::CSemanticProgram& SemanticProgram = *TargetStack.SemanticInfo.SemanticProgram;

	const uLang::CTypeBase* ResultType = nullptr;
	if (const uLang::CAstNode* SemanticAstNode = Vst->GetMappedAstNode())
	{
		if (const uLang::CExpressionBase* Expression = SemanticAstNode->AsExpression())
		{
			if (Expression->IsAnalyzed())
			{
				ResultType = Expression->GetResultType(SemanticProgram);

				uLang::CUTF8StringView Name;
				if (ResultType)
				{
					const uLang::CNormalType& ResultNormalType = ResultType->GetNormalType();
					if (!ResultNormalType.IsA<uLang::CTypeType>())
					{
						if (const uLang::CNominalType* NominalType = ResultNormalType.AsNominalType())
						{
							Name = NominalType->Definition()->AsNameStringView();
						}
					}
					NewTileRef->KindViaSemanticPass = (int32)ResultNormalType.GetKind();
				}
				else
				{
					NewTileRef->KindViaSemanticPass = (int32)uLang::ETypeKind::Unknown;
				}
				NewTileRef->NameViaSemanticPass = Name;
			}
		}
	}

	if (TargetStack.bNewLinePending)
	{
		TargetStack.bNewLinePending = false;
		// Start a new line; stack the tile there
		TargetStack.NewLine(NewTileRef, IndentLevel);
		FirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), NewTileRef };
	}
	else
	{
		// Stack the new tile onto an existing one.
		TargetStack.AppendTile(NewTileRef);
		FirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), NewTileRef };
	}

	if (FromNode->GetElementType() == Verse::EVstNodeType::Clause && ensureMsgf(FromNode->GetParent(), TEXT("A clause is not valid without a parent")))
	{
		NewTile.ColorTripple = &FVplThemeManager::Get()->GetColorTripple(FromNode->AccessParent()->GetSharedSelf());
		NewTile.SetIsDivider(true);
	}
	else
	{
		NewTile.ColorTripple = &FVplThemeManager::Get()->GetColorTripple(FromNode);
	}

	// Apply formatters to traverse the Vst and generate Tiles/TileFragments that represent the code
	{
		using namespace Formatter;
		int32 NodeTypeAsInt = FromNode->GetElementTypeInt();
		const FFormatter& NodeFormatter = NodeTypeAsInt < Formatters.Num() ? Formatters[NodeTypeAsInt] : Formatter::DefaultFormatter;
		ApplyFormatter(NodeFormatter, FromNode, NewTileRef, TargetStack, IndentLevel);
	}

	return FirstTileLoc;
}

static void VplSnippetView_Impl::EndTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const FTileLoc& FirstTileLoc, FTileGenTarget& TargetStack, const int32 IndentLevel, bool bDontClearTS)
{
	FTileLoc LastTileLoc;
	const bool bClosingScope = (FirstTileLoc.Line->GetLineIndex() < (TargetStack.OutLines.Num() - 1) && !FirstTileLoc.Line->GetScopesOpened().IsEmpty() && FirstTileLoc.Line->GetScopesOpened()[0].Pin()->GetVstNode() == FromNode);

	if (bClosingScope && FromNode->AccessParent()
		&& (FromNode->AccessParent()->GetElementType() != Verse::EVstNodeType::FlowIf)
		&& FromNode->GetElementType() != Verse::EVstNodeType::Clause)
	{
		const auto ClosingTile = MakeScopeCloseTile(FromNode);
		TargetStack.NewLine(ClosingTile, IndentLevel);
		LastTileLoc = FTileLoc{ TargetStack.OutLines.Last(), ClosingTile };
	}
	else
	{
		LastTileLoc = FTileLoc{ FirstTileLoc.Line, FirstTileLoc.Tile };
	}

	// We are done generating tiles for this node; update the map with first and last tiles associated with it
	TargetStack.VstToTile.Add(FromNode, FTileRange(FirstTileLoc, LastTileLoc));

	TargetStack.PopStack();
	
	TargetStack.bNewLinePending = TargetStack.bNewLinePending || FromNode->HasNewLinesAfter();
}

// TODO: (YiLiangSiew) Need to rework this to just be iterative DFS drawing of the tiles directly, no special casing.
// This will guarantee a 1:1 match with the VST directly and remove the need for these branches.
FTileLoc VplSnippetView_Impl::GenerateTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, FTileGenTarget& TargetStack, const int32 IndentLevel, Verse::ETileSkin TileType, TFunctionRef<void()> InnerTileGen, bool bBold)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VplSnippetView_Impl::GenerateTile);

	// Render attributes on line above tile
	const Verse::Vst::TNodePtr<Verse::Vst::Clause> AuxNode = FromNode->GetAux();
	if (FromNode->HasAttributes() && !FromNode->IsA<Verse::Vst::Identifier>())
	{
		// TODO: (YiLiangSiew) This is a really HACKy way to prevent double-rendering of attributes, but we'll just search
		// immediate children and check that the attributes are all of type "prepend"; if so, we render them as if they are one line
		// above, regardless of their actual locus position.
		bool bShouldRenderAttributesAbove = true;
		for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& CurNode : AuxNode->GetChildren())
		{
			if (CurNode->IsA<Verse::Vst::Clause>())
			{
				const Verse::Vst::Clause& CurClause = CurNode->As<Verse::Vst::Clause>();
				if (CurClause.GetForm() != Verse::Vst::Clause::EForm::IsPrependAttributeHolder)
				{
					bShouldRenderAttributesAbove = false;
					break;
				}
			}
		}
		if (bShouldRenderAttributesAbove == true)
		{
			const TSharedRef<Verse::FTileGroup> AttrGroup = MakeShared<Verse::FTileGroup>(AuxNode.AsRef(), false, Verse::ETileSkin::AttributeTile, &FVplThemeManager::Get()->GetColorTripple(AuxNode.AsRef()));
			TargetStack.NewLine(AttrGroup, IndentLevel);
			TargetStack.OutLines.Last()->AppendScopeOpen(AttrGroup);
			TargetStack.bNewLinePending = false;
			const FTileLoc AttrFirstTileLoc = FTileLoc{TargetStack.OutLines.Last(), AttrGroup};
			TargetStack.AppendTile(MakeShared<Verse::FImageTile>(AuxNode.AsRef(), Verse::ETileSkin::InsertElementSymbol, &FVplThemeManager::Get()->GetDefaultColor()));
			const FTileLoc AttrLastTileLoc = GenerateTile(
				AuxNode.AsRef(), TargetStack, IndentLevel, DetermineTileSkin(AuxNode.AsRef(), TargetStack.SemanticInfo), []() {}, true);
			TargetStack.VstToTile.Add(AuxNode.AsRef(), FTileRange(AttrFirstTileLoc, AttrLastTileLoc));
			TargetStack.PopStack();
			TargetStack.bNewLinePending = true;
		}
	}

	TargetStack.GenerateComments(FromNode, IndentLevel);

	if (const bool IsAttribute = FromNode->GetParent() && FromNode->GetParent()->GetParent() && FromNode->GetParent()->IsA<Verse::Vst::Clause>() && FromNode->GetParent()->GetParent()->GetAux() == FromNode->GetParent())
	{
		FromNode->SetNewLineAfter(false);
	}

	//(jcotton) Why is Clause handling here?
	// Most clauses do NOT have tiles and thus we do not want to call 'Begin Tile' on the clause which generates a tile for it.
	// Clauses that DO have tiles (Aux, Hats, etc) are all handled differently and it is easier to do that from their parents ApplyFormatter 'Case' or here in 'GenerateTile' where we know the context of the clause.
	if (FromNode->IsA<Verse::Vst::Clause>())
	{
		FTileLoc LastTileLoc;
		for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& ChildOfClause : FromNode->GetChildren())
		{
			LastTileLoc = GenerateTile(ChildOfClause, TargetStack, IndentLevel, DetermineTileSkin(ChildOfClause, TargetStack.SemanticInfo), InnerTileGen);
		}
		return LastTileLoc;		
	}
	else
	{
		const FTileLoc FirstTileLoc = BeginTile(FromNode, TargetStack, IndentLevel, TileType);
		InnerTileGen();
		EndTile(FromNode, FirstTileLoc, TargetStack, IndentLevel);
		return FirstTileLoc;
	}
}

/// This version of `GenerateTile` is meant to be called when doing so from the New Tile Menu. It draws additional
/// tiles that contain useful metadata
FTileLoc VplSnippetView_Impl::GenerateNTMTile(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const uLang::VerseAssist::SCompletionItem& Completion, FTileGenTarget& TargetStack, const int32 IndentLevel, Verse::ETileSkin TileType, TFunctionRef<void()> InnerTileGen)
{
	FText TypeText;
	Verse::ETileSkin IconStyle = Verse::ETileSkin::HiddenTile;
	switch (Completion.Kind)
	{
	case uLang::LSP::ECompletionItemKind::Text:
		TypeText = FText::FromString("Text");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Method:
		TypeText = FText::FromString("Method");
		IconStyle = Verse::ETileSkin::function_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Function:
		TypeText = FText::FromString("Function");
		IconStyle = Verse::ETileSkin::function_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Constructor:
		TypeText = FText::FromString("Constructor");
		IconStyle = Verse::ETileSkin::function_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Field:
		TypeText = FText::FromString("Field");
		break;
	case uLang::LSP::ECompletionItemKind::Variable:
		TypeText = FText::FromString("Variable");
		IconStyle = Verse::ETileSkin::variable_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Class:
		TypeText = FText::FromString("Class");
		IconStyle = Verse::ETileSkin::class_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Interface:
		TypeText = FText::FromString("Interface");
		IconStyle = Verse::ETileSkin::class_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Module:
		TypeText = FText::FromString("Module");
		IconStyle = Verse::ETileSkin::module_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Property:
		TypeText = FText::FromString("Property");
		IconStyle = Verse::ETileSkin::variable_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Unit:
		TypeText = FText::FromString("Unit");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Value:
		TypeText = FText::FromString("Value");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Enum:
		TypeText = FText::FromString("Enum");
		IconStyle = Verse::ETileSkin::enum_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Keyword:
		TypeText = FText::FromString("Keyword");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Snippet:
		TypeText = FText::FromString("Snippet");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Color:
		TypeText = FText::FromString("Color");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::File:
		TypeText = FText::FromString("File");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Reference:
		TypeText = FText::FromString("Reference");
		IconStyle = Verse::ETileSkin::variable_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Folder:
		TypeText = FText::FromString("Folder");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::EnumMember:
		TypeText = FText::FromString("EnumMember");
		IconStyle = Verse::ETileSkin::enum_member_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Constant:
		TypeText = FText::FromString("Constant");
		IconStyle = Verse::ETileSkin::value_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Struct:
		TypeText = FText::FromString("Struct");
		IconStyle = Verse::ETileSkin::class_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Event:
		TypeText = FText::FromString("Event");
		IconStyle = Verse::ETileSkin::variable_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Operator:
		TypeText = FText::FromString("Operator");
		IconStyle = Verse::ETileSkin::function_icon;
		break;
	case uLang::LSP::ECompletionItemKind::TypeParameter:
		TypeText = FText::FromString("TypeParameter");
		IconStyle = Verse::ETileSkin::class_icon;
		break;
	case uLang::LSP::ECompletionItemKind::Invalid:
	default:
		break;
	}

	// TODO: (YiLiangSiew) Because BeginTile forces a new line, need to draw after for now...need to maybe re-factor a bit
	// how GenerateTile and BeginTile work.
	FTileLoc FirstTileLoc = GenerateTile(FromNode, TargetStack, IndentLevel, TileType, InnerTileGen);

	if (IconStyle != Verse::ETileSkin::HiddenTile)
	{
		const TSharedRef<Verse::FTileGroup> GroupTileIcon =
			MakeShared<Verse::FTileGroup>(FromNode, false, Verse::ETileSkin::HiddenTile, &FVplThemeManager::Get()->GetDefaultColor());
		TargetStack.AppendTile(GroupTileIcon);
		TSharedRef<Verse::FImageTile> IconTile = MakeShared<Verse::FImageTile>(FromNode, IconStyle);
		TargetStack.AppendTile(IconTile);
		TargetStack.PopStack();
	}

	if (!TypeText.IsEmpty())
	{
		const TSharedRef<Verse::FTileGroup> GroupTileType =
			MakeShared<Verse::FTileGroup>(FromNode, false, Verse::ETileSkin::AttributeTile, &FVplThemeManager::Get()->GetDefaultColor());
		TargetStack.AppendTile(GroupTileType);
		TSharedRef<Verse::FTextTile> TextTile =
			MakeShared<Verse::FTextTile>(FromNode, TypeText, false, Verse::ETileSkin::DefaultText);
		TargetStack.AppendTile(TextTile);
		TargetStack.PopStack();
	}

	const FText ReturnTypeString = FText::FromString(FULangConversionUtils::ULangStrToFString(Completion.DisplayType));
	if (!ReturnTypeString.IsEmpty())
	{
		const TSharedRef<Verse::FTileGroup> GroupTileReturnType =
			MakeShared<Verse::FTileGroup>(FromNode, false, Verse::ETileSkin::RoundedTile_Dotted_L, &FVplThemeManager::Get()->GetDefaultColor());
		TargetStack.AppendTile(GroupTileReturnType);
		TSharedRef<Verse::FTextTile> ReturnTypeTile =
			MakeShared<Verse::FTextTile>(FromNode, ReturnTypeString, false, Verse::ETileSkin::DefaultText);
		TargetStack.AppendTile(ReturnTypeTile);
		TargetStack.PopStack();
	}

	const FText DetailText = FText::FromString(FULangConversionUtils::ULangStrToFString(Completion.Detail));
	if (!DetailText.IsEmpty())
	{
		const TSharedRef<Verse::FTileGroup> GroupTileDetail =
			MakeShared<Verse::FTileGroup>(FromNode, false, Verse::ETileSkin::RoundedTile_Dotted_L, &FVplThemeManager::Get()->GetDefaultColor());
		TargetStack.AppendTile(GroupTileDetail);
		TSharedRef<Verse::FTextTile> DetailTile =
			MakeShared<Verse::FTextTile>(FromNode, DetailText, false, Verse::ETileSkin::DefaultText);
		TargetStack.AppendTile(DetailTile);
		TargetStack.PopStack();
	}

	return FirstTileLoc;
}

static bool VplSnippetView_Impl::DetermineIfTileHasDot(
	const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const CSnippetView::FSemanticInfo& SemanticInfo)
{
	// Do not attempt to populate for RHS of type specs
	if (IsRHSTypeSpecDecendent(FromNode, 5))
	{
		return false;
	}

	// There are a number of ways to optmize this
	// #JIRA: SOL-2000 Optimize Dot Determination
	// #JIRA: SOL-1973 - Linker Error in VerseAssist
	uLang::TArrayG<uLang::VerseAssist::SCompletionItem, uLang::TDefaultElementAllocator<uLang::CHeapRawAllocator>> Items;
	if (FromNode->GetElementType() == Verse::EVstNodeType::Identifier)
	{
		return uLang::VerseAssist::AccumulateSCompletionItemsFromVstNode(
			*FromNode, uLang::VerseAssist::ESearchFilters::All, *SemanticInfo.SemanticProgram, Items) > 0;
	}
	else
	{
		return false;
	}
}

static int32 VplSnippetView_Impl::IndexOfLastIdent(const Verse::Vst::Node* FromNode)
{
	if (FromNode)
	{
		using Op = Verse::Vst::PrePostCall::Op;
		for (int32 i = FromNode->GetChildCount() - 1; i >= 0; i--)
		{
			if (FromNode->GetChild(i)->GetTag<Op>() == Op::DotIdentifier || FromNode->GetChild(i)->GetElementType() == Verse::EVstNodeType::Identifier)
			{
				return i;
			}
		}
	}
	return -1;
}

Verse::ETileSkin VplSnippetView_Impl::DetermineTileSkin(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, const CSnippetView::FSemanticInfo& SemanticInfo, bool bIsFirstTile, bool bIsRoundedTile)
{
	Verse::ETileSkin TileSkin = Verse::ETileSkin::DefaultTile;
	switch (FromNode->GetElementType())
	{
	case Verse::EVstNodeType::FlowIf:				TileSkin = Verse::ETileSkin::ScopedConditional;			break;
	case Verse::EVstNodeType::Control:				TileSkin = Verse::ETileSkin::ReturnTile;				break;
	case Verse::EVstNodeType::Placeholder:			TileSkin = Verse::ETileSkin::PlaceholderTile;			break;
	case Verse::EVstNodeType::PrePostCall:			TileSkin = Verse::ETileSkin::HiddenTile;				break;
	case Verse::EVstNodeType::TypeSpec:				TileSkin = Verse::ETileSkin::HiddenTile;				break;
	case Verse::EVstNodeType::Lambda:				TileSkin = Verse::ETileSkin::HiddenTile;	            break;
	case Verse::EVstNodeType::Clause:				TileSkin = Verse::ETileSkin::HiddenTile;	            break;
// 	case EVstNodeType::IntLiteral:					TileSkin = ETileSkin::DefaultTile;						break;
// 	case EVstNodeType::FloatLiteral:				TileSkin = ETileSkin::DefaultTile;						break;
// 	case EVstNodeType::StringLiteral:				TileSkin = ETileSkin::DefaultTile;						break;
// 	case EVstNodeType::BinaryOpAddSub:				TileSkin = ETileSkin::DefaultTile;						break;
// 	case EVstNodeType::BinaryOpCompare:				TileSkin = ETileSkin::DefaultTile;						break;
// 	case EVstNodeType::BinaryOpLogical:				TileSkin = ETileSkin::DefaultTile;						break;
// 	case EVstNodeType::BinaryOpMulDivInfix:				TileSkin = ETileSkin::DefaultTile;						break;
//	case EVstNodeType::BinaryOpRange:				TileSkin = ETileSkin::DefaultTile;						break;
//	case EVstNodeType::BinaryOpArrow:				TileSkin = ETileSkin::DefaultTile;						break;
// 	case EVstNodeType::Assignment:					TileSkin = ETileSkin::DefaultTile;						break;
//	case EVstNodeType::Identifier:
	default: break;
	}

	// @stanley.hayes special overrides like this will pile up here, we need to consider a more generic solution. Perhaps determineTile override lambdas in formatters?
	if (const bool bParentIsClauseForFunction = FromNode->AccessParent() && FromNode->AccessParent()->GetElementType() == Verse::EVstNodeType::Clause &&  FromNode->AccessParent()->AccessParent() &&  FromNode->AccessParent()->AccessParent()->GetElementType() == Verse::EVstNodeType::Lambda)
	{
		TileSkin = Verse::ETileSkin::DefaultTile_NoPadding;
	}

	if(const bool bParentIsTypeSpec = FromNode->AccessParent() && FromNode->AccessParent()->GetElementType() == Verse::EVstNodeType::TypeSpec)
	{
		TileSkin = bIsFirstTile ? Verse::ETileSkin::DefaultTile_NoPadding : Verse::ETileSkin::DefaultTile_Solid_L;
	}
	// select the proper asset to be used if we are dot syntax
	const bool bHasDot = DetermineIfTileHasDot(FromNode, SemanticInfo);

	const bool bIsRoundedTileForMemberAccess = false;

	//From @Jay - Dot logic here (and below) currently does nothing as all Dotted tile skins are assigned to basic tile skins atm to lower required assets.
	//This should be kept however as the longterm plan is to re-implement different tile skins with cutouts for dots...
	const bool bParentIsPrePostCall = FromNode->AccessParent() && FromNode->AccessParent()->GetElementType() == Verse::EVstNodeType::PrePostCall;
	const bool bParentIsTypeSpec = FromNode->AccessParent() && FromNode->AccessParent()->GetElementType() == Verse::EVstNodeType::TypeSpec;

	if (bHasDot)
	{
		if(bParentIsTypeSpec)
			TileSkin = bIsRoundedTileForMemberAccess ? Verse::ETileSkin::RoundedTile_Dotted_LR : Verse::ETileSkin::DefaultTile_Dotted_LR;

		else
			TileSkin = bIsRoundedTileForMemberAccess ? Verse::ETileSkin::RoundedTile_Dotted_R_E : Verse::ETileSkin::DefaultTile_Dotted_R_E;
	}

	if (bParentIsPrePostCall)
	{
		using PpcOp = Verse::Vst::PrePostCall::Op;
		const auto ThisOp = FromNode->GetTag<PpcOp>();
		if (ThisOp == PpcOp::DotIdentifier || ThisOp == PpcOp::Expression)
		{
			using Op = Verse::Vst::PrePostCall::Op;
			TArray<int32_t> IdentifierIdxs;
			const Verse::Vst::TNodePtr<Verse::Vst::Node> ParentOfUserSelectedNode = FromNode->AccessParent()->GetSharedSelf();
			for (int32_t ChildIdx = 0; ChildIdx < ParentOfUserSelectedNode->AccessChildren().Num(); ChildIdx++)
			{
				if ((ParentOfUserSelectedNode->AccessChildren()[ChildIdx]->IsA<Verse::Vst::Clause>() && ParentOfUserSelectedNode->AccessChildren()[ChildIdx]->As<Verse::Vst::Clause>().GetTag<Op>() == Op::DotIdentifier)
					|| ParentOfUserSelectedNode->AccessChildren()[ChildIdx]->GetElementType() == Verse::Vst::NodeType::Identifier)
				{
					IdentifierIdxs.Add(ChildIdx);
				}
			}

			int32 LastClauseIdx = IndexOfLastIdent(FromNode->AccessParent());
			const bool bIsOnlyTile = LastClauseIdx == -1 || IdentifierIdxs.Num() == 1;
			const bool bIsLastTile = !bIsOnlyTile && ParentOfUserSelectedNode->AccessChildren()[LastClauseIdx] == FromNode;

			if (bIsOnlyTile)
			{
				TileSkin = bIsRoundedTile ? Verse::ETileSkin::RoundedTile_Sunken : Verse::ETileSkin::DefaultTile_Sunken;
			}
			else if (bIsFirstTile)
			{
				TileSkin = bIsRoundedTile ? Verse::ETileSkin::RoundedTile_Dotted_R : Verse::ETileSkin::DefaultTile_Dotted_R;
			}
			else if (bIsLastTile)
			{
				if (bHasDot)
				{
					TileSkin = bIsRoundedTile ? Verse::ETileSkin::RoundedTile_Dotted_LR_E : Verse::ETileSkin::DefaultTile_Dotted_LR_E;

				}
				else
				{
					TileSkin = bIsRoundedTile ? Verse::ETileSkin::RoundedTile_Dotted_L : Verse::ETileSkin::DefaultTile_Dotted_L;
				}
			}
			else // This is a tile with a dot on both sides
			{
				TileSkin = bIsRoundedTile ? Verse::ETileSkin::RoundedTile_Dotted_LR : Verse::ETileSkin::DefaultTile_Dotted_LR;
			}
		}
	}

	return TileSkin;
}

Verse::ETileSkin VplSnippetView_Impl::DetermineTextTileSkin(const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode, bool bIsFirstTile)
{
	Verse::ETileSkin TileSkin = Verse::ETileSkin::DefaultText;
	switch (FromNode->GetElementType())
	{
	case Verse::Vst::NodeType::FlowIf:
	case Verse::Vst::NodeType::Control:
		TileSkin = Verse::ETileSkin::ReturnTextTile;
		break;
	default:
		TileSkin = Verse::ETileSkin::DefaultText;
		break;
	}

	if (const bool bParentIsTypeSpec = FromNode->AccessParent() && FromNode->AccessParent()->GetElementType() == Verse::EVstNodeType::TypeSpec)
	{
		return Verse::ETileSkin::DefaultText_ExtraPadding;
	}

	return TileSkin;
}

void VplSnippetView_Impl::ApplyFormatter(const Formatter::FFormatter& Fmter, const Verse::Vst::TNodeRef<Verse::Vst::Node>& FromNode,
	const TSharedRef<Verse::FTileGroup>& FromNodeTileGroup, FTileGenTarget& TargetStack, const int32 IndentLevel)
{
	using namespace Formatter;

	int32 VstChildIndex = 0;
	const int32 NumVstChildren = FromNode->GetChildCount();

	for (const FGroup& FmtGroup : Fmter.GetGroups())
	{
		bool bAdvanceFmtGroup = false;

		bool bIsFirstFmt = &FmtGroup == &Fmter.GetGroups()[0];

		while (!bAdvanceFmtGroup)
		{
			// We are about to process a new group. If this group requires a
			// child, we check that there is a child satisfying those conditions
			// before processing the group.
			const bool bSkipGroup = FmtGroup.RequiresChild() && (
				VstChildIndex >= NumVstChildren ||
				(FmtGroup.NeedToMatchTag() && FmtGroup.GetTagToMatch() != FromNode->GetChild(VstChildIndex)->GetTag<uint8_t>())
			);
			// Render every element of this format group.
			for (int32 FormatterIndex = 0; !bSkipGroup && FormatterIndex < FmtGroup.GetElts().Num(); FormatterIndex++)
			{
				const FFmt_Element& Instruction = FmtGroup.GetElts()[FormatterIndex];

				switch (static_cast<EFmtType>(Instruction.GetCurrentSubtypeIndex()))
				{
				default: check(false); break;
				case EFmtType::Fmt_Text:
				{
					if (Instruction.GetSubtype<FFmt_Text>().GetIsDivider())
					{
						const TSharedRef<Verse::FTileGroup> NewGroupTile = MakeShared<Verse::FTileGroup>(FromNode, false, Verse::ETileSkin::DividerTile, &FVplThemeManager::Get()->GetDefaultColor());
						NewGroupTile->SetIsDivider(true);
						NewGroupTile->ColorTripple = &FVplThemeManager::Get()->GetColorTripple(FromNode);
						TargetStack.NewLine(NewGroupTile, IndentLevel);
					}

					const FFmt_Text FmtText = Instruction.GetSubtype<FFmt_Text>();
					TSharedRef<Verse::FTextTile> Tile = MakeShared<Verse::FTextTile>(FromNode, FmtText.GetText(), FmtText.GetIsBold(), FmtText.GetText().IsEmptyOrWhitespace() ? Verse::ETileSkin::EmptyTextTile : DetermineTextTileSkin(FromNode, bIsFirstFmt));
					Tile->SetIsDivider(Instruction.GetSubtype<FFmt_Text>().GetIsDivider());
					Tile->SetIsCosmeticOnly(FmtText.GetIsCosmeticOnly());
					Tile->SetHasDot(DetermineIfTileHasDot(FromNode, TargetStack.SemanticInfo));
					{

					const Verse::Vst::TNodeRef<Verse::Vst::Node>& Vst = FromNode;
					const uLang::CSemanticProgram& SemanticProgram = *TargetStack.SemanticInfo.SemanticProgram;

					const uLang::CTypeBase* ResultType = nullptr;
					if (const uLang::CAstNode* SemanticAstNode = Vst->GetMappedAstNode())
					{
						if (const uLang::CExpressionBase* Expression = SemanticAstNode->AsExpression())
						{
							if (Expression->IsAnalyzed())
							{
								ResultType = static_cast<const uLang::CExpressionBase*>(SemanticAstNode)->GetResultType(SemanticProgram);
							}
						}
					}
					}

					TargetStack.AppendTile(Tile);
				} break;

				case EFmtType::Fmt_TextChooser:
				{
					const FFmt_TextChooser& Fmt_TextChooser = Instruction.GetSubtype<FFmt_TextChooser>();
					const Verse::Vst::TNodePtr<Verse::Vst::Node> TextChooserNode = !Fmt_TextChooser.ShouldReferenceChildren() ? FromNode : FromNode->GetChild(VstChildIndex);
					FText TextChoice = Fmt_TextChooser.Choose(TextChooserNode->GetTag<uint8>());

					// Checking if this is a definition with no type spec i.e. 'A := b' rather than 'A:int = b'
					if (const Verse::Vst::Definition* Definition = FromNode->AsNullable<Verse::Vst::Definition>())
					{
						if (const Verse::Vst::TypeSpec* TypeSpec = Definition->GetOperandLeft()->AsNullable<Verse::Vst::TypeSpec>())
						{
							if (!TypeSpec->HasLhs())
							{
								TextChoice = Keywords.DefineNoTypeSpec;
							}
						}
					}

					TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, TextChoice, Fmt_TextChooser.IsBold(), TextChoice.IsEmptyOrWhitespace() ? Verse::ETileSkin::EmptyTextTile : DetermineTextTileSkin(FromNode, bIsFirstFmt)));
				} break;

				case EFmtType::Fmt_Img:
				{
					const FFmt_Img FmtImg = Instruction.GetSubtype<FFmt_Img>();
					TSharedRef<Verse::FImageTile> Tile = MakeShared<Verse::FImageTile>(FromNode, FmtImg.GetTileSkin());
					Tile->SetIsCosmeticOnly(FmtImg.GetIsCosmeticOnly());
					Tile->SetHasDot(DetermineIfTileHasDot(FromNode, TargetStack.SemanticInfo));
					TargetStack.AppendTile(Tile);
				} break;

				case EFmtType::Fmt_Child: ProcessAsChild:
				{
					const Verse::Vst::TNodeRef<Verse::Vst::Node> CurrentChild = FromNode->GetChild(VstChildIndex);
					GenerateTile(CurrentChild, TargetStack, IndentLevel + 1, DetermineTileSkin(CurrentChild, TargetStack.SemanticInfo, bIsFirstFmt));
				} break;

				case EFmtType::Fmt_Intrinsic:
				{
					switch (FromNode->GetElementType())
					{
						case Verse::Vst::NodeType::FlowIf:
						{
							// FlowIf Vst Structure
							//
							//	if
							//		clause - comment associated with conditional
							//		clause - conditional | children: [conditonal]
							//		clause - then_body	 | children: [body logic] --> 'Then' after 1st Condition not guaranteed...
							//		clause - comment associated with conditional
							//		clause - conditonal  | children: [conditonal]
							//		clause - then_body	 | children: [body logic]
							//		clause - else_body   | children: [body logic]

							// (jcotton) In this logic we are using a single scope and 'stacking' and 'unstacking' the FlowIf's clause children tiles to prevent scope generation by 'newlines'
							// this stops us from having illogical insertion points at the end of 'scopes' that would be created if we allowed each FlowIf clause to create its own.

							using ClauseTag = Verse::Vst::FlowIf::ClauseTag;
							TSharedRef<Verse::FTile> FlowIfTile = TargetStack.TargetStack.Last().Pin().ToSharedRef();
							const FVplThemeManager::FTileTripple* Color = &FVplThemeManager::Get()->GetColorTripple(FromNode);
							FTileLoc FirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), FlowIfTile };
							FTileLoc LastTileLoc;

							int32 indentLevel = IndentLevel;
							//bool bPendingThenTile = false;
							bool bConditionHasOneChild = true;
							bool bIsFirstIf = true;

							for (int32 i = 0; i < FromNode->AccessChildren().Num(); i++)
							{
								const Verse::Vst::TNodeRef<Verse::Vst::Node> Child = FromNode->AccessChildren()[i];
								ClauseTag ChildTag = Child->GetTag<ClauseTag>();
								
								if (ChildTag == ClauseTag::if_identifier)
								{
									if (FromNode->GetChildCount() - 1 < i + 1) 
									{
										ensure("How do we have an if_identifier without a condition?");
									}

									bConditionHasOneChild = FromNode->GetChild(i + 1)->GetChildCount() == 1;
									bIsFirstIf = i == 0;
									if (!bIsFirstIf)
									{
										indentLevel -= 1;
										const TSharedRef<Verse::FTileGroup> NewTileRef = MakeShared<Verse::FTileGroup>(Child, false, DetermineTileSkin(FromNode, TargetStack.SemanticInfo), Color);
										TargetStack.NewLine(NewTileRef, indentLevel);
										FirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), NewTileRef };
									}

									TargetStack.bNewLinePending = false;
									const FText& LeftText = bIsFirstIf ? !bConditionHasOneChild ? Keywords.SoloIf : Keywords.If : !bConditionHasOneChild ? Keywords.SoloElseIf : Keywords.ElseIf;
									TSharedRef<Verse::FTextTile> TextTile = MakeShared<Verse::FTextTile>(bIsFirstIf ? FromNode : Child, LeftText, false, Verse::ETileSkin::DefaultText, false, Color);
									TargetStack.AppendTile(TextTile);
									LastTileLoc = FTileLoc{ TargetStack.OutLines.Last(), TextTile};
									TargetStack.VstToTile.Add(Child, FTileRange(FirstTileLoc, LastTileLoc));
								}
								if (ChildTag == ClauseTag::condition)
								{
									//logic for multiline conditions
									if (!bConditionHasOneChild)
									{
										TargetStack.bNewLinePending = true;
										indentLevel += 1;
									}
									 
									LastTileLoc = GenerateTile(Child, TargetStack, indentLevel, DetermineTileSkin(Child, TargetStack.SemanticInfo));
									TargetStack.VstToTile.Add(Child, FTileRange(FirstTileLoc, LastTileLoc));

									if (!bIsFirstIf && ensure(!TargetStack.TargetStack.IsEmpty()))
									{
										TargetStack.TargetStack.Pop();
									}
								}
								else if (ChildTag == ClauseTag::then_body)
								{
									if (!bConditionHasOneChild)
									{
										indentLevel -= 1;
										const TSharedRef<Verse::FTileGroup> NewTileRef = MakeShared<Verse::FTileGroup>(Child, false, DetermineTileSkin(FromNode, TargetStack.SemanticInfo), Color);
										TargetStack.NewLine(NewTileRef, indentLevel, i == 0); //i==0==true forces new scope
										FirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), NewTileRef };
										const FText& LeftText = Keywords.Then;
										TargetStack.bNewLinePending = false;
										TargetStack.AppendTile(MakeShared<Verse::FTextTile>(Child, LeftText, false, Verse::ETileSkin::DefaultText, false, Color));
										TargetStack.TargetStack.Pop();
									}

									indentLevel += 1;
									TargetStack.bNewLinePending = true;
									LastTileLoc = GenerateTile(Child, TargetStack, indentLevel, DetermineTileSkin(Child, TargetStack.SemanticInfo));
									TargetStack.VstToTile.Add(Child, FTileRange(FirstTileLoc, LastTileLoc));
								}
								else if (ChildTag == ClauseTag::else_body)
								{
									indentLevel -= 1;
									const TSharedRef<Verse::FTileGroup> NewTileRef = MakeShared<Verse::FTileGroup>(Child, false, DetermineTileSkin(FromNode, TargetStack.SemanticInfo), Color);
									TargetStack.NewLine(NewTileRef, indentLevel);
									FirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), NewTileRef };
									const FText& LeftText = Keywords.Else;
									TargetStack.AppendTile(MakeShared<Verse::FTextTile>(Child, LeftText, false, Verse::ETileSkin::DefaultText, false, Color));
									TargetStack.TargetStack.Pop();

									TargetStack.bNewLinePending = true;
									indentLevel += 1;

									LastTileLoc = GenerateTile(Child, TargetStack, indentLevel, DetermineTileSkin(Child, TargetStack.SemanticInfo));
									TargetStack.VstToTile.Add(Child, FTileRange(FirstTileLoc, LastTileLoc));
								}
							}
						}
						break;
						case Verse::Vst::NodeType::PrePostCall:
						{
							using Op = Verse::Vst::PrePostCall::Op;
							bool bFirstIdentifier = true;

							FromNodeTileGroup->SetIsCosmeticOnly(true);  //(jcotton) not necessary for mouse-clicks as tile should not be visible... but needed for direct cursor moves

							const auto& Children = FromNode->GetChildren();
							const int32_t NumChildren = FromNode->GetChildCount();
							FTileLoc PreviousExpressionOrDotIdentifierLoc;

							for (int32_t i = 0; i < NumChildren; i += 1)
							{
								const auto& ThisChild = Children[i];
								switch (ThisChild->GetTag<Op>())
								{
								case Op::Expression:
								{
									PreviousExpressionOrDotIdentifierLoc = GenerateTile(ThisChild, TargetStack, IndentLevel + 1, DetermineTileSkin(ThisChild, TargetStack.SemanticInfo, bFirstIdentifier));
									bFirstIdentifier = false;
								}
								break;

								case Op::DotIdentifier:
								{
									const auto OpDotTile = MakeShared<Verse::FImageTile>(FromNode, Verse::ETileSkin::Dot);
									TargetStack.AppendTile(OpDotTile);
									const auto& DotIdentNode = ThisChild.As<Verse::Vst::Identifier>();
									PreviousExpressionOrDotIdentifierLoc = GenerateTile(ThisChild, TargetStack, IndentLevel, DetermineTileSkin(ThisChild, TargetStack.SemanticInfo, bFirstIdentifier));
								}
								break;

								case Op::Option:
								{
									const TSharedRef<Verse::FImageTile> Option = MakeShared<Verse::FImageTile>(ThisChild, PreviousExpressionOrDotIdentifierLoc.IsValid() ? Verse::ETileSkin::PostOption : Verse::ETileSkin::PrePointer);
									TargetStack.AppendTile(Option);
									TargetStack.VstToTile.Add(ThisChild, FTileLoc{ TargetStack.OutLines.Last(), Option });
								}
								break;

								case Op::Pointer:
								{
									const TSharedRef<Verse::FImageTile> Pointer = MakeShared<Verse::FImageTile>(ThisChild, PreviousExpressionOrDotIdentifierLoc.IsValid() ? Verse::ETileSkin::PostPointer : Verse::ETileSkin::PrePointer );
									Pointer->SetIsCosmeticOnly(false);
									TargetStack.AppendTile(Pointer);
									TargetStack.VstToTile.Add(ThisChild, FTileLoc{ TargetStack.OutLines.Last(), Pointer });
								}
								break;

								case Op::SureCall:
								case Op::FailCall:
								{
									// Case 1: Is a call after an Expr or Ident (may have pointer/optional inbetween)
									//
									// MyArr[i]							OR			MyArr^[i]
									// 
									//    PrePostCall								PrePostCall
									//		MyArr (Identifer | Expr)				  MyArr (Identifer | Expr)
									//      [] (Clause | FailCall)					  pointer (Clause | Pointer)
									//		  int (Identifer | NoTag)				  [] (Clause | FailCall)
									//												    int (Identifer | NoTag)
									// 
									// Case 2: Call is being used for data definition
									//   
									// MyArr^:[]int = array{}             OR		MyArr^:[][]int = array {array{}}		OR		... could be of any depth N
									// 
									//	  TypeSpec									  TypeSpec
									//	    PrePostCall								    PrePostCall	
									//		  MyArr (Identifer | Expr)					  MyArr (Identifer | Expr)
									//		  pointer (Clause | Pointer)				  pointer (Clause | Pointer)
									//	    PrePostCall									PrePostCall
									//		  [] (Clause | FailCall)					  [] (Clause | FailCall)
									//        int (Identifer | Expr)					  [] (Clause | FailCall)
									//													  int (Identifer | Expr)

									const bool bCanFail = ThisChild->GetTag<Op>() == Op::FailCall;
									const FText& LeftText = bCanFail ? Keywords.LBracket : Keywords.LParen;
									const FText& RightText = bCanFail ? Keywords.RBracket : Keywords.RParen;

									if (PreviousExpressionOrDotIdentifierLoc.IsValid()) // Case 1
									{
										const TSharedRef<Verse::FTileGroup> NewTileRef = MakeShared<Verse::FTileGroup>(ThisChild, false, PreviousExpressionOrDotIdentifierLoc.Tile->TileSkin, &FVplThemeManager::Get()->GetColorTripple(PreviousExpressionOrDotIdentifierLoc.Tile->GetVstNode()));
										TargetStack.AppendTile(NewTileRef);
										FTileLoc CallLocStart = FTileLoc{ TargetStack.OutLines.Last(), NewTileRef };

										TargetStack.AppendTile(MakeShared<Verse::FTextTile>(ThisChild, LeftText, false, Verse::ETileSkin::DefaultText, true));
										for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& ChildArg : ThisChild->GetChildren())
										{
											GenerateTile(ChildArg, TargetStack, IndentLevel + 1, DetermineTileSkin(ChildArg, TargetStack.SemanticInfo, bFirstIdentifier));

											if (!ChildArg->HasNewLinesAfter() && ChildArg != ThisChild->GetChildren().Last())
											{
												TargetStack.AppendTile(MakeShared<Verse::FTextTile>(ChildArg, FText::FromString(","), false, Verse::ETileSkin::ReturnTextTile));
											}
										}

										if (FromNode->AccessParent() && FromNode->AccessParent()->IsElementType(Verse::Vst::NodeType::TypeSpec) && FromNode->AccessParent()->GetChildCount() > 0 && FromNode->AccessParent()->GetChild(0) == FromNode)
										{
											TargetStack.AppendTile(MakeShared<Verse::FImageTile>(FromNode, Verse::ETileSkin::InsertElementSymbol, &FVplThemeManager::Get()->GetDefaultColor()));
										}

										TSharedRef<Verse::FTextTile> RightTextTile = MakeShared<Verse::FTextTile>(ThisChild, RightText, false, Verse::ETileSkin::DefaultText, false);
										RightTextTile->SetHasDot(DetermineIfTileHasDot(ThisChild, TargetStack.SemanticInfo));
										TargetStack.AppendTile(RightTextTile);
										FTileLoc CallLocEnd = FTileLoc{ TargetStack.OutLines.Last(), RightTextTile };

										// Render FunctionDecl attributes to the RHS of the right parameter bracket/paren
										const Verse::Vst::TNodePtr<Verse::Vst::Node> AuxNode = FromNode->GetAux();
										if (AuxNode.IsValid() && AuxNode->GetChildCount() > 0)
										{
											const TSharedRef<Verse::FTileGroup> AttrGroup = MakeShared<Verse::FTileGroup>(AuxNode.AsRef(), false, Verse::ETileSkin::AttributeTile, &FVplThemeManager::Get()->GetColorTripple(AuxNode.AsRef()));
											TargetStack.AppendTile(AttrGroup);
											TargetStack.bNewLinePending = false;
											const FTileLoc AttrFirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), AttrGroup };
											TargetStack.AppendTile(MakeShared<Verse::FImageTile>(AuxNode.AsRef(), Verse::ETileSkin::InsertElementSymbol, &FVplThemeManager::Get()->GetDefaultColor()));
											const FTileLoc AttrLastTileLoc = GenerateTile(AuxNode.AsRef(), TargetStack, IndentLevel, DetermineTileSkin(AuxNode.AsRef(), TargetStack.SemanticInfo) ,[](){}, true);
											TargetStack.VstToTile.Add(AuxNode.AsRef(), FTileRange(AttrFirstTileLoc, AttrLastTileLoc));
											TargetStack.PopStack();
										}
										
										TargetStack.VstToTile.Add(ThisChild, FTileRange(CallLocStart, CallLocEnd));
										TargetStack.PopStack();
									}
									else // Case 2
									{
										FTileLoc FirstTileLoc;
										TargetStack.AppendTile((FirstTileLoc.Tile=MakeShared<Verse::FTextTile>(ThisChild, LeftText, true, Verse::ETileSkin::DefaultText, true)).ToSharedRef());
										FirstTileLoc.Line = TargetStack.OutLines.Last();
										for (const auto& ChildArg : ThisChild->GetChildren())
										{
											GenerateTile(ChildArg, TargetStack, IndentLevel + 1, DetermineTileSkin(ChildArg, TargetStack.SemanticInfo, bIsFirstFmt));
										}
										FTileLoc LastTileLoc;
										TargetStack.AppendTile((LastTileLoc.Tile=MakeShared<Verse::FTextTile>(ThisChild, RightText, true, Verse::ETileSkin::DefaultText, false)).ToSharedRef());
										LastTileLoc.Line = TargetStack.OutLines.Last();
										TargetStack.VstToTile.Add( ThisChild, FTileRange(FirstTileLoc, LastTileLoc) );
									}
								}
								break;

								default: ensureMsgf(false, TEXT("Unrecognized tag in PrePostCall."));
								}
							}
						}
						break;

						case Verse::Vst::NodeType::Identifier:
						{
							const Verse::Vst::Identifier& AsIdentifier = FromNode->As<Verse::Vst::Identifier>();

							if (AsIdentifier.GetChildCount())
							{
								const auto& QualifierNode = AsIdentifier.GetChild(0);

								FTileLoc BeginLoc { TargetStack.OutLines.Last(), MakeShared<Verse::FTextTile>(FromNode, Keywords.QualBegin, true, Verse::ETileSkin::DefaultText) };
								TargetStack.AppendTile(BeginLoc.Tile.ToSharedRef());

								GenerateTile(QualifierNode, TargetStack, IndentLevel, DetermineTileSkin(QualifierNode, TargetStack.SemanticInfo, bIsFirstFmt));

								FTileLoc EndLoc { TargetStack.OutLines.Last(), MakeShared<Verse::FTextTile>(FromNode, Keywords.QualEnd, true, Verse::ETileSkin::DefaultText) };
								TargetStack.AppendTile(EndLoc.Tile.ToSharedRef());

								TargetStack.VstToTile.Add( QualifierNode, FTileRange(BeginLoc, EndLoc));
							}

							uLang::CUTF8StringBuilder DisplayString(AsIdentifier.GetSourceText());
							// TODO: (YiLiangSiew) This is a real hack, but this entire `ApplyFormatter()` should probably be re-thought;
							// we should not be special-casing this much, and just render each VST tile as it should appear directly given
							// the information on the tree hierarchy. For now, we do this in order to render attributes with their angle brackets, correctly.
							// The same goes for any edit in general: we should just render the VST as-is, allow you to edit it as-is (no special casing),
							// and then we won't have to do this for the NTM either in terms of "you chose this node, but actually you're editing this node."
							if (FromNode->HasParent())
							{
								const Verse::Vst::Node* ParentVstNode = FromNode->GetParent();
								if (ParentVstNode->IsA<Verse::Vst::Clause>())
								{
									const Verse::Vst::Clause& PossibleClauseVstNode = ParentVstNode->As<Verse::Vst::Clause>();
									if (PossibleClauseVstNode.GetForm() == Verse::Vst::Clause::EForm::IsAppendAttributeHolder)
									{
										// NOTE: (YiLiangSiew) For display purposes, we'll display only the condensed `<attribute>`,
										// even if the end-user typed `<          attribute    >`, ignoring all significant whitespace.
										DisplayString.InsertAt(0, "<");
										DisplayString.Append(">");
									}
									else if (PossibleClauseVstNode.GetForm() == Verse::Vst::Clause::EForm::IsPrependAttributeHolder)
									{
										// NOTE: (YiLiangSiew) For display purposes, we'll display only the condensed `<attribute>`,
										// even if the end-user typed `<          attribute    >`, ignoring all significant whitespace.
										// TODO: (YiLiangSiew) Need to have the `@` symbol be part of the VST node identifier's locus. This is a HACK.
										DisplayString.InsertAt(0, "<@");
										DisplayString.Append(">");
									}
								}
							}
							const FString IdentStr = FULangConversionUtils::ULangStrToFString(DisplayString.MoveToString());
							TSharedRef<Verse::FTextTile> IdTile = MakeShared<Verse::FTextTile>(FromNode, FText::FromString(IdentStr), IsRHSTypeSpecDecendent(FromNode, 5), DetermineTextTileSkin(FromNode, bIsFirstFmt));
							IdTile->SetHasDot(DetermineIfTileHasDot(FromNode, TargetStack.SemanticInfo));
							const Verse::Vst::TNodeRef<Verse::Vst::Node>& Vst = FromNode;
							const uLang::CSemanticProgram& SemanticProgram = *TargetStack.SemanticInfo.SemanticProgram;

							const uLang::CTypeBase* ResultType = nullptr;
							if (const uLang::CAstNode* SemanticAstNode = Vst->GetMappedAstNode())
							{
								if (const uLang::CExpressionBase* Expression = SemanticAstNode->AsExpression())
								{
									if (Expression->IsAnalyzed())
									{
										ResultType = static_cast<const uLang::CExpressionBase*>(SemanticAstNode)->GetResultType(SemanticProgram);
										IdTile->KindViaSemanticPass = (int32)ResultType->GetNormalType().GetKind();
									}
								}
							}

							TargetStack.AppendTile(IdTile);

							// Render identifier attributes to the right
							const Verse::Vst::TNodePtr<Verse::Vst::Node> AuxNode = FromNode->GetAux();
							if (AuxNode.IsValid() && AuxNode->GetChildCount() > 0)
							{
								const TSharedRef<Verse::FTileGroup> AttrGroup = MakeShared<Verse::FTileGroup>(AuxNode.AsRef(), false, Verse::ETileSkin::AttributeTile, &FVplThemeManager::Get()->GetColorTripple(AuxNode.AsRef()));
								TargetStack.AppendTile(AttrGroup);
								TargetStack.bNewLinePending = false;
								const FTileLoc AttrFirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), AttrGroup };
								TargetStack.AppendTile(MakeShared<Verse::FImageTile>(AuxNode.AsRef(), Verse::ETileSkin::InsertElementSymbol, &FVplThemeManager::Get()->GetDefaultColor()));
								const FTileLoc AttrLastTileLoc = GenerateTile(AuxNode.AsRef(), TargetStack, IndentLevel, DetermineTileSkin(AuxNode.AsRef(), TargetStack.SemanticInfo) ,[](){}, true);
								TargetStack.VstToTile.Add(AuxNode.AsRef(), FTileRange(AttrFirstTileLoc, AttrLastTileLoc));
								TargetStack.PopStack();
							}
						}
						break;
						
						case Verse::Vst::NodeType::Operator:
						{
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(UTF8_TO_TCHAR(*FromNode->As<Verse::Vst::Operator>().GetStringValue())), false, Verse::ETileSkin::DefaultText));
							break;
						}

						case Verse::Vst::NodeType::IntLiteral:
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(UTF8_TO_TCHAR(*FromNode->As<Verse::Vst::IntLiteral>().GetStringValue())), false, Verse::ETileSkin::DefaultText));
							break;

						case Verse::Vst::NodeType::FloatLiteral:
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(UTF8_TO_TCHAR(*FromNode->As<Verse::Vst::FloatLiteral>().GetStringValue())), false, Verse::ETileSkin::DefaultText));
							break;

						case Verse::Vst::NodeType::StringLiteral:
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(UTF8_TO_TCHAR(*FromNode->As<Verse::Vst::StringLiteral>().GetStringValue())), false, Verse::ETileSkin::DefaultText));
							break;

						case Verse::Vst::NodeType::PathLiteral:
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(UTF8_TO_TCHAR(*FromNode->As<Verse::Vst::PathLiteral>().GetStringValue())), false, Verse::ETileSkin::DefaultText));
							break;

						case Verse::Vst::NodeType::CharLiteral:
						{
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(UTF8_TO_TCHAR(*FromNode->As<Verse::Vst::CharLiteral>().ToString())), false, Verse::ETileSkin::DefaultText));
							break;
						}

						case Verse::Vst::NodeType::Placeholder:
						{
							const auto& AsPlaceholder = FromNode->As<Verse::Vst::Placeholder>();
							FText PlaceholderText;
							if (AsPlaceholder.GetSourceText().IsEmpty())
							{
								PlaceholderText = Keywords.Placeholder;
							}
							else
							{
								const FString Name = FULangConversionUtils::ULangStrToFString(AsPlaceholder.GetSourceText());
								PlaceholderText = FText::FromString(Name);
							}

							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, PlaceholderText, false, Verse::ETileSkin::DefaultText));
						}
						break;

						case Verse::Vst::NodeType::Control:
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(FULangConversionUtils::ULangStrToFString(*FromNode->As<Verse::Vst::Identifier>().GetSourceText())), false, Verse::ETileSkin::ReturnTextTile));
							break;

						case Verse::Vst::NodeType::Clause:
						{
							ensureAlwaysMsgf(false, TEXT("Clauses should not be handled here! They should be handled either in GenerateTile() for clauses w/o tiles and Aux-Nodes or in their respective Parents 'Case' in ApplyFormatter() for clauses w/ tiles."));
						}
						break;
						case Verse::Vst::NodeType::Comment:
						{
							const Verse::Vst::Comment& Comment = FromNode->As<Verse::Vst::Comment>();
							const FString CommentRenderString = FULangConversionUtils::ULangStrToFString(*Comment.GetSourceText());
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(CommentRenderString), false, DetermineTileSkin(FromNode, TargetStack.SemanticInfo, bIsFirstFmt)));
						}
						break;

						default:
							TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(FString(UTF8_TO_TCHAR(FromNode->GetElementName()))), false, DetermineTileSkin(FromNode, TargetStack.SemanticInfo, bIsFirstFmt)));
							break;
						}

					} break;

					case EFmtType::FFmt_Override:
					{
						const Verse::Vst::TNodeRef<Verse::Vst::Node> CurrentChild = FromNode->GetChild(VstChildIndex);
						if (Instruction.GetSubtype<FFmt_Override>().ShouldOverride(CurrentChild->GetElementType()))
						{
							switch (CurrentChild->GetElementType())
							{
							case Verse::Vst::NodeType::Operator:
							{
								FNodeGuard Guard(TargetStack, *CurrentChild);
								const auto& AsOperator = CurrentChild->As<Verse::Vst::Operator>();
								const FString SourceText = FULangConversionUtils::ULangStrToFString(AsOperator.GetSourceText());
								const auto& TextTile = MakeShared<Verse::FTextTile>(CurrentChild, FText::FromString(SourceText), false, Verse::ETileSkin::DefaultText);
								TextTile->SetIsCosmeticOnly(false);
								TargetStack.AppendTile(TextTile);

								const FTileLoc TileLoc{ TargetStack.OutLines.Last(), TextTile };
								TargetStack.VstToTile.Add(CurrentChild, TileLoc);
							}
							break;
							case Verse::Vst::NodeType::CharLiteral:
							{
								FNodeGuard Guard(TargetStack, *CurrentChild);
								const auto& AsCharLiteral = CurrentChild->As<Verse::Vst::CharLiteral>();
								const FString SourceText = FULangConversionUtils::ULangStrToFString(AsCharLiteral.ToString());
								const auto& TextTile = MakeShared<Verse::FTextTile>(CurrentChild, FText::FromString(SourceText), false, Verse::ETileSkin::DefaultText);
								TextTile->SetIsCosmeticOnly(false);
								TargetStack.AppendTile(TextTile);

								const FTileLoc TileLoc{ TargetStack.OutLines.Last(), TextTile };
								TargetStack.VstToTile.Add(CurrentChild, TileLoc);
							}
							break;
							case Verse::Vst::NodeType::Identifier:
							{
								// TODO: (YiLiangSiew) This is a HACK for now (since this entire `ApplyFormatter` function should just format the tile it's given, and
								// have the VST tree traversal itself be the responsiblity of a separate function), but we need to do this in order to
								// ensure that attributes render after `struct`/`class`/etc. tokens, since they are nested in clauses and aux nodes.
								// To simplify this, we're going to match the _exact_ expected VST hierarchy for now: never mind that this is specific.
								if (FromNode->GetChildCount() == 0)
								{
									break;
								}
								const Verse::Vst::TNodeRef<Verse::Vst::Node> CurChild = FromNode->AccessChildren()[0];
								const Verse::Vst::Identifier& AsIdentifier = CurChild->As<Verse::Vst::Identifier>();
								const FString Name = FULangConversionUtils::ULangStrToFString(AsIdentifier.GetSourceText());
								const TSharedRef<Verse::FTextTile>& TextTile = MakeShared<Verse::FTextTile>(FromNode, FText::FromString(Name), false, Verse::ETileSkin::CallTextTile);
								TargetStack.AppendTile(TextTile);
								TargetStack.VstToTile.Add(CurChild, FTileLoc{TargetStack.OutLines.Last(), TextTile});
								
								if (CurChild->HasAttributes())
								{
									const Verse::Vst::TNodePtr<Verse::Vst::Clause> AuxClause = CurChild->GetAux();
									check(AuxClause.IsValid());
									const Verse::Vst::TNodeRef<Verse::Vst::Node> AuxClauseRef = AuxClause->GetSharedSelf();
									
									const TSharedRef<Verse::FTileGroup> AttrGroup = MakeShared<Verse::FTileGroup>(AuxClauseRef, false, Verse::ETileSkin::AttributeTile, &FVplThemeManager::Get()->GetColorTripple(AuxClauseRef));
									TargetStack.AppendTile(AttrGroup);
									TargetStack.bNewLinePending = false;
									const FTileLoc AttrFirstTileLoc = FTileLoc{ TargetStack.OutLines.Last(), AttrGroup };
									TargetStack.AppendTile(MakeShared<Verse::FImageTile>(AuxClauseRef, Verse::ETileSkin::InsertElementSymbol, &FVplThemeManager::Get()->GetDefaultColor()));
									const FTileLoc AttrLastTileLoc = GenerateTile(AuxClauseRef, TargetStack, IndentLevel, DetermineTileSkin(AuxClauseRef, TargetStack.SemanticInfo), [](){}, true);
									TargetStack.VstToTile.Add(AuxClauseRef, FTileRange(AttrFirstTileLoc, AttrLastTileLoc));
									TargetStack.PopStack();
								}
							}
							break;
							// Macro Clause's Special Handling
							case Verse::Vst::NodeType::Clause:
							{
								FNodeGuard NodeGuard(TargetStack, *CurrentChild);
								const bool bUseParens = CurrentChild->As<Clause>().GetTag<uint8_t>() == 1;

								// when there are no children that have newlines then we want to show brackets
								bool bHasAnyNewlines = false;
								for (const auto& ChildOfClause : FromNode->GetChildren())
								{
									bHasAnyNewlines |= ChildOfClause->HasNewLinesAfter();
									if (bHasAnyNewlines)
									{
										break;
									}
								}

								const bool bShowBrackets = !bHasAnyNewlines;
								if (bShowBrackets)
								{
									const auto FirstClauseTile = MakeShared<Verse::FTextTile>(CurrentChild, bUseParens ? Keywords.LParen : Keywords.LBrace, false, Verse::ETileSkin::DefaultText, true);
									TargetStack.AppendTile(FirstClauseTile);
								}

								const FTileLoc FirstTileLoc{ TargetStack.OutLines.Last(), TargetStack.GetTopOfStack()[0]/*FirstClauseTile*/ };

								if (const bool bFirstClauseChildNewline = CurrentChild->GetChildCount() > 0 && CurrentChild->GetChild(0)->HasNewLinesAfter())
								{
									TargetStack.bNewLinePending = true;
								}

								if (const bool MacroIdentifierHasNewline = CurrentChild->AccessParent()->GetChild(0)->HasNewLinesAfter())
								{
									TargetStack.bNewLinePending = true;
								}

								bool bMacroIsStacked = true;
								if (TargetStack.TargetStack.IsEmpty() || !TargetStack.TargetStack[0].IsValid() || TargetStack.TargetStack[0].Pin()->GetVstNode() == CurrentChild->AccessParent())
								{
									bMacroIsStacked = false;
								}

								for (const auto& ChildOfClause : CurrentChild->GetChildren())
								{
									GenerateTile(ChildOfClause, TargetStack, bMacroIsStacked ? IndentLevel : IndentLevel + 1, DetermineTileSkin(ChildOfClause, TargetStack.SemanticInfo, bIsFirstFmt));
									if (!ChildOfClause->HasNewLinesAfter() && CurrentChild->GetChildren().Last() != ChildOfClause)
									{
										TargetStack.AppendTile(MakeShared<Verse::FTextTile>(FromNode, FText::FromString(","), false, Verse::ETileSkin::DefaultText));
									}
								}

								if (bShowBrackets)
								{
									const auto LastClauseTile = MakeShared<Verse::FTextTile>(CurrentChild, bUseParens ? Keywords.RParen : Keywords.RBrace, false, Verse::ETileSkin::DefaultText, true);
									TargetStack.AppendTile(LastClauseTile);
								}

								const FTileLoc LastTileLoc{ TargetStack.OutLines.Last(), TargetStack.GetTopOfStack()[0] };

								// Special handling because Clauses do not generate their own GroupTiles
								TargetStack.VstToTile.Add(CurrentChild, FTileRange(FirstTileLoc, LastTileLoc));
							}
							break;
							default:
							{
								ensureAlwaysMsgf(false, TEXT("Do not know how to apply override for this child type."));
								goto ProcessAsChild;
							}
							}
						}
						else
						{
							goto ProcessAsChild;
						}
					}
				}
			}

			if (bSkipGroup)
			{
				// We skipped processing this group; it required a child but we could not find a matching child.
				// Go on to the next group.
				bAdvanceFmtGroup = true;
			}
			else
			{
				if (FmtGroup.RequiresChild())
				{
					if (!FmtGroup.Repeats())
					{
						// Matched a child in a group that did not require repeating; advance group and child.
						VstChildIndex += 1;
						bAdvanceFmtGroup = true;
					}
					else
					{
						// Matched a child in a group that requires repeating; advance child but not group.
						VstChildIndex += 1;
					}
				}
				else
				{
					// Processed a group that did not require children; next group!
					bAdvanceFmtGroup = true;
				}
			}
		}
	}
}

FVector2D VplSnippetView_Impl::PrepassLines(FSlateFontMeasure& FontMeasureService, TArray<TSharedRef<FTileLine>>& Lines, const float PrepassScale)
{
	const float PrepassScaleInverse = 1.0f / PrepassScale;
	float MaxWidth = 0.0f;
	float OffsetY = 0;
	int32 LastIndent = 0;
	int32 LineIndex = 0;
	for (TSharedRef<FTileLine> Line : Lines)
	{
		const float SpaceForCloseScope = Line->GetIndentLevel() < LastIndent ? CSnippetView::ScopeWireWidth : 0.0f;
		LastIndent = Line->GetIndentLevel();

		//UE_LOGF(LogTiles, Display, "--Prepass Line--");
		const bool bHasTile = Line->GetTiles().Num() > 0;
		float AccumHeight = 0.0f;
		const FPrepassReturn Result = bHasTile
			? PrepassTiles(FontMeasureService, Line->GetTiles(), 0, PrepassScale, PrepassScaleInverse, AccumHeight)
			: FPrepassReturn{ FVector2D(CSnippetView::EmptyLineWidth, CSnippetView::EmptyLineHeight* 00.f),  FVector2D(CSnippetView::EmptyLineWidth, CSnippetView::EmptyLineHeight* 00.f), CSnippetView::EmptyLineHeight *0.0f};

		float MarginScale = 1.0f;
		// this should search all tiles for the largest tile and use that
		if (Line->GetTiles().Num() > 0)
		{
			MarginScale = Line->GetTiles()[0]->RenderScale2D.Y;
		}

		Line->UpdateBaseline(OffsetY += Result.LineHeight + (CSnippetView::InterLinePadding + SpaceForCloseScope) * MarginScale);
		Line->UpdateLineIndex(LineIndex);
		LineIndex++;
		MaxWidth = FMath::Max(MaxWidth, Result.TileLayoutSize.X + Line->GetIndentLevel()*CSnippetView::LineIndent);
	}

	return FVector2D(MaxWidth, OffsetY);
}

bool VplSnippetView_Impl::IsEndOfScopeLine(const TArray<TSharedRef<Verse::FTile>>& Tiles)
{
	if (Tiles.Num() == 1 && Tiles[0]->IsGroup())
	{
		const Verse::FTileGroup& FirstTile = Tiles[0]->AsGroup();
		if (FirstTile.Tiles.Num() == 1 && FirstTile.Tiles[0]->IsScopeClose())
		{
			return true;
		}
	}

	return false;
}

VplSnippetView_Impl::FPrepassReturn VplSnippetView_Impl::PrepassTiles(FSlateFontMeasure& FontMeasureService, const TArray<TSharedRef<Verse::FTile>>& Tiles, int32 Depth, const float PrepassScale, const float InversePrepassScale, float LineHeightAtParent, FVector2D TileScalar)
{
	float CurrLineHeight = LineHeightAtParent;
	FVector2D TileDesiredRenderSize = FVector2D(0.0f, 0.0f);
	FVector2D TileDesiredLayoutSize = FVector2D(0.0f, 0.0f);

	const int32 NumTiles = Tiles.Num();
	for (int32 i = 0; i < NumTiles; i += 1)
	{
		const TSharedRef<Verse::FTile>& Tile = Tiles[i];

		// TODO: (YiLiangSiew) Disable for now; this is not accounted for correctly and is causing the font size to also render slightly smaller.
		// if (IsRHSTypeSpecDecendent(Tile->GetVstNode(), 1))
		// {
		// 	TileScalar = FVector2D(0.5f, 0.5f);
		// }
		FVector2D PaddingScaler = TileScalar.IsZero() ? FVector2D(1.0, 1.0) : TileScalar;

		const float CurrTileFrag_HoriPadding_Left = Tile->GetTileData().Margin.Left * PaddingScaler.X;
		const float CurrTileFrag_HoriPadding_Right = Tile->GetTileData().Margin.Right * PaddingScaler.X;
		const float TileFrag_IsoPadding = Tile->GetTileData().IsometricOffset;

		if (Tile->IsText())
		{
			const Verse::FTextTile& TextFrag = Tile->AsText();
			const FVector2D TileFragSize = FVector2D(FontMeasureService.Measure(TextFrag.Text, TextFrag.bBold ? VplStyle().CodeFontBold : VplStyle().CodeFont, PrepassScale) / PrepassScale);
			//setting min size of a text tile (some tiles do not render correctly if they get too small) -- Causes rendering artifacts
			//TileFragSize.X = FMath::Max(TileFragSize.X, 100.0f/PrepassScale);

			//Update the Tile's size, and then calculate the margin around it for the return value
			Tile->UpdateDesiredRenderSize(TileFragSize);
			Tile->UpdateDesiredLayoutSize(TileFragSize);

			if (!TileScalar.IsZero())
			{
				Tile->TextRenderOffset2D = FVector2D(-CurrTileFrag_HoriPadding_Left, -CSnippetView::MinTileHeight * (TileScalar.Y / 2)); //Y was removed from top AND bottom of tile, so adjust position only by 1/2
			}

			TileDesiredRenderSize.X += TileFragSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;
			TileDesiredLayoutSize.X += TileFragSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;

			const float VerticalSpaceForTile = FMath::Max(TileScalar.IsZero() ? CSnippetView::MinTileHeight : CSnippetView::MinTileHeight * TileScalar.Y, TileFragSize.Y);
			const float VerticalLayoutSpaceForTile = FMath::Max(TileScalar.IsZero() ? CSnippetView::MinTileHeight : CSnippetView::MinTileHeight * TileScalar.Y, TileFragSize.Y);
			TileDesiredRenderSize.Y = FMath::Max(TileDesiredRenderSize.Y, VerticalSpaceForTile);
			TileDesiredLayoutSize.Y = FMath::Max(TileDesiredLayoutSize.Y, VerticalLayoutSpaceForTile);

			TileDesiredRenderSize = TileDesiredRenderSize * Tile->RenderScale2D;
			TileDesiredLayoutSize = TileDesiredLayoutSize * Tile->LayoutScale2D;// *2.0f;

			CurrLineHeight = FMath::Max(LineHeightAtParent + TileDesiredLayoutSize.Y, CurrLineHeight);
		}
		else if (Tile->IsGroup())
		{
			FPrepassReturn PrepassResult = PrepassTiles(FontMeasureService, Tile->AsGroup().Tiles, Depth + 1, PrepassScale, InversePrepassScale, LineHeightAtParent + TileFrag_IsoPadding, TileScalar);

			Tile->UpdateDesiredRenderSize(PrepassResult.TileRenderSize);
			Tile->UpdateDesiredLayoutSize(PrepassResult.TileLayoutSize);

			if (!TileScalar.IsZero())
			{
				Tile->RenderOffset2D = FVector2D(0.0f, -CSnippetView::MinTileHeight * (TileScalar.Y / 2)); //Y was removed from top AND bottom of tile, so adjust position only by 1/2
			}

			TileDesiredRenderSize.X += PrepassResult.TileRenderSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;
			TileDesiredLayoutSize.X += PrepassResult.TileLayoutSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;

			CurrLineHeight = FMath::Max(CurrLineHeight, LineHeightAtParent + TileFrag_IsoPadding * Tile->LayoutScale2D.Y);
			CurrLineHeight = FMath::Max(CurrLineHeight, PrepassResult.LineHeight * Tile->LayoutScale2D.Y);

			//(jcotton) We update the LayoutSize.Y so group tiles return a Y value. This solves the issue of a tile which has no images/text (only contains other group tiles) not having a Y Layout value... 
			//We do not update the desired RednerSize.Y as there are hidden tiles we dont want to render... but rather we jsut want to know how much 'space' they are holding theoretically 
			TileDesiredLayoutSize.Y = FMath::Max(TileDesiredLayoutSize.Y, TileScalar.IsZero() ? CSnippetView::MinTileHeight : CSnippetView::MinTileHeight * TileScalar.Y);

			// Extra debug
			//FString s; for (int x = 0; x < Depth; x++) s.Append("  ");
			//UE_LOGF(LogTiles, Display, "GroupTile:%ls%f", *s, CurrLineHeight);
		}
		else if (Tile->IsImage())
		{
			const FVector2D TileFragSize = FVector2D(Tile->GetTileData().TileBrush->GetImageSize());
			Tile->UpdateDesiredRenderSize(TileFragSize);
			Tile->UpdateDesiredLayoutSize(TileFragSize);

			if (!TileScalar.IsZero())
			{
				Tile->RenderOffset2D = FVector2D(0.0f, -CSnippetView::MinTileHeight * TileScalar.Y);
			}

			//(jcotton) These images are stacked ontop of tiles and as such should not increase the current GroupTiles X layout/render (they may affect the Y in the case of optionals sticking above the tile)
			if (!(Tile->TileSkin == Verse::ETileSkin::PostPointer || Tile->TileSkin == Verse::ETileSkin::PostOption || Tile->TileSkin == Verse::ETileSkin::PrePointer || Tile->TileSkin == Verse::ETileSkin::PreOption || Tile->TileSkin == Verse::ETileSkin::TypeArrow))
			{
				TileDesiredRenderSize.X += TileFragSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;
				TileDesiredLayoutSize.X += TileFragSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;
			}

			const float VerticalSpaceForTile = FMath::Max(TileScalar.IsZero() ? CSnippetView::MinTileHeight : 0.0f, TileFragSize.Y);
			const float VerticalLayoutSpaceForTile = FMath::Max(TileScalar.IsZero() ? CSnippetView::MinTileHeight : CSnippetView::MinTileHeight * TileScalar.Y, TileFragSize.Y);
			TileDesiredRenderSize.Y = FMath::Max(TileDesiredRenderSize.Y, VerticalSpaceForTile);
			TileDesiredLayoutSize.Y = FMath::Max(TileDesiredLayoutSize.Y, VerticalLayoutSpaceForTile);


			TileDesiredRenderSize = TileDesiredRenderSize * Tile->RenderScale2D;
			TileDesiredLayoutSize = TileDesiredLayoutSize * Tile->LayoutScale2D;

			CurrLineHeight = FMath::Max(LineHeightAtParent + TileDesiredLayoutSize.Y, CurrLineHeight);
		}
		else if (ensure(Tile->IsScopeClose() || Tile->IsInterline()))
		{
			const FVector2D ScopeCloseDesiredSize = FVector2D(CSnippetView::EmptyLineWidth, CSnippetView::ScopeCloseTileHeight);
			Tile->UpdateDesiredRenderSize(ScopeCloseDesiredSize);

			TileDesiredRenderSize.X += ScopeCloseDesiredSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;
			TileDesiredLayoutSize.X += ScopeCloseDesiredSize.X + CurrTileFrag_HoriPadding_Left + CurrTileFrag_HoriPadding_Right;

			TileDesiredRenderSize.Y = FMath::Max(TileDesiredRenderSize.Y, ScopeCloseDesiredSize.Y);
			TileDesiredLayoutSize.Y = FMath::Max(TileDesiredLayoutSize.Y, ScopeCloseDesiredSize.Y);

			TileDesiredRenderSize = TileDesiredRenderSize * Tile->RenderScale2D;
			TileDesiredLayoutSize = TileDesiredLayoutSize * Tile->LayoutScale2D * 0.0f;
			Tile->UpdateDesiredLayoutSize(TileDesiredLayoutSize);

			CurrLineHeight = FMath::Max(CurrLineHeight, TileDesiredLayoutSize.Y);
		}
	}

	return FPrepassReturn{ TileDesiredRenderSize, TileDesiredLayoutSize, CurrLineHeight };
}

void VplSnippetView_Impl::ArrangeLines(TArray<TSharedRef<FTileLine>>& Lines)
{
	for (TSharedRef<FTileLine>& Line : Lines)
	{
		if (Line->GetTiles().Num() > 0)
		{
			// Tiles are arranged within the line's local space. The root tile is indented within the line.
			const float RootTileHeight = Line->GetTiles().Num() > 0 ? Line->GetTiles()[0]->GetDesiredLayoutSize().Y : CSnippetView::EmptyLineHeight;
			const FVector2D RootTileLowerLeft(0.0f, RootTileHeight);
			ArrangeTiles(Line->GetTiles(), RootTileHeight, RootTileLowerLeft);
		}
	}
}

void VplSnippetView_Impl::ArrangeTiles(const TArray<TSharedRef<Verse::FTile>>& Tiles, const float AvailableSpaceY, FVector2D CurrentLowerLeft)
{
	float LocalOffsetX = 0;
	for (const TSharedRef<Verse::FTile>& Tile : Tiles)
	{
		const float CurrTileFrag_HoriPadding_Left = Tile->GetTileData().Margin.Left;
		const float CurrTileFrag_HoriPadding_Right = Tile->GetTileData().Margin.Right;
		const float CurrTileFrag_IsoPadding = Tile->GetTileData().IsometricOffset;

		// Add left margin, save position to tile, add right margin + size of tile
		if (Tile->IsText())
		{
			const float PaddingForVerticalCentering = 0.5f*(AvailableSpaceY - Tile->GetDesiredLayoutSize().Y);
			LocalOffsetX += CurrTileFrag_HoriPadding_Left;
			Tile->UpdateLocalPosition(CurrentLowerLeft + FVector2D(LocalOffsetX, - Tile->GetDesiredLayoutSize().Y - PaddingForVerticalCentering) + Tile->TextRenderOffset2D);
			LocalOffsetX += Tile->GetDesiredLayoutSize().X + CurrTileFrag_HoriPadding_Right;
		}
		else if (Tile->IsGroup())
		{
			LocalOffsetX += CurrTileFrag_HoriPadding_Left;
			const FVector2D NewLowerLeft = CurrentLowerLeft + FVector2D(LocalOffsetX, -CurrTileFrag_IsoPadding);
			const FVector2D TileUpperLeft = NewLowerLeft - FVector2D(0.0f, Tile->GetDesiredLayoutSize().Y) + Tile->RenderOffset2D;
			Tile->UpdateLocalPosition(TileUpperLeft);
			ArrangeTiles(Tile->AsGroup().Tiles, Tile->GetDesiredLayoutSize().Y, NewLowerLeft);
			LocalOffsetX += Tile->GetDesiredLayoutSize().X + CurrTileFrag_HoriPadding_Right;
		}
		else if (Tile->IsImage())
		{
			// might be able to move this into the is text check
			const float PaddingForVerticalCentering = Tile->GetTileData().VAlign * (AvailableSpaceY - Tile->GetDesiredLayoutSize().Y);
			LocalOffsetX += CurrTileFrag_HoriPadding_Left;

			float QMarkAndHat = 0.0f;
			const Verse::Vst::Node* ParentNode = Tile->GetVstNode()->GetParent();
			using Op = Verse::Vst::PrePostCall::Op;
			if (ParentNode && (Tile->TileSkin == Verse::ETileSkin::PostPointer || Tile->TileSkin == Verse::ETileSkin::PostOption))
			{
				for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : ParentNode->GetChildren())
				{
					if (Child != Tile->GetVstNode() && Child->IsA<Verse::Vst::Clause>() && (Child->GetTag<Op>() == Op::Pointer || Child->GetTag<Op>() == Op::Option)
						&& ParentNode->GetChildren().IndexOfByKey(Tile->GetVstNode()) < ParentNode->GetChildren().IndexOfByKey(Child))
					{
						//We have both a QMark and a Hat and and this tile is the first of the two... move it further to the left to allow for the second
						QMarkAndHat = CurrTileFrag_HoriPadding_Left;
					}
				}
			}
			else if (ParentNode && (Tile->TileSkin == Verse::ETileSkin::PrePointer || Tile->TileSkin == Verse::ETileSkin::PreOption))
			{
				for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : ParentNode->GetChildren())
				{
					if (Child != Tile->GetVstNode() && Child->IsA<Verse::Vst::Clause>() && (Child->GetTag<Op>() == Op::Pointer || Child->GetTag<Op>() == Op::Option)
						&& ParentNode->GetChildren().IndexOfByKey(Tile->GetVstNode()) > ParentNode->GetChildren().IndexOfByKey(Child))
					{
						//We have both a PreQMark and a PreHat and and this tile is the second of the two... move it further to the right to allow for the first
						QMarkAndHat = -CurrTileFrag_HoriPadding_Right;
					}
				}
			}

			Tile->UpdateLocalPosition(CurrentLowerLeft + FVector2D(LocalOffsetX + QMarkAndHat, -Tile->GetDesiredLayoutSize().Y - PaddingForVerticalCentering - CurrTileFrag_IsoPadding) + Tile->RenderOffset2D);
			LocalOffsetX += Tile->GetDesiredLayoutSize().X + CurrTileFrag_HoriPadding_Right;
		}
		else if (ensureAlways(Tile->IsScopeClose() || Tile->IsInterline()))
		{
			const float PaddingForVerticalCentering = 0.5f*(AvailableSpaceY - Tile->GetDesiredLayoutSize().Y);
			LocalOffsetX += CurrTileFrag_HoriPadding_Left;
			Tile->UpdateLocalPosition(CurrentLowerLeft + FVector2D(LocalOffsetX, -Tile->GetDesiredLayoutSize().Y - PaddingForVerticalCentering));
			LocalOffsetX += Tile->GetDesiredLayoutSize().X + CurrTileFrag_HoriPadding_Right;
		}
	}
}

void VplSnippetView_Impl::VerifyFormatters(const TArray<Formatter::FFormatter>& VerifyMe)
{
	for (int32 i = 0; i < VerifyMe.Num(); i += 1)
	{
		check(i == static_cast<int32>(VerifyMe[i].GetNodeType()));
	}
}

/* FTileLine
 *****************************************************************************/

FVector2D FTileLine::ComputeRootTileOffset_SnippetSpace() const
{
	return FVector2D(GetIndentLevel()*CSnippetView::LineIndent, GetBaseline() - (Tiles.Num() > 0 ? Tiles[0]->GetDesiredLayoutSize().Y : CSnippetView::EmptyLineHeight));
}

/* CSnippetView
 *****************************************************************************/

const float CSnippetView::ScopeWireWidth = 2.0f;
const float CSnippetView::LineIndent = 15.0f;
const float CSnippetView::InterLinePadding = 4.0f;
const float CSnippetView::MinTileHeight = 26.0f;
const float CSnippetView::ScopeCloseTileHeight = ScopeWireWidth;
const float CSnippetView::EmptyLineWidth = 4 * ScopeCloseTileHeight;
const float CSnippetView::EmptyLineHeight = 8.0f;
static constexpr float BaseLineNumbersPadding = 5.0f;

CSnippetView::CSnippetView()
	: FontMeasureService(FSlateApplication::Get().GetRenderer()->GetFontMeasureService())
{
	VplSnippetView_Impl::VerifyFormatters(Formatter::Formatters);
}

const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& CSnippetView::GetVst() const
{
	check(SnippetModelPtr);
	return SnippetModelPtr->GetVst();
}

Verse::Vst::TNodeRef<Verse::Vst::Snippet> CSnippetView::GetMutableVst() const
{
	check(SnippetModelPtr);
	return SnippetModelPtr->GetMutableVst();
}

const FVector2D CSnippetView::GetBoardSpacePosition() const
{
	return SnippetModelPtr->GetBoardSpacePosition();
}

void CSnippetView::RebuildView(const float DpiScale, const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram)
{
	Lines.Empty();
	VstToTile.Empty();
	int32 IndentLevel = 0;

	const FSemanticInfo SemanticInfo{SemanticProgram};
	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& SnippetVst = SnippetModelPtr->GetVst();
	if (!SnippetVst->IsEmpty())
	{
		VplSnippetView_Impl::FTileGenTarget Target(Lines, VstToTile, SemanticInfo);

		// Add interline tile at the top of the snippet
		if (SnippetVst->GetChildCount() > 0)
		{
			Target.NewLine(VplSnippetView_Impl::MakeInterlineTile(SnippetVst->GetChild(0)), 0);
		}

		for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode : SnippetVst->GetChildren())
		{
			VplSnippetView_Impl::GenerateTile(VstNode, Target, IndentLevel, VplSnippetView_Impl::DetermineTileSkin(VstNode, SemanticInfo));
		}

		//(jcotton) Base Line Number Padding sets how far in from the left the line number should start, we then look to see what the highest number of digits line number is and add enough padding to accommodate that
		//Ex: if our highest line number is 100, ExtraPaddingNeeded = 3, thus our Line Number Padding = Base + 3 * 10. 
		//This behaviour of 'expanding' the number line width when it increases in digits was the behaviour I observed in VSCode and other editors so I followed suit.
		LineNumbersPadding = BaseLineNumbersPadding;
		FString ExtraPaddingNeeded = FString::FromInt(SnippetVst->GetChildren().Last()->Whence().EndRow());
		LineNumbersPadding += ExtraPaddingNeeded.Len() * 10;
	}

	RecomputeLayout(DpiScale);	
}


// TODO: (YiLiangSiew) Deprecate this route.
void CSnippetView::RebuildView(const float DpiScale)
{
	Lines.Empty();
	VstToTile.Empty();
	int32 IndentLevel = 0;

	// TODO: (YiLiangSiew) Get rid of this as it just calls GenAutoCompleteInfo, which is no longer needed.
	FSemanticInfo SemanticInfo;
	if (SemanticInfoDelegate.IsBound())
	{
		SemanticInfo = SemanticInfoDelegate.Execute();
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& SnippetVst = SnippetModelPtr->GetVst();
	if (!SnippetVst->IsEmpty())
	{
		VplSnippetView_Impl::FTileGenTarget Target(Lines, VstToTile, SemanticInfo);

		// Add interline tile at the top of the snippet
		if (SnippetVst->GetChildCount() > 0)
		{
			Target.NewLine(VplSnippetView_Impl::MakeInterlineTile(SnippetVst->GetChild(0)), 0);
		}

		for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode : SnippetVst->GetChildren())
		{
			VplSnippetView_Impl::GenerateTile(VstNode, Target, IndentLevel, VplSnippetView_Impl::DetermineTileSkin(VstNode, SemanticInfo));
		}

		//(jcotton) Base Line Number Padding sets how far in from the left the line number should start, we then look to see what the highest number of digits line number is and add enough padding to accommodate that
		//Ex: if our highest line number is 100, ExtraPaddingNeeded = 3, thus our Line Number Padding = Base + 3 * 10. 
		//This behaviour of 'expanding' the number line width when it increases in digits was the behaviour I observed in VSCode and other editors so I followed suit.
		LineNumbersPadding = BaseLineNumbersPadding;
		FString ExtraPaddingNeeded = FString::FromInt(SnippetVst->GetChildren().Last()->Whence().EndRow());
		LineNumbersPadding += ExtraPaddingNeeded.Len() * 10;
	}

	RecomputeLayout(DpiScale);
}

void CSnippetView::RebuildNTMView(const float DpiScale, const uLang::TArray<uLang::VerseAssist::SCompletionItem>& Completions, const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram)
{
	Lines.Empty();
	VstToTile.Empty();
	int32 IndentLevel = 0;

	const FSemanticInfo SemanticInfo = {SemanticProgram};
	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& SnippetVst = SnippetModelPtr->GetVst();

	if (!SnippetVst->IsEmpty())
	{
		VplSnippetView_Impl::FTileGenTarget Target(Lines, VstToTile, SemanticInfo);

		// Add interline tile at the top of the snippet
		if (SnippetVst->GetChildCount() > 0)
		{
			Target.NewLine(VplSnippetView_Impl::MakeInterlineTile(SnippetVst->GetChild(0)), 0);
		}

		const Verse::Vst::NodeArray& SnippetChildren = SnippetVst->GetChildren();
		const int32_t NumChildren = SnippetChildren.Num();
		for (int32_t i=0; i < NumChildren; ++i)
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode = SnippetChildren[i];
			// TODO: (YiLiangSiew) This is really inefficient but works around searches in the NTM
			// where there will be mismatch between the number of items VS completion items.
			uLang::VerseAssist::SCompletionItem CompletionFound = {"", "", "", uLang::LSP::ECompletionItemKind::Invalid, nullptr, 0};
			for (const uLang::VerseAssist::SCompletionItem& Completion : Completions) {
				const Verse::Vst::CAtom* Atom = static_cast<const Verse::Vst::CAtom*>(VstNode.Get());
				if (Completion.SourceString == Verse::PrettyPrintVst(VstNode))
				{
					CompletionFound = Completion;
					break;
				}
			}
			VplSnippetView_Impl::GenerateNTMTile(VstNode, CompletionFound, Target, IndentLevel, VplSnippetView_Impl::DetermineTileSkin(VstNode, SemanticInfo), []() {});
		}
	}

	RecomputeLayout(DpiScale);
}

// TODO: (YiLiangSiew) Deprecate this path.
void CSnippetView::RebuildNTMView(const float DpiScale, const uLang::TArray<uLang::VerseAssist::SCompletionItem>& Completions)
{
	Lines.Empty();
	VstToTile.Empty();
	int32 IndentLevel = 0;

	// TODO: (YiLiangSiew) Again, get rid of this as it's no longer needed. We have the semantic program from analysis anyway.
	FSemanticInfo SemanticInfo;
	if (SemanticInfoDelegate.IsBound())
	{
		SemanticInfo = SemanticInfoDelegate.Execute();
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& SnippetVst = SnippetModelPtr->GetVst();

	if (!SnippetVst->IsEmpty())
	{
		VplSnippetView_Impl::FTileGenTarget Target(Lines, VstToTile, SemanticInfo);

		// Add interline tile at the top of the snippet
		if (SnippetVst->GetChildCount() > 0)
		{
			Target.NewLine(VplSnippetView_Impl::MakeInterlineTile(SnippetVst->GetChild(0)), 0);
		}

		const Verse::Vst::NodeArray& SnippetChildren = SnippetVst->GetChildren();
		const int32_t NumChildren = SnippetChildren.Num();
		for (int32_t i=0; i < NumChildren; ++i)
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode = SnippetChildren[i];
			// TODO: (YiLiangSiew) This is really inefficient but works around searches in the NTM
			// where there will be mismatch between the number of items VS completion items.
			uLang::VerseAssist::SCompletionItem CompletionFound = {"", "", "", uLang::LSP::ECompletionItemKind::Invalid, nullptr, 0};
			for (const uLang::VerseAssist::SCompletionItem& Completion : Completions) {
				const Verse::Vst::CAtom* Atom = static_cast<const Verse::Vst::CAtom*>(VstNode.Get());
				if (Completion.SourceString == Verse::PrettyPrintVst(VstNode))
				{
					CompletionFound = Completion;
					break;
				}
			}
			VplSnippetView_Impl::GenerateNTMTile(VstNode, CompletionFound, Target, IndentLevel, VplSnippetView_Impl::DetermineTileSkin(VstNode, SemanticInfo), []() {});
		}
	}

	RecomputeLayout(DpiScale);
}

void CSnippetView::RecomputeLayout(const float DpiScale)
{
	DesiredSizeSu = VplSnippetView_Impl::PrepassLines(*FontMeasureService, Lines, DpiScale);
	VplSnippetView_Impl::ArrangeLines(Lines);
}

void CSnippetView::AddNodeToParent(const Verse::Vst::TNodeRef<Verse::Vst::Node>& ExistingParent, const Verse::Vst::TNodeRef<Verse::Vst::Node>& ChildBeingAdded)
{
	ExistingParent->AccessChildren().Add(ChildBeingAdded);
}

#undef LOCTEXT_NAMESPACE
