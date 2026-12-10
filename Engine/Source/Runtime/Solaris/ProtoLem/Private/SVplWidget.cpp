// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SVplWidget.h"

// Slate essentials
#include "Fonts/FontMeasure.h"
#include "InputCore.h"
#include "Misc/AssertionMacros.h"
#include "Types/SlateConstants.h"

// Widgets
#include "VplTextBuffer.hpp"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

// Misc
#include "Containers/Union.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/FileHelper.h"

// Vpl
#include "ErrorListWidget.h"
#include "IVplIde.h"	// for IVplIde
#include "SVplHost.h"
#include "TileMenuSource.h"
#include "uLang/Syntax/VstPrint.h"
#include "VplModel.h"
#include "VplSnippetView.h"
#include "VplStyle.h"
#include "VplTheme.h"
#include "VplTile.h"
#include "VplUtil.h"
#include "VplViewPolicies.h"

// uLang
#include "ISolarisIde.h"
#include "ULangUEUtils.h"	 // for FULangConversionUtils::ULangStrToFString()
#include "VerseAssist.h"
#include "Injections.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Text/StringUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Diagnostics/Glitch.h"
#include "uLang/SourceProject/SourceDataProject.h"
#include "uLang/Syntax/VstNode.h"
#include "uLang/Toolchain/Toolchain.h"

// Command Lists
#include "Framework/Commands/Commands.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "HAL/IConsoleManager.h"

#define LOCTEXT_NAMESPACE "ProtoLem"

DEFINE_LOG_CATEGORY_STATIC(LogVisualVerse, Log, All);

#define WITH_TREEVIEW 1

//#define Enable_WIP_TileDragging

class FTileLine;
namespace Verse
{
static FAutoConsoleVariable CVarEnableThemeManagerColorPicker(TEXT("VVEnableThemeManagerColorPicker"), true, TEXT("Enables/disables the VplThemeManager's Color Picker."), EConsoleVariableFlags::ECVF_ReadOnly);
static FAutoConsoleVariable CVarEnableSemanticAnalysisInNTM(TEXT("VVEnableSemanticAnalysisInNTM"), false, TEXT("Enables/disables semantic analysis of the snippet generated for the New Tile Menu."), EConsoleVariableFlags::ECVF_ReadOnly);

using VplTextBuffer::DoTextBufferDelete;
using VplTextBuffer::DoTextBufferInsert;
using VplTextBuffer::DoTextBufferReplaceRange;
using VplTextBuffer::EVplTextBufferStatus;
using VplTextBuffer::GenerateTextBufferFullText;
using VplTextBuffer::GetNextEditForTextBuffer;
using VplTextBuffer::GetPreviousEditForTextBuffer;
using VplTextBuffer::VplTextBufferDataOpaque;
using VplTextBuffer::VplTextBufferRegionEditInfo;

using uLang::CUTF8String;
using uLang::CUTF8StringBuilder;
using uLang::SIdxRange;
using uLang::TextRangeToStringView;
using uLang::UTF8Char;

enum class EPreposition : uint8
{
	Insertion,
	NewLineInsertion,
	Replacement
};

class SVplWidget;
/**
 *
 * Terminology and layout reference.
 *
 *  The `Field` is where all the Snippets of the current workspace live.
 *  |
 *  v
 *  +-----------------------------------------------------+
 *  |  `Snippet`                                          |
 *	|  ######## <---`Line`                                |
 *	|  | ########                                         |
 *	|  | ########     Widget Space                        |
 *	|  | #####        v                                   |
 *	|  ############   +-----------+                       |
 *	|  ######         | `Snippet` |                       |
 *	|  #####          |     ######|###                    |
 *	|                 |     | ####|##                     |
 *	|                 |     | ####|                       |
 *	|                 +-----######+##                     |
 *	|                       #####                         |
 *	|                       ###### <--- Line              |
 *	|                       | ######                      |
 *	|                       | | ###                       |
 *	|                       ##########                    |
 *	|                                                     |
 *  +-----------------------------------------------------+
 *
 * Reference `CSnippetView`
 *
 * This Snippet represents a 'for' VstNode.
 *
 *                  +---+------.    +---+       +---+   +----+       +---+    +---+
 *            +-----| i : int32|----| 0 |-+   +-| i |---| 10 |-+   +-| i |----| 1 |-+
 *    +-------| var +---+------' := +---+ |---| +---+ < +----+ |---| +---+ := +---+ |---+
 *    | for ( +---------------------------+ , +----------------+ , +----------------+ ) |
 *    +---------------------------------------------------------------------------------+
 *    |
 *    | +------------+
 *    | | foo_func() |
 *    | +------------+
 *    | +------------+
 *    | | bar_func() |
 *    | +------------+
 *    |
 *    +==
 *
 *
 * Each FTile is an FTextTile or a child FTileGroup.
 *
 *         +-----+      +-----+
 *   +-----| foo |------| 4.0 |--+
 *   | let +-----+  be  +-----+  |
 *   +---------------------------+
 *     [0]   [1]   [2]    [3]
 *
 *
 *
 * 1 - Prepass to compute desired sizes.
 * 2 - Pass to arrange.
 * 3 - Pass to paint
 *
 * Arrange locally within the line, then offset from the line?
 */

// When you get to the edge of the scrollable area, you want to be able to over-scroll by just a bit.
static const float BetterScrollFeelPadding = 2.0f * CSnippetView::MinTileHeight;

/** Try to keep at least this much room between the cursor and the top of bottom of the screen. */
static const float CursorScrollMargin = 3 * CSnippetView::MinTileHeight;

/// Abstracted clipboard context, especialy for platforms that might not have the concept of a shared OS clipboard.
struct ClipboardContext
{
	CUTF8String Text;

	// TODO: (YiLiangSiew) Deprecate everything else except the `Text` member.
	// required for copy pasting else if blocks... as they are three separate nodes
	CUTF8String ConditionText;
	CUTF8String ThenText;

	Vst::NodeType Type;
	Vst::NodeType ParentType;
	uint8_t Tag;
	bool bIsAux;
};
static ClipboardContext Clipboard;

// FVplThemeManager
static constexpr float InterLineMinWidth = 16.0f;
static constexpr float InterlineRightPadding = 16.0f;
static constexpr float InterlineHeight = 8.0f;
static constexpr float InterlinePaddingFromBaseline = 2.0f;
static constexpr float ScopeBrightness = .5f;
static constexpr float ErrorHighlightWidth = 20.0f;
static constexpr float LeftGutterSymbolsWidth = 20.0f;	  // our icons are 16x16, so reserve 20 for them and have padding of 4 on LHS: ie. LHSofGutter->|[  icon] |Tiles...
static constexpr float LeftGutterSymbolsLeftPadding = 4.0f;

static int BackgroundLayer = 0;
enum class ColorPickerMode : uint8
{
	Vst = 0,
	Ast,
	EType
};

// Debug
static bool bShowDebugAnimations = true;
static bool bEnableInlineEditing = false;

// IDE config
static bool bEnableActionMenu = true;
static bool bShowLineNumbers = false;
static bool bRenderMiniMap = false;

class FTile;
class FTileGroup;
class FTextTile;
class FScopeClose;

struct FSprite
{
	FSprite(FSlateImageBrush* InSlateBrush) : SlateBrush(InSlateBrush)
	{
	}

	FLinearColor Color{1.0f, 1.0f, 1.0f, 1.0f};
	FVector2D Position{0.0f, 0.0f};
	FVector2D RenderScale{100.0f, 100.0f};
	FVector2D LayoutScale{100.0f, 100.0f};
	FSlateImageBrush* SlateBrush;
	bool bIsVisible{true};
};

// VstCrawler Implementation

/*
Insertion testing is not useful until we have a way to either check or prevent non-compiling insertions.
Currently one can insert almost anywhere and break the VPL by doing so with invalid code. For further discussion...
Furthermore, edit should also test based on possibly non-compiling edits which would require this kind of check/prevention.

MoveCursor, Delete, Copy Paste, and Edit testing are useful and have brought up a 1st round of bugs.
Most seem to be related to Clauses being parsed individually at some point causing them to not have a parent (especially PrePostNode Child Clauses).
Investigation & JIRAs for these pending
*/

typedef bool (*FVstTest)(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Node);

enum class VstTraversalMode : uint8
{
	LevelOrder,
	PreOrder,
	PostOrder
};

static void VstLevelOrderPredicate(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Root, const FVstTest TestFunc, TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>>& Failures)
{
	uLang::TArray<SPathToNode> Stack;
	Verse::Vst::TNodePtr<Verse::Vst::Node> Node;
	SPathToNode PathToNode;

	for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : Root->GetChildren())
	{
		GeneratePathToNode(Child, Root, PathToNode);
		Stack.Insert(PathToNode, 0);
	}

	while (!Stack.IsEmpty())
	{
		PathToNode = Stack.Pop();
		Node = GetNodeFromPath(Root, PathToNode);
		if (!Node.IsValid())
		{
			ensure("Could not retrieve node!");
			break;
		}

		if (!TestFunc(VplWidget, Node.AsRef()))
		{
			Failures.Add(Node.AsRef());
		}

		Node = GetNodeFromPath(Root, PathToNode);
		if (!Node.IsValid())
		{
			ensure("Could not retrieve node after undo!");
			break;
		}

		const Verse::Vst::TNodePtr<Verse::Vst::Node> AuxNode = Node->GetAux();
		if (AuxNode.IsValid())
		{
			GeneratePathToNode(AuxNode.AsRef(), Root, PathToNode);
			Stack.Insert(PathToNode, 0);
		}

		for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : Node->GetChildren())
		{
			GeneratePathToNode(Child, Root, PathToNode);
			Stack.Insert(PathToNode, 0);
		}
	}
}

static void VstPreOrderPredicate(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Root, const FVstTest TestFunc, TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>>& Failures)
{
	uLang::TArray<SPathToNode> Stack;
	Verse::Vst::TNodePtr<Verse::Vst::Node> Node;
	SPathToNode PathToNode;

	for (int i = (Root->GetChildCount() - 1); i >= 0; i--)
	{
		GeneratePathToNode(Root->GetChild(i), Root, PathToNode);
		Stack.Push(PathToNode);
	}

	while (Stack.IsFilled())
	{
		PathToNode = Stack.Pop();
		Node = GetNodeFromPath(Root, PathToNode);
		if (!Node.IsValid())
		{
			ensure("Could not retrieve node!");
			break;
		}

		if (!TestFunc(VplWidget, Node.AsRef()))
		{
			Failures.Add(Node.AsRef());
		}

		Node = GetNodeFromPath(Root, PathToNode);
		if (!Node.IsValid())
		{
			ensure("Could not retrieve node!");
			break;
		}

		const Verse::Vst::TNodePtr<Verse::Vst::Node> AuxNode = Node->GetAux();
		if (AuxNode.IsValid())
		{
			GeneratePathToNode(AuxNode.AsRef(), Root, PathToNode);
			Stack.Push(PathToNode);
		}

		for (int i = (Node->GetChildCount() - 1); i >= 0; i--)
		{
			GeneratePathToNode(Node->GetChild(i), Root, PathToNode);
			Stack.Push(PathToNode);
		}
	}
}

static void VstPostOrderPredicate(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Root, const FVstTest TestFunc, TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>>& Failures)
{
	uLang::TArray<SPathToNode> Stack;
	uLang::TArray<SPathToNode> TempStack;
	Verse::Vst::TNodePtr<Verse::Vst::Node> Node;
	SPathToNode PathToNode;

	for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : Root->GetChildren())
	{
		GeneratePathToNode(Child, Root, PathToNode);
		TempStack.Push(PathToNode);
	}

	while (TempStack.IsFilled())
	{
		PathToNode = TempStack.Pop();
		Node = GetNodeFromPath(Root, PathToNode);
		if (!Node.IsValid())
		{
			ensure("Could not retrieve node!");
			break;
		}
		Stack.Push(PathToNode);

		const Verse::Vst::TNodePtr<Verse::Vst::Node> AuxNode = Node->GetAux();
		if (AuxNode.IsValid())
		{
			GeneratePathToNode(AuxNode.AsRef(), Root, PathToNode);
			TempStack.Push(PathToNode);
		}

		for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : Node->GetChildren())
		{
			GeneratePathToNode(Child, Root, PathToNode);
			TempStack.Push(PathToNode);
		}
	}
	while (!Stack.IsEmpty())
	{
		PathToNode = Stack.Pop();
		Node = GetNodeFromPath(Root, PathToNode);
		if (!Node.IsValid())
		{
			ensure("Could not retrieve node!");
			break;
		}
		if (!TestFunc(VplWidget, Node.AsRef()))
		{
			Failures.Add(Node.AsRef());
		}
	}
}

/**
* For a any Verse::Vst::Snippet, traverse it in either Level-Order, Pre-Order, or Post-Order while
* running a predicate function on each Node. Predicate failures are returned via an array parameter 'Failures'.
*
* @param VplWidget			A reference to the SVplWidget that is being tested.
* @param Root				The root VST node of the VSt-Tree to be tested (Typically a Vst::Snippet).
* @param TestFun			A pointer to a function which returns a boolean and takes a pointer to a SVplWidget and a Vst Node as parameters.
							IE: bool(*FVstTest)(IVplWidget* VplWidget, Verse::Vst::TNodeRef<Verse::Vst::Node> Node);
* @param Failures			A TArray or Nodes which failed the predicate.
* @param Mode				An enum of type VstTraversalMode which sets the traversal type (In, Pre, Post).
*/
static bool VstTraversalTest(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Root, const FVstTest TestFunc, const VstTraversalMode Mode, TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> Failures)
{
	if (Root->GetChildren().IsEmpty())
	{
		return true;	// Snippet is empty, nothing to test
	}

	switch (Mode)
	{
		case VstTraversalMode::LevelOrder:
			VstLevelOrderPredicate(VplWidget, Root, TestFunc, Failures);
			break;
		case VstTraversalMode::PreOrder:
			VstPreOrderPredicate(VplWidget, Root, TestFunc, Failures);
			break;
		case VstTraversalMode::PostOrder:
			VstPostOrderPredicate(VplWidget, Root, TestFunc, Failures);
			break;
		default:
			break;
	}

	return Failures.IsEmpty();
}

static bool MoveCursorTest(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Node)
{
	if (Node->GetElementType() == Verse::Vst::NodeType::Snippet || Node->GetElementType() == Verse::Vst::NodeType::Package)
	{
		return true;	// Snippets & Packages have no tiles
	}

	if (!VplWidget.MoveCursor(Node, false))
		return false;
	TSharedPtr<Verse::FTile> Tile = VplWidget.GetCursorLoc()->Tile;
	VplWidget.MoveCursor(ECursorMoveDirection::Up);
	VplWidget.MoveCursor(ECursorMoveDirection::Down);
	VplWidget.MoveCursor(ECursorMoveDirection::Down);
	VplWidget.MoveCursor(ECursorMoveDirection::Up);
	VplWidget.MoveCursor(ECursorMoveDirection::Left);
	VplWidget.MoveCursor(ECursorMoveDirection::Right);
	VplWidget.MoveCursor(ECursorMoveDirection::Right);
	VplWidget.MoveCursor(ECursorMoveDirection::Left);
	if (Tile != VplWidget.GetCursorLoc()->Tile)
		return false;	 // Movement should have brought cursor back to starting tile
	return true;
};

static bool DeletionTest(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Node)
{
	if (Node->GetElementType() == Verse::Vst::NodeType::Snippet || Node->GetElementType() == Verse::Vst::NodeType::Package)
	{
		return true;	// Snippets & Packages have no tiles
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Snippet = VplWidget.GetModel()->GetProgramSnippet().GetVst();
	CUTF8String PreDeleteText = PrettyPrintVst(Snippet);

	SPathToNode PathToDeletedNode;
	GeneratePathToNode(Node, Snippet, PathToDeletedNode);
	Verse::Vst::TNodePtr<Verse::Vst::Node> NodeToDelete = GetNodeFromPath(Snippet, PathToDeletedNode);

	if (!NodeToDelete)
	{
		return false;	 // Node not found to delete
	}

	VplWidget.MoveCursor(NodeToDelete.AsRef(), false);

	if (!VplWidget.Delete())
	{
		return true;	// Node has delete disabled
	}

	if (Verse::Vst::TNodePtr<Verse::Vst::Node> NodeFromPathToDeletedNode = GetNodeFromPath(Snippet, PathToDeletedNode))
	{
		if (NodeFromPathToDeletedNode == Node)
		{
			return false;	 // Node was not deleted
		}
	}

	VplWidget.Undo();

	CUTF8String PostDeleteText = PrettyPrintVst(Snippet);
	if (PreDeleteText != PostDeleteText)
	{
		return false;	 // Undo did not return original state
	}

	return true;
};

static bool InsertionTest(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Node)
{
	if (Node->IsA<Verse::Vst::Snippet>() || Node->IsA<Verse::Vst::Package>())
	{
		return true;	// Snippets & Packages have no tiles
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Snippet = VplWidget.GetModel()->GetProgramSnippet().GetVst();
	CUTF8String PreInsertText = PrettyPrintVst(Snippet);
	SPathToNode PathToNode;
	GeneratePathToNode(Node, Snippet, PathToNode);
	VplWidget.MoveCursor(Node, false);

	uLang::TArray<uLang::VerseAssist::SCompletionItem> Items;
	uLang::VerseAssist::OnComplete(*Node, *VplWidget.GetModel()->GetDataSource()->GetOwningEnvironment()->GetBuildManagerRef()->GetProgramContext()._Program, uLang::VerseAssist::EVstNodeEditContext::Normal, uLang::VerseAssist::ESearchFilters::All, Items);

	if (VplWidget.GetCurrentInsertionMode() != EInsertionMode::Standard)
	{
		return true;	// this tile does not support insertion
	}

	if (!VplWidget.PasteText(Items.IsEmpty() ? CUTF8String("TestingInsertionVar") : Items[0].SourceString, EPasteTextOptions::Append))
	{
		return true;	// Paste was handled with a false return. Aka disabled
	}

	// TODO: (jcotton) Check insert occured?

	VplWidget.Undo();

	CUTF8String PostInsertText = PrettyPrintVst(Snippet);
	if (PreInsertText != PostInsertText)
	{
		return false;	 // Undo did not return original state
	}

	return true;
};

static bool CopyPasteTest(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Node)
{
	if (Node->GetElementType() == Verse::Vst::NodeType::Snippet || Node->GetElementType() == Verse::Vst::NodeType::Package)
	{
		return true;	// Snippets & Packages have no tiles
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Snippet = VplWidget.GetModel()->GetProgramSnippet().GetVst();
	if (Snippet->GetChildren().IsEmpty())
	{
		return false;	 // Snippet is empty, extra check here as we index and function should still be callable outside of traversal tests
	}

	CUTF8String PreCopyPasteText = PrettyPrintVst(Snippet);
	VplWidget.MoveCursor(Node, false);
	VplWidget.Copy();

	// Go to top of file and paste
	const Verse::Vst::TNodeRef<Verse::Vst::Node> TopNode = Snippet->GetChild(0);
	VplWidget.MoveCursor(TopNode, false);
	VplWidget.MoveCursor(ECursorMoveDirection::Up);
	VplWidget.Paste();

	SPathToNode PathToNode;
	PathToNode.Path.Add(0);

	VplWidget.Undo();

	CUTF8String PostCopyPasteText = PrettyPrintVst(Snippet);
	if (PreCopyPasteText != PostCopyPasteText)
	{
		return false;	 // Undo did not return original state
	}

	return true;
};

static bool EditTest(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Node>& Node)
{
	if (Node->GetElementType() == Verse::Vst::NodeType::Snippet || Node->GetElementType() == Verse::Vst::NodeType::Package)
	{
		return true;	// Snippets & Packages have no tiles
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Snippet = VplWidget.GetModel()->GetProgramSnippet().GetVst();
	CUTF8String PreEditText = PrettyPrintVst(Snippet);

	SPathToNode PathToEditedNode;
	GeneratePathToNode(Node, Snippet, PathToEditedNode);

	VplWidget.MoveCursor(Node, false);

	VplWidget.SetEditMode(true);
	if (!VplWidget.EditNodeCheck(Node))
	{
		return true;	// Edit is disabled for this Node
	}
	VplWidget.SetEditMode(false);

	if (!VplWidget.PasteText(PrettyPrintVst(Node), EPasteTextOptions::Replace))
	{
		return true;	// Paste was handled with a false return. Aka disabled
	}

	if (Verse::Vst::TNodePtr<Verse::Vst::Node> EditedNode = GetNodeFromPath(Snippet, PathToEditedNode))
	{
		if (EditedNode == Node)
		{
			return false;	 // Node was not replaced with edit
		}
	}
	else
	{
		return false;	 // Could not find edit node
	}

	VplWidget.Undo();

	CUTF8String PostEditText = PrettyPrintVst(Snippet);
	if (PreEditText != PostEditText)
	{
		return false;	 // Undo did not return original state
	}

	return true;
};

/**
 * Takes a vst::snippet (An N-ary tree of Vst nodes) belonging to a given SVplWidget and runs a suite of tests in either Level-Order, Pre-Order, or Post-Order on it.
 * Returns a boolean value based on whether all tests passed.
 *
 * @param VplWidget			A reference to the SVplWidget that is being tested.
 * @param Root				The root VST node of the VSt-Tree to be tested (Typically a Vst::Snippet).
 * @param TestFun			A pointer to a function which returns a boolean and takes a pointer to a SVplWidget and a Vst Node as parameters.
 */
static bool VstTestCrawler(IVplWidget& VplWidget, const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Snippet, const VstTraversalMode Mode)
{
	TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> Failures;

	if (!VstTraversalTest(VplWidget, Snippet, MoveCursorTest, Mode, Failures))
		return false;	 // cursor movement testing

	if (!VstTraversalTest(VplWidget, Snippet, DeletionTest, Mode, Failures))
		return false;	 // Deletion testing

	if (!VstTraversalTest(VplWidget, Snippet, InsertionTest, Mode, Failures))
		return false;	 // Insertion testing

	if (!VstTraversalTest(VplWidget, Snippet, CopyPasteTest, Mode, Failures))
		return false;	 // Copy & Paste testing

	if (!VstTraversalTest(VplWidget, Snippet, EditTest, Mode, Failures))
		return false;	 // Edit testing

	// TODO: (jcotton) crawl interlines and scope closes as MoveCursor(VstNode) will not catch all of these - EX: Double scope closes or an interline below a double scope close

	return true;
}
// VstCrawler End

// GatherTextTiles_DepthFirst moved to VplViewPolicies
static void GatherTiles_DepthFirst(const TArray<TSharedRef<FTile>>& InTiles, TArray<TSharedRef<FTile>>& OutDepthFristList)
{
	for (const TSharedRef<FTile>& SomeTile : InTiles)
	{
		if (SomeTile->IsGroup())
		{
			GatherTiles_DepthFirst(SomeTile->AsGroup().Tiles, OutDepthFristList);
			OutDepthFristList.Add(SomeTile);
		}
		else
		{
			OutDepthFristList.Add(SomeTile);
		}
	}
}

static TArray<TSharedRef<FTile>> GatherTiles_DepthFirst(const TArray<TSharedRef<FTile>>& InTiles)
{
	TArray<TSharedRef<FTile>> OutDepthFirstList;
	GatherTiles_DepthFirst(InTiles, OutDepthFirstList);
	return OutDepthFirstList;
}

class SVplWidget final : public SPanel, public IVplWidget
{
	bool bEditMode = false;

	// TODO: (YiLiangSiew) Deprecate this path since this doesn't make sense in context of the text buffer integration.
	// Templatized for both const and non-const versions
	template <class SnippetViewPtrType>
	static SnippetViewPtrType SearchSnippetViewsForTile(const TSharedRef<FTile>& Tile, TArray<SnippetViewPtrType> SnippetViews)
	{
		const Vst::Node* TopmostNode = Tile->GetVstNode()->FindSnippet();
		if (TopmostNode == nullptr)
		{
			return nullptr;
		}
		// Check if this is the top interline, this is a slight hack that will be remedied by future changes to newlines
		if (SnippetViews.Num() > 0 && SnippetViews[0]->Lines.Num() > 0 && Tile == SnippetViews[0]->Lines[0]->GetTiles()[0])
		{
			return SnippetViews[0];
		}

		for (SnippetViewPtrType ViewPtr : SnippetViews)
		{
			if (ViewPtr && ViewPtr->GetVst() == TopmostNode)
			{
				return ViewPtr;
			}
		}
		return nullptr;
	}

	template <class SnippetViewPtrType>
	static SnippetViewPtrType SearchSnippetViewsForVst(const Vst::TNodeRef<FVstNode>& VstNode, TArray<SnippetViewPtrType> SnippetViews)
	{
		const Vst::Node* TopmostNode = VstNode->FindSnippet();
		for (SnippetViewPtrType ViewPtr : SnippetViews)
		{
			if (ViewPtr && ViewPtr->GetVst() == TopmostNode)
			{
				return ViewPtr;
			}
		}

		return nullptr;
	}

	enum EInterpFunction
	{
		v_0_2_4_3,	  // Bounce
		v_0_1_2_3,	  // Linear
		v_3_1_2_3,	  // Bounce Back
		v_0_1_3_0,	  // Bounce At
		BasicCubic,
		BasicLinear,
		Default
	};

	struct FVplAnimationCurve
	{
		EInterpFunction InterpFunction;
		bool bReverse;
		float AnimTime;
		float AnimDelay;
	};

	// Animations
	struct FVplAnimationParams
	{
		FLinearColor ColorStart;
		FLinearColor ColorEnd;
		FLinearColor ColorOverride;
		FVector2D RenderScaleStart;
		FVector2D RenderScaleEnd;
		FVector2D LayoutScaleStart;
		FVector2D LayoutScaleEnd;
		FVector2D OffsetStart;
		FVector2D OffsetEnd;
		double TimeAtStart;
		float OffsetBounceCoeff;
		float Duration;
		bool bReverse;
		bool bHeatUp;
		bool bRebuildViewOnComplete;
		bool bRequestAutocompleteRefreshOnComplete;
		bool bFadeText;
		bool bFadeTile;
		bool AnimateRecursively;
		EInterpFunction InterpFunction;
		EInterpFunction RenderInterpFunction;
		EInterpFunction LayoutInterpFunction;
		EInterpFunction ColorInterpFunction;
		EInterpFunction OffsetInterpFunction;
	};

	void InitializeDefaultFVplAnimationParams(FVplAnimationParams& Params)
	{
		Params.ColorStart = {1.0f, 1.0f, 1.0f, 1.0f};
		Params.ColorEnd = {1.0f, 1.0f, 1.0f, 1.0f};
		Params.ColorOverride = {1.0f, 1.0f, 1.0f, 1.0f};
		Params.RenderScaleStart = {1.0f, 1.0f};
		Params.RenderScaleEnd = {1.0f, 1.0f};
		Params.LayoutScaleStart = {1.0f, 1.0f};
		Params.LayoutScaleEnd = {1.0f, 1.0f};
		Params.OffsetStart = {0.0f, 0.0f};
		Params.OffsetEnd = {0.0f, 0.0f};
		Params.TimeAtStart = {0.0f};
		Params.Duration = {0.25f};
		Params.OffsetBounceCoeff = {1.0f};
		Params.bReverse = false;
		Params.bHeatUp = false;
		Params.bRebuildViewOnComplete = false;
		Params.bRequestAutocompleteRefreshOnComplete = false;
		Params.bFadeText = false;
		Params.bFadeTile = false;
		Params.AnimateRecursively = true;
		Params.InterpFunction = EInterpFunction::v_0_2_4_3;
		Params.RenderInterpFunction = EInterpFunction::Default;
		Params.LayoutInterpFunction = EInterpFunction::Default;
		Params.ColorInterpFunction = EInterpFunction::Default;
		Params.OffsetInterpFunction = EInterpFunction::Default;
		return;
	}

	struct FVplAnimation
	{
		FVplAnimation(float InAnimTime, const FTileRange& InTileRange, CSnippetView* InSnippet) : _TileRange(InTileRange), _Snippet(InSnippet), _Line(InTileRange.GetFirst().Line), _AnimTime(InAnimTime)
		{
		}

		FVplAnimation(const FTileRange& InTileRange, CSnippetView* InSnippet, const FVplAnimationParams& Params)
			: _ColorStart(Params.ColorStart)
			, _ColorEnd(Params.ColorEnd)
			, _OverrideColor(Params.ColorOverride)
			, _TileRange(InTileRange)
			, _RenderScaleStart(Params.RenderScaleStart)
			, _RenderScaleEnd(Params.RenderScaleEnd)
			, _LayoutScaleStart(Params.LayoutScaleStart)
			, _LayoutScaleEnd(Params.LayoutScaleEnd)
			, _OffsetStart(Params.OffsetStart)
			, _OffsetEnd(Params.OffsetEnd)
			, _Snippet(InSnippet)
			, _Line(InTileRange.GetFirst().Line)
			, _TimeAtStart(Params.TimeAtStart)
			, _AnimTime(Params.Duration)
			, _OffsetBounceCoeff(Params.OffsetBounceCoeff)
			, _bReverse(Params.bReverse)
			, _bHeatUp(Params.bHeatUp)
			, _bRebuildViewOnComplete(Params.bRebuildViewOnComplete)
			, _bRequestAutocompleteRefreshOnComplete(Params.bRequestAutocompleteRefreshOnComplete)
			, _bFadeText(Params.bFadeText)
			, _bFadeTile(Params.bFadeTile)
			, _AnimateRecursively(Params.AnimateRecursively)
			, _InterpFunction(Params.InterpFunction)
			, _RenderInterpFunction(Params.RenderInterpFunction)
			, _LayoutInterpFunction(Params.LayoutInterpFunction)
			, _ColorInterpFunction(Params.ColorInterpFunction)
			, _OffsetInterpFunction(Params.OffsetInterpFunction)
		{
		}

	private:
		FLinearColor _ColorStart{1.0f, 1.0f, 1.0f, 1.0f};
		FLinearColor _ColorEnd{1.0f, 1.0f, 1.0f, 1.0f};
		FLinearColor _OverrideColor{1.0f, 1.0f, 1.0f, 1.0f};
		FTileRange _TileRange;
		FVector2D _RenderScaleStart{1.0f, 1.0f};
		FVector2D _RenderScaleEnd{1.0f, 1.0f};
		FVector2D _LayoutScaleStart{1.0f, 1.0f};
		FVector2D _LayoutScaleEnd{1.0f, 1.0f};
		FVector2D _OffsetStart{0.0f, 0.0f};
		FVector2D _OffsetEnd{0.0f, 0.0f};
		CSnippetView* _Snippet;
		TSharedPtr<FTileLine> _Line;
		double _TimeAtStart{0.0f};
		float _AnimTime{0.25f};
		float _OffsetBounceCoeff{1.0f};
		bool _bReverse{false};
		bool _bHeatUp{false};
		bool _bRebuildViewOnComplete{false};
		bool _bRequestAutocompleteRefreshOnComplete{false};
		bool _bFadeText{false};
		bool _bFadeTile{false};
		bool _AnimateRecursively{true};
		EInterpFunction _InterpFunction{EInterpFunction::v_0_2_4_3};
		EInterpFunction _RenderInterpFunction{EInterpFunction::Default};
		EInterpFunction _LayoutInterpFunction{EInterpFunction::Default};
		EInterpFunction _ColorInterpFunction{EInterpFunction::Default};
		EInterpFunction _OffsetInterpFunction{EInterpFunction::Default};

		TArray<float> _InterpData;

	public:
		const FTileRange& TileRange()
		{
			return _TileRange;
		}
		CSnippetView* Snippet()
		{
			return _Snippet;
		}
		TSharedPtr<FTileLine> Line()
		{
			return _Line;
		}

		FVplAnimation& ColorStart(const FLinearColor& InOverrideColor)
		{
			_ColorStart = InOverrideColor;
			return *this;
		}
		const FLinearColor& ColorStart()
		{
			return _ColorStart;
		}

		FVplAnimation& ColorEnd(const FLinearColor& InOverrideColor)
		{
			_ColorEnd = InOverrideColor;
			return *this;
		}
		const FLinearColor& ColorEnd()
		{
			return _ColorEnd;
		}

		const float& AnimTime()
		{
			return _AnimTime;
		}
		FVplAnimation& AnimTime(const float& InAnimTime)
		{
			_AnimTime = InAnimTime;
			return *this;
		}

		FVplAnimation& bReverse(const bool& InbReverse)
		{
			_bReverse = InbReverse;
			return *this;
		}
		const bool& bReverse()
		{
			return _bReverse;
		}

		FVplAnimation& RenderScaleStart(const FVector2D& InScaleStart)
		{
			_RenderScaleStart = InScaleStart;
			return *this;
		}
		const FVector2D& RenderScaleStart()
		{
			return _RenderScaleStart;
		}

		FVplAnimation& RenderScaleEnd(const FVector2D& InScaleEnd)
		{
			_RenderScaleEnd = InScaleEnd;
			return *this;
		}
		const FVector2D& RenderScaleEnd()
		{
			return _RenderScaleEnd;
		}

		FVplAnimation& LayoutScaleStart(const FVector2D& InScaleStart)
		{
			_LayoutScaleStart = InScaleStart;
			return *this;
		}
		const FVector2D& LayoutScaleStart()
		{
			return _LayoutScaleStart;
		}

		FVplAnimation& LayoutScaleEnd(const FVector2D& InScaleEnd)
		{
			_LayoutScaleEnd = InScaleEnd;
			return *this;
		}
		const FVector2D& LayoutScaleEnd()
		{
			return _LayoutScaleEnd;
		}

		FVplAnimation& OffsetStart(const FVector2D& InOffsetStart)
		{
			_OffsetStart = InOffsetStart;
			return *this;
		}
		const FVector2D& OffsetStart()
		{
			return _OffsetStart;
		}

		FVplAnimation& OffsetEnd(const FVector2D& InOffsetEnd)
		{
			_OffsetEnd = InOffsetEnd;
			return *this;
		}
		const FVector2D& OffsetEnd()
		{
			return _OffsetEnd;
		}

		FVplAnimation& OverrideColor(const FLinearColor& InOverrideColor)
		{
			_OverrideColor = InOverrideColor;
			return *this;
		}
		const FLinearColor& OverrideColor()
		{
			return _OverrideColor;
		}

		FVplAnimation& TimeAtStart(const double& InTimeAtStart)
		{
			_TimeAtStart = InTimeAtStart;
			return *this;
		}
		const double& TimeAtStart()
		{
			return _TimeAtStart;
		}

		FVplAnimation& bHeatUp(const bool& InbHeatUp)
		{
			_bHeatUp = InbHeatUp;
			return *this;
		}
		const bool& bHeatUp()
		{
			return _bHeatUp;
		}

		FVplAnimation& bRebuildViewOnComplete(const bool& InbRebuildViewOnComplete)
		{
			_bRebuildViewOnComplete = InbRebuildViewOnComplete;
			return *this;
		}
		const bool& bRebuildViewOnComplete()
		{
			return _bRebuildViewOnComplete;
		}

		FVplAnimation& bRequestAutocompleteRefreshOnComplete(const bool& InbRequestAutocompleteRefreshOnComplete)
		{
			_bRequestAutocompleteRefreshOnComplete = InbRequestAutocompleteRefreshOnComplete;
			return *this;
		}
		const bool& bRequestAutocompleteRefreshOnComplete()
		{
			return _bRequestAutocompleteRefreshOnComplete;
		}

		FVplAnimation& bFadeText(const bool& InbFadeText)
		{
			_bFadeText = InbFadeText;
			return *this;
		}
		const bool& bFadeText()
		{
			return _bFadeText;
		}

		FVplAnimation& bFadeTile(const bool& InbFadeTile)
		{
			_bFadeTile = InbFadeTile;
			return *this;
		}
		const bool& bFadeTile()
		{
			return _bFadeTile;
		}

		FVplAnimation& OffsetBounceCoeff(const float& InOffsetBounceCoeff)
		{
			_OffsetBounceCoeff = InOffsetBounceCoeff;
			return *this;
		}
		const float& OffsetBounceCoeff()
		{
			return _OffsetBounceCoeff;
		}

		FVplAnimation& AnimateRecursively(const bool& InAnimateRecursively)
		{
			_AnimateRecursively = InAnimateRecursively;
			return *this;
		}
		const bool& AnimateRecursively()
		{
			return _AnimateRecursively;
		}

		FVplAnimation& InterpFunction(const EInterpFunction InInterpFunction)
		{
			_InterpFunction = InInterpFunction;
			return *this;
		}
		const EInterpFunction InterpFunction()
		{
			return _InterpFunction;
		}

		FVplAnimation& RenderInterpOverride(const EInterpFunction InInterpFunction)
		{
			_RenderInterpFunction = InInterpFunction;
			return *this;
		}
		const EInterpFunction RenderInterpOverride()
		{
			return _RenderInterpFunction;
		}

		FVplAnimation& LayoutInterpOverride(const EInterpFunction InInterpFunction)
		{
			_LayoutInterpFunction = InInterpFunction;
			return *this;
		}
		const EInterpFunction LayoutInterpOverride()
		{
			return _LayoutInterpFunction;
		}

		FVplAnimation& ColorInterpOverride(const EInterpFunction InInterpFunction)
		{
			_ColorInterpFunction = InInterpFunction;
			return *this;
		}
		const EInterpFunction ColorInterpOverride()
		{
			return _ColorInterpFunction;
		}

		FVplAnimation& OffsetInterpOverride(const EInterpFunction InInterpFunction)
		{
			_OffsetInterpFunction = InInterpFunction;
			return *this;
		}
		const EInterpFunction OffsetInterpOverride()
		{
			return _OffsetInterpFunction;
		}

		TArray<float>& AccessInterpData()
		{
			return _InterpData;
		}
		const TArray<float>& GetInterpData()
		{
			return _InterpData;
		}
	};

	struct FVplSpriteAnimation
	{
		FVplSpriteAnimation(float InAnimTime, TSharedPtr<FSprite> InSprite) : _Sprite(InSprite), _AnimTime(InAnimTime)
		{
		}

	private:
		// Sprite
		TSharedPtr<FSprite> _Sprite{nullptr};
		bool _bDestroyOnComplete{false};

		// Basic Anim
		FLinearColor _ColorStart{1.0f, 1.0f, 1.0f, 1.0f};
		FLinearColor _ColorEnd{1.0f, 1.0f, 1.0f, 1.0f};
		FLinearColor _OverrideColor{1.0f, 1.0f, 1.0f, 1.0f};
		FVector2D _RenderScaleStart{1.0f, 1.0f};
		FVector2D _RenderScaleEnd{1.0f, 1.0f};
		FVector2D _LayoutScaleStart{1.0f, 1.0f};
		FVector2D _LayoutScaleEnd{1.0f, 1.0f};
		FVector2D _OffsetStart{0.0f, 0.0f};
		FVector2D _OffsetEnd{0.0f, 0.0f};
		CSnippetView* _Snippet;
		double _TimeAtStart{0.0f};
		float _AnimTime{0.25f};
		bool _bReverse{false};
		EInterpFunction _InterpFunction{EInterpFunction::v_0_2_4_3};

	public:
		// Sprite tracks
		const TSharedPtr<FSprite> Sprite()
		{
			return _Sprite;
		}
		TSharedPtr<FSprite> AccessSprite()
		{
			return _Sprite;
		}
		CSnippetView* AccessSnippet()
		{
			return _Snippet;
		}

		// Basic Anim Tracks
		FVplSpriteAnimation& bDestroyOnComplete(const bool& InbDestroyOnComplete, CSnippetView* InSnippet)
		{
			_bDestroyOnComplete = InbDestroyOnComplete;
			_Snippet = InSnippet;
			return *this;
		}
		const bool& bDestroyOnComplete()
		{
			return _bDestroyOnComplete;
		}

		FVplSpriteAnimation& ColorStart(const FLinearColor& InOverrideColor)
		{
			_ColorStart = InOverrideColor;
			return *this;
		}
		const FLinearColor& ColorStart()
		{
			return _ColorStart;
		}

		FVplSpriteAnimation& ColorEnd(const FLinearColor& InOverrideColor)
		{
			_ColorEnd = InOverrideColor;
			return *this;
		}
		const FLinearColor& ColorEnd()
		{
			return _ColorEnd;
		}

		const float& AnimTime()
		{
			return _AnimTime;
		}
		FVplSpriteAnimation& AnimTime(const float& InAnimTime)
		{
			_AnimTime = InAnimTime;
			return *this;
		}

		FVplSpriteAnimation& bReverse(const bool& InbReverse)
		{
			_bReverse = InbReverse;
			return *this;
		}
		const bool& bReverse()
		{
			return _bReverse;
		}

		FVplSpriteAnimation& RenderScaleStart(const FVector2D& InScaleStart)
		{
			_RenderScaleStart = InScaleStart;
			return *this;
		}
		const FVector2D& RenderScaleStart()
		{
			return _RenderScaleStart;
		}

		FVplSpriteAnimation& RenderScaleEnd(const FVector2D& InScaleEnd)
		{
			_RenderScaleEnd = InScaleEnd;
			return *this;
		}
		const FVector2D& RenderScaleEnd()
		{
			return _RenderScaleEnd;
		}

		FVplSpriteAnimation& LayoutScaleStart(const FVector2D& InScaleStart)
		{
			_LayoutScaleStart = InScaleStart;
			return *this;
		}
		const FVector2D& LayoutScaleStart()
		{
			return _LayoutScaleStart;
		}

		FVplSpriteAnimation& LayoutScaleEnd(const FVector2D& InScaleEnd)
		{
			_LayoutScaleEnd = InScaleEnd;
			return *this;
		}
		const FVector2D& LayoutScaleEnd()
		{
			return _LayoutScaleEnd;
		}

		FVplSpriteAnimation& OffsetStart(const FVector2D& InOffsetStart)
		{
			_OffsetStart = InOffsetStart;
			return *this;
		}
		const FVector2D& OffsetStart()
		{
			return _OffsetStart;
		}

		FVplSpriteAnimation& OffsetEnd(const FVector2D& InOffsetEnd)
		{
			_OffsetEnd = InOffsetEnd;
			return *this;
		}
		const FVector2D& OffsetEnd()
		{
			return _OffsetEnd;
		}

		FVplSpriteAnimation& OverrideColor(const FLinearColor& InOverrideColor)
		{
			_OverrideColor = InOverrideColor;
			return *this;
		}
		const FLinearColor& OverrideColor()
		{
			return _OverrideColor;
		}

		FVplSpriteAnimation& TimeAtStart(const double& InTimeAtStart)
		{
			_TimeAtStart = InTimeAtStart;
			return *this;
		}
		const double& TimeAtStart()
		{
			return _TimeAtStart;
		}

		FVplSpriteAnimation& InterpFunction(const EInterpFunction InInterpFunction)
		{
			_InterpFunction = InInterpFunction;
			return *this;
		}
		const EInterpFunction InterpFunction()
		{
			return _InterpFunction;
		}
	};

	void PlayAnim(TSharedRef<FVplAnimation> Anim, float delay = 0.0f)
	{
		if (bShowDebugAnimations)
		{
			Anim->TimeAtStart(FSlateApplication::Get().GetCurrentTime() + delay);
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateRaw(this, &SVplWidget::BasicTileAnimation, Anim));
		}
	}

	void PlayAnim(TSharedRef<FVplSpriteAnimation> Anim, float delay = 0.0f)
	{
		if (bShowDebugAnimations)
		{
			Anim->TimeAtStart(FSlateApplication::Get().GetCurrentTime() + delay);
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateRaw(this, &SVplWidget::BasicSpriteAnimation, Anim));
		}
	}

	void PingCursor_Anim(CSnippetView& SnippetRef)
	{
		// Notify at cursor location
		const FVector2D PinDrawLocation = CursorRenderLoc + FVector2D(0.0f, 10.0f);

		// debug swap animations
		// static int anim = 0;
		// int animID = anim++ % 2;

		// if (animID == 0)
		{
			SnippetRef.Sprites.Add(MakeShareable(new FSprite(VplStyle().Ping)));
			FVplSpriteAnimation Anim = FVplSpriteAnimation(.3f, SnippetRef.Sprites.Last())
										   .ColorStart(FLinearColor::White)
										   .ColorEnd(FLinearColor(1.0f, 1.0f, 1.0f, 0.0f))
										   .bDestroyOnComplete(true, &SnippetRef)
										   .RenderScaleStart(FVector2D(0.0f, 0.0f))
										   .RenderScaleEnd(FVector2D(100.0f, 100.0f))
										   .LayoutScaleStart(FVector2D(0.0f, 0.0f))
										   .LayoutScaleEnd(FVector2D(100.0f, 100.0f))
										   .OffsetStart(PinDrawLocation)
										   .OffsetEnd(PinDrawLocation)
										   .InterpFunction(v_0_1_2_3);

			PlayAnim(MakeShared<FVplSpriteAnimation>(Anim));
		}

		// if (animID == 0)
		{
			SnippetRef.Sprites.Add(MakeShareable(new FSprite(VplStyle().Ping)));
			FVplSpriteAnimation Anim = FVplSpriteAnimation(.3f, SnippetRef.Sprites.Last())
										   .ColorStart(FLinearColor::White)
										   .ColorEnd(FLinearColor(1.0f, 1.0f, 1.0f, 0.0f))
										   .bDestroyOnComplete(true, &SnippetRef)
										   .RenderScaleStart(FVector2D(0.0f, 0.0f))
										   .RenderScaleEnd(FVector2D(100.0f, 100.0f))
										   .LayoutScaleStart(FVector2D(0.0f, 0.0f))
										   .LayoutScaleEnd(FVector2D(100.0f, 100.0f))
										   .OffsetStart(PinDrawLocation)
										   .OffsetEnd(PinDrawLocation)
										   .InterpFunction(v_0_1_2_3);

			PlayAnim(MakeShared<FVplSpriteAnimation>(Anim), .1f);
		}
	}

	SLATE_BEGIN_ARGS(SVplWidget)
	{
		_Visibility = EVisibility::Visible;
		_Clipping = EWidgetClipping::ClipToBounds;
		_bEnableMutations = false;
	}
	SLATE_ARGUMENT_DEFAULT(float, WheelScrollMultiplier){GetGlobalScrollAmount()};
	SLATE_ARGUMENT(TSharedPtr<SScrollBar>, VerticalScrollBar)
	SLATE_ARGUMENT(TSharedPtr<SScrollBar>, HorizontalScrollBar)
	SLATE_ARGUMENT(TSharedPtr<IVplHost>, Host)
	SLATE_ARGUMENT(::TOptional<TSharedPtr<IVplCursorControlPolicy>>, CursorControlPolicy)
	SLATE_ARGUMENT(bool, bEnableMutations)
	SLATE_EVENT(FOnTilePicked, OnTilePicked)
	SLATE_EVENT(FOnTileCursorChanged, OnTileCursorChangedDelayed)
	SLATE_ARGUMENT(bool, bIsTileMenu)
	SLATE_END_ARGS()

public:
	SVplWidget()
		: PreviewText("")
		, WheelScrollMultiplier(CSnippetView::MinTileHeight)
		, ScaleRate(0.15f)
		, MinScale(0.1f)
		, MaxScale(2.0f)
		, bSaveLastTileOnLine(false)
		, LastMoveDirection(ECursorMoveDirection::Up)
		, XOffsetOfLastMovement(0.0f)
		, CursorRenderLoc(0, 0)
		, Heat(0.0f)
		, ErrorHeat(0.0f)
		, Interline_RenderScale(1.0f, 1.0f)
		, Interline_RenderPosition(0.0f, 0.0f)
		, ActionMenu_RenderPosition(100.0f, 0.0f)
		, ToggleExpandedMenu(false)
		, ChildSlot(this)
		, LastDPIScale(1.0f)
		, LastLocalWidgetSize(0.0f, 0.0f)
		, SearchResultIndexOffset(0)
		, CachedThumbstickValue_X(0.0f)
		, CachedThumbstickValue_Y(0.0f)
		, LastMove(ECursorMoveDirection::Refresh)
		, bInputAllowed(true)
		, DelayAfterFirstInteraction(0.32f)
		, MaxRepeatTime(0.05f)
		, MinRepeatTime(0.05f)
		, RepeatsBeforeTimeChange(1)
		, RepeatsForMinTime(0)
		, RepeatCount(0)
		, CurrentBookmark(0)
		, LeftPadding(0)
		, HoldToExpandActionMenuAnimPercent(0.0f)
		, DerivedScrollOffset(0, 0)
		, TargetScrollOffset(0, 0)
		, bEnableMutations(true)
	{
	}

	TSharedRef<SWidget> MakeButton(FSlateImageBrush* KeyIcon, FLinearColor KeyIconColor = FLinearColor::White, FLinearColor ButtonColor = FLinearColor::Black)
	{
		return SNew(SOverlay) + SOverlay::Slot().VAlign(VAlign_Fill).HAlign(HAlign_Fill)[SNew(SImage).Image(VplStyle().KeyBackground).ColorAndOpacity(ButtonColor)] +
			   SOverlay::Slot().VAlign(VAlign_Center).HAlign(HAlign_Center).Padding(FMargin(5.0f, -5.0f))[SNew(SImage).Image(KeyIcon).ColorAndOpacity(KeyIconColor)];
	}

	TSharedRef<SWidget> MakeButton(FText KeyText, FLinearColor TextColor = FLinearColor::White, FLinearColor ButtonColor = FLinearColor::Black)
	{
		return SNew(SOverlay) + SOverlay::Slot().VAlign(VAlign_Fill).HAlign(HAlign_Fill)[SNew(SImage).Image(VplStyle().KeyBackground).ColorAndOpacity(ButtonColor)] +
			   SOverlay::Slot().VAlign(VAlign_Center).HAlign(HAlign_Center).Padding(FMargin(5.0f, -5.0f))[SNew(STextBlock).Text(KeyText).ColorAndOpacity(TextColor).TextStyle(&VplStyle().BoldTextBlock_Small)];
	}

	void Construct(const FArguments& Args, TSharedRef<CVplModel> InModel)
	{
		//
		// Widget Construction
		//
		{
			WheelScrollMultiplier = Args._WheelScrollMultiplier;

			if (Args._VerticalScrollBar.IsValid())
			{
				VerticalScrollBar = Args._VerticalScrollBar;
				VerticalScrollBar->SetOnUserScrolled(FOnUserScrolled::CreateSP(this, &SVplWidget::OnUserScrolledVertical));
			}

			if (Args._HorizontalScrollBar.IsValid())
			{
				HorizontalScrollBar = Args._HorizontalScrollBar;
				HorizontalScrollBar->SetOnUserScrolled(FOnUserScrolled::CreateSP(this, &SVplWidget::OnUserScrolledHorizontal));
			}

			Host = Args._Host;

			if (Args._CursorControlPolicy.IsSet())
			{
				CursorControlPolicy = Args._CursorControlPolicy.GetValue();
			}
			else
			{
				CursorControlPolicy = MakeShared<ISkipCosmeticNavPolicy>();
			}

			OnTilePicked = Args._OnTilePicked;
			OnTileCursorChangedDelayed = Args._OnTileCursorChangedDelayed;
			bEnableMutations = Args._bEnableMutations;
			bIsTileMenu = Args._bIsTileMenu;
		}

		//
		// Model-View setup
		//
		SetModel(InModel);
		TextToTile_Preview.SnippetModelPtr = &TextToTile_Model;

		// FadeIn Init Anim
		if (Program.Lines.Num() > 0)
		{
			Vst::TNodeRef<FVstNode> Node = Program.Lines[0]->AccessTiles()[0].Get().GetVstNode();
			FTileRange* RangeBegin = Program.VstToTile.Find(Node);
			Vst::TNodeRef<FVstNode> Node2 = Program.Lines[Program.Lines.Num() - 1]->AccessTiles()[Program.Lines[Program.Lines.Num() - 1]->AccessTiles().Num() - 1].Get().GetVstNode();
			FTileRange* RangeEnd = Program.VstToTile.Find(Node2);

			// some clauses do not have tiles, in this case look at the parent
			if (!RangeEnd && Node2->AccessParent())
				RangeEnd = Program.VstToTile.Find(Node2->AccessParent()->GetSharedSelf());

			if (ensureMsgf(RangeBegin && RangeEnd, TEXT("These should always be valid, if one is null then there is an issue in the tile gen")))
			{
				FTileRange FullProgramRange{RangeBegin->GetFirst(), RangeEnd->GetLast()};
				FVplAnimation Anim = FVplAnimation(0.13f, FullProgramRange, &Program)
										 //.RenderScaleStart(FVector2D(1.1f, 1.3f))
										 //.LayoutScaleStart(FVector2D(1.1f, 1.3f))
										 .bHeatUp(true)
										 .bReverse(false)
										 //.bFadeText(true)
										 .OverrideColor(FLinearColor::Black)
										 .InterpFunction(EInterpFunction::BasicCubic);
				PlayAnim(MakeShared<FVplAnimation>(Anim));
			}
		}

		// Init Input
		InitCommandList();

		// @stanley.hayes Until those extra commands actually do something, this menu is redundant.
		if (CursorControlPolicy->IsInterLineNavable())
		{
			InitActionMenu();
		}

		// Select 1st Line
		MoveCursor(ECursorMoveDirection::Down);
	}

	bool SetModel(const TSharedPtr<CVplModel>& InModel) override
	{
		this->Model = InModel;

		// Set SemanticInfo for themes
		FVplThemeManager::Get()->SetSemanticProgram(Model->GetDataSource()->GetOwningEnvironment()->GetBuildManagerRef()->GetProgramContext()._Program);

		// Register change notification
		Model->OnStructureChanged().AddSP(this, &SVplWidget::OnStructureChanged);
		Model->OnPropertyChanged().AddSP(this, &SVplWidget::OnPropertyChanged);
		Model->OnModelTextBufferUpdated().AddSP(this, &SVplWidget::OnModelTextBufferUpdated);
		Model->OnModelTextBufferUpdateFailure().AddSP(this, &SVplWidget::OnModelTextBufferUpdateFailure);

		Model->OnVstHighlighted().AddSP(this, &SVplWidget::SetNodeToHighlight);
		// A new model means the snippet structure changed; force an update.
		OnSnippetsChanged();

		return true;
	}

	FOnTileCursorChanged& GetOnTileCursorChangedDelayed()
	{
		return OnTileCursorChangedDelayed;
	}
	const FVplCursorLocation& GetCursorLocation() const
	{
		return CursorLoc;
	}

	void UnimplementedFunction()
	{
	}
	TSharedPtr<FUICommandList> CommandList;
	class VplUICommands final : public TCommands<VplUICommands>
	{
	public:
		VplUICommands() : TCommands<VplUICommands>(TEXT("VVCommands"), NSLOCTEXT("VVCommands", "Visual Verse Commands", "Visual Verse Commands"), NAME_None, FCoreStyle::Get().GetStyleSetName())
		{
		}

		virtual void RegisterCommands() override
		{
			UI_COMMAND(Command_ShiftMoveDown, "ShiftMoveUp", "Shift Move Cursor Up", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::S), FInputChord(EModifierKey::Shift, EKeys::Down));
			UI_COMMAND(Command_ShiftMoveUp, "ShiftMoveDown", "Shift Move Cursor Down", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::W), FInputChord(EModifierKey::Shift, EKeys::Up));
			UI_COMMAND(Command_ShiftMoveLeft, "ShiftMoveLeft", "Shift Move Cursor Left", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::A), FInputChord(EModifierKey::Shift, EKeys::Left));
			UI_COMMAND(Command_ShiftMoveRight, "ShiftMoveRight", "Shift Move Cursor Right", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::D), FInputChord(EModifierKey::Shift, EKeys::Right));

			UI_COMMAND(Command_MoveDown, "MoveUp", "Move Cursor Up", EUserInterfaceActionType::Button, FInputChord(EKeys::S), FInputChord(EKeys::Down));
			UI_COMMAND(Command_MoveUp, "MoveDown", "Move Cursor Down", EUserInterfaceActionType::Button, FInputChord(EKeys::W), FInputChord(EKeys::Up));
			UI_COMMAND(Command_MoveLeft, "MoveLeft", "Move Cursor Left", EUserInterfaceActionType::Button, FInputChord(EKeys::A), FInputChord(EKeys::Left));
			UI_COMMAND(Command_MoveRight, "MoveRight", "Move Cursor Right", EUserInterfaceActionType::Button, FInputChord(EKeys::D), FInputChord(EKeys::Right));
			UI_COMMAND(Command_Home, "BeginLine", "Move Cursor Left", EUserInterfaceActionType::Button, FInputChord(EKeys::Home), FInputChord(EKeys::Gamepad_LeftShoulder));
			UI_COMMAND(Command_End, "EndLine", "Move Cursor Right", EUserInterfaceActionType::Button, FInputChord(EKeys::End), FInputChord(EKeys::Gamepad_RightShoulder));

			UI_COMMAND(Command_Cut, "Cut", "Cut", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::X));
			UI_COMMAND(Command_Copy, "Copy", "Copy", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::C));
			UI_COMMAND(Command_Paste, "Paste", "Paste Clipboard", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::V));
			UI_COMMAND(Command_Delete, "Delete", "Delete Tile", EUserInterfaceActionType::Button, FInputChord(EKeys::Delete));

			UI_COMMAND(Command_Select, "Select", "New Tile Menu", EUserInterfaceActionType::Button, FInputChord(EKeys::Enter));
			// TODO: (YiLiangSiew) Cannot overload with the same chord. Need to figure out a better way to do this.
			UI_COMMAND(Command_Select_NTM, "Select Tile", "Select Tile", EUserInterfaceActionType::Button, FInputChord(EKeys::Enter), FInputChord(EKeys::Gamepad_FaceButton_Bottom));

			UI_COMMAND(Command_Edit, "Edit", "Edit Tile", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::E));
			UI_COMMAND(Command_WrapAssign, "Wrap In Assignment", "Wrap in Assignment", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::E));
			// TODO: (YiLiangSiew) Figure out why EKeys::Caret and EKeys::Exclamation don't work in these cases.
			UI_COMMAND(Command_MakePointer, "Make Pointer", "Add pointer (^)", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::Six));
			UI_COMMAND(Command_MakeOptional, "Make Optional", "Add optional (?)", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::Slash));
			UI_COMMAND(Command_MakeInverse, "Make Inverse", "Inverse result", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::One));
			UI_COMMAND(Command_ToggleComment, "Toggle Comment", "Comment/uncomment selection", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::Slash));
			UI_COMMAND(Command_ToggleNewlineAfter, "Toggle newline after", "Inserts/removes a newline", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::Enter));
			UI_COMMAND(Command_ActivateInlineEditing, "Activate Inline Editing", "Edit the current selection", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::E));
			UI_COMMAND(Command_AutoFormatSelection, "Auto-format Selection", "Auto-format selection.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::F));

			UI_COMMAND(Command_Undo, "Undo", "Undo", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::Z));
			UI_COMMAND(Command_Redo, "Redo", "Redo", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::Z));

			UI_COMMAND(Command_Find, "FindInFile", "Symbol Search", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::F));
			UI_COMMAND(Command_FindFile, "File Search", "File Search", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::Comma));
			UI_COMMAND(Command_GoToDefinition, "GoToDefinition", "Navigate to definition", EUserInterfaceActionType::Button, FInputChord(EKeys::F12));

			UI_COMMAND(Command_ToggleMenu, "Toggle Menu", "Toggle Menu", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::M));
			UI_COMMAND(Command_ZoomIn, "Zoom In", "Zoom In", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::Equals));
			UI_COMMAND(Command_ZoomOut, "Zoom Out", "Zoom Out", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::Hyphen));
			UI_COMMAND(Command_ToggleLineNumbers, "Toggle Line Numbers", "Toggles the display of line numbers.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::G));
			UI_COMMAND(Command_ToggleCodeOverview, "Toggle Code Overview", "Toggles a small code overview display.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::O));

			UI_COMMAND(Command_AddOrSelectAttributeNode, "Add Or Select Attribute Node", "Add Or Select Attribute Node", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::A));

			UI_COMMAND(Command_SaveFile, "Save File", "Save File", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::S));
			UI_COMMAND(Command_LoadFile, "Load File", "Load File", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::O));

			// VPL Controls
			TArray<TSharedPtr<FUICommandInfo>> MoveCommands;
			MoveCommands.Add(Command_MoveUp);
			MoveCommands.Add(Command_MoveLeft);
			MoveCommands.Add(Command_MoveDown);
			MoveCommands.Add(Command_MoveRight);

			MoveCommands.Add(Command_Home);
			MoveCommands.Add(Command_End);

			TArray<TSharedPtr<FUICommandInfo>> DeleteCommand;
			DeleteCommand.Add(Command_Delete);

			TArray<TSharedPtr<FUICommandInfo>> SelectCommand;
			SelectCommand.Add(Command_Select);

			TArray<TSharedPtr<FUICommandInfo>> EditCommands;
			EditCommands.Add(Command_Edit);
			EditCommands.Add(Command_WrapAssign);
			EditCommands.Add(Command_MakePointer);
			EditCommands.Add(Command_MakeOptional);
			EditCommands.Add(Command_MakeInverse);
			EditCommands.Add(Command_ToggleComment);
			EditCommands.Add(Command_ToggleNewlineAfter);
			EditCommands.Add(Command_ActivateInlineEditing);
			EditCommands.Add(Command_AutoFormatSelection);

			TArray<TSharedPtr<FUICommandInfo>> Transactions;
			Transactions.Add(Command_Copy);
			Transactions.Add(Command_Paste);
			Transactions.Add(Command_Undo);
			Transactions.Add(Command_Redo);
			Transactions.Add(Command_Cut);
			Transactions.Add(Command_AddOrSelectAttributeNode);

			TArray<TSharedPtr<FUICommandInfo>> IdeControls;
			IdeControls.Add(Command_Find);
			IdeControls.Add(Command_FindFile);
			IdeControls.Add(Command_GoToDefinition);
			IdeControls.Add(Command_ToggleMenu);
			IdeControls.Add(Command_ZoomIn);
			IdeControls.Add(Command_ZoomOut);
			IdeControls.Add(Command_ToggleLineNumbers);
			IdeControls.Add(Command_ToggleCodeOverview);

			RegisterControlGroup(MoveCommands, 4);
			RegisterControlGroup(SelectCommand);
			RegisterControlGroup(DeleteCommand);
			RegisterControlGroup(EditCommands);
			RegisterControlGroup(Transactions, 4);
			RegisterControlGroup(IdeControls);

			// New Tile Menu Controls
			TArray<TSharedPtr<FUICommandInfo>> MoveCommands_NTM;
			MoveCommands_NTM.Add(Command_MoveUp);
			MoveCommands_NTM.Add(Command_MoveLeft);
			MoveCommands_NTM.Add(Command_MoveDown);
			MoveCommands_NTM.Add(Command_MoveRight);

			TArray<TSharedPtr<FUICommandInfo>> SelectCommand_NTM;
			SelectCommand_NTM.Add(Command_Select_NTM);

			RegisterControlGroup_NTM(MoveCommands_NTM, 4);
			RegisterControlGroup_NTM(SelectCommand_NTM);
			RegisterControlGroup_NTM(IdeControls);
		}

		TSharedPtr<FUICommandInfo> Command_ShiftMoveUp;
		TSharedPtr<FUICommandInfo> Command_ShiftMoveDown;
		TSharedPtr<FUICommandInfo> Command_ShiftMoveLeft;
		TSharedPtr<FUICommandInfo> Command_ShiftMoveRight;
		TSharedPtr<FUICommandInfo> Command_MoveUp;
		TSharedPtr<FUICommandInfo> Command_MoveDown;
		TSharedPtr<FUICommandInfo> Command_MoveLeft;
		TSharedPtr<FUICommandInfo> Command_MoveRight;
		TSharedPtr<FUICommandInfo> Command_Home;
		TSharedPtr<FUICommandInfo> Command_End;
		TSharedPtr<FUICommandInfo> Command_Cut;
		TSharedPtr<FUICommandInfo> Command_Copy;
		TSharedPtr<FUICommandInfo> Command_Paste;
		TSharedPtr<FUICommandInfo> Command_Delete;
		TSharedPtr<FUICommandInfo> Command_Select;
		TSharedPtr<FUICommandInfo> Command_Edit;
		TSharedPtr<FUICommandInfo> Command_Select_NTM;
		TSharedPtr<FUICommandInfo> Command_Undo;
		TSharedPtr<FUICommandInfo> Command_Redo;
		TSharedPtr<FUICommandInfo> Command_Find;
		TSharedPtr<FUICommandInfo> Command_WrapAssign;
		TSharedPtr<FUICommandInfo> Command_MakePointer;
		TSharedPtr<FUICommandInfo> Command_MakeOptional;
		TSharedPtr<FUICommandInfo> Command_MakeInverse;
		TSharedPtr<FUICommandInfo> Command_ToggleComment;
		TSharedPtr<FUICommandInfo> Command_ToggleNewlineAfter;
		TSharedPtr<FUICommandInfo> Command_ActivateInlineEditing;
		TSharedPtr<FUICommandInfo> Command_AutoFormatSelection;
		TSharedPtr<FUICommandInfo> Command_FindFile;
		TSharedPtr<FUICommandInfo> Command_GoToDefinition;
		TSharedPtr<FUICommandInfo> Command_ToggleMenu;
		TSharedPtr<FUICommandInfo> Command_ZoomIn;
		TSharedPtr<FUICommandInfo> Command_ZoomOut;
		TSharedPtr<FUICommandInfo> Command_ToggleLineNumbers;
		TSharedPtr<FUICommandInfo> Command_ToggleCodeOverview;
		TSharedPtr<FUICommandInfo> Command_AddOrSelectAttributeNode;
		TSharedPtr<FUICommandInfo> Command_SaveFile;
		TSharedPtr<FUICommandInfo> Command_LoadFile;

		// TODO: (YiLiangSiew) Uhm, this really could just be an array + int. Why is this even a pair? Need to refactor this.
		TArray<TPair<TArray<TSharedPtr<FUICommandInfo>>, int32>> Commands;
		TArray<TPair<TArray<TSharedPtr<FUICommandInfo>>, int32>> Commands_NTM;
		int32 SectionsToShow = 4;

		void RegisterControlGroup(TArray<TSharedPtr<FUICommandInfo>>& InCommands, int32 numToShowWhenCollapsed = TNumericLimits<int32>::Max())
		{
			Commands.Add(TPair<TArray<TSharedPtr<FUICommandInfo>>, int32>(InCommands, numToShowWhenCollapsed));
		}

		void RegisterControlGroup_NTM(TArray<TSharedPtr<FUICommandInfo>>& InCommands, int32 numToShowWhenCollapsed = TNumericLimits<int32>::Max())
		{
			Commands_NTM.Add(TPair<TArray<TSharedPtr<FUICommandInfo>>, int32>(InCommands, numToShowWhenCollapsed));
		}
	};

	void InitCommandList()
	{
		VplUICommands::Register();
		CommandList = MakeShared<FUICommandList>();

		CommandList->MapAction(VplUICommands::Get().Command_ShiftMoveUp, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Up, true));
		CommandList->MapAction(VplUICommands::Get().Command_ShiftMoveDown, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Down, true));
		CommandList->MapAction(VplUICommands::Get().Command_ShiftMoveLeft, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Left, true));
		CommandList->MapAction(VplUICommands::Get().Command_ShiftMoveRight, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Right, true));
		CommandList->MapAction(VplUICommands::Get().Command_MoveUp, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Up));
		CommandList->MapAction(VplUICommands::Get().Command_MoveDown, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Down));
		CommandList->MapAction(VplUICommands::Get().Command_MoveLeft, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Left));
		CommandList->MapAction(VplUICommands::Get().Command_MoveRight, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::Right));
		CommandList->MapAction(VplUICommands::Get().Command_Home, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::StartOfLine));
		CommandList->MapAction(VplUICommands::Get().Command_End, FExecuteAction::CreateSP(this, &SVplWidget::MoveCursor, ECursorMoveDirection::EndOfLine));
		CommandList->MapAction(VplUICommands::Get().Command_Cut, FExecuteAction::CreateSP(this, &SVplWidget::Cut));
		CommandList->MapAction(VplUICommands::Get().Command_Copy, FExecuteAction::CreateSP(this, &SVplWidget::Copy));
		CommandList->MapAction(VplUICommands::Get().Command_Paste, FExecuteAction::CreateSP(this, &SVplWidget::Paste));
		CommandList->MapAction(VplUICommands::Get().Command_Delete, FExecuteAction::CreateSP(this, &SVplWidget::DeleteWrapper));
		CommandList->MapAction(VplUICommands::Get().Command_Select, FExecuteAction::CreateSP(this, &SVplWidget::Select, false));
		CommandList->MapAction(VplUICommands::Get().Command_Edit, FExecuteAction::CreateSP(this, &SVplWidget::Select, true));
		CommandList->MapAction(VplUICommands::Get().Command_Undo, FExecuteAction::CreateSP(this, &SVplWidget::Undo));
		CommandList->MapAction(VplUICommands::Get().Command_Redo, FExecuteAction::CreateSP(this, &SVplWidget::Redo));
		CommandList->MapAction(VplUICommands::Get().Command_Find, FExecuteAction::CreateSP(this, &SVplWidget::ToggleFindInFile));
		CommandList->MapAction(VplUICommands::Get().Command_WrapAssign, FExecuteAction::CreateSP(this, &SVplWidget::WrapInAssignmentCallback));
		CommandList->MapAction(VplUICommands::Get().Command_MakePointer, FExecuteAction::CreateSP(this, &SVplWidget::MakePointerCallback));
		CommandList->MapAction(VplUICommands::Get().Command_MakeOptional, FExecuteAction::CreateSP(this, &SVplWidget::MakeOptionalCallback));
		CommandList->MapAction(VplUICommands::Get().Command_MakeInverse, FExecuteAction::CreateSP(this, &SVplWidget::MakeInverseCallback));
		CommandList->MapAction(VplUICommands::Get().Command_ToggleComment, FExecuteAction::CreateSP(this, &SVplWidget::ToggleCommentCallback));
		CommandList->MapAction(VplUICommands::Get().Command_ToggleNewlineAfter, FExecuteAction::CreateSP(this, &SVplWidget::ToggleNewlineAfterCallback));
		CommandList->MapAction(VplUICommands::Get().Command_ActivateInlineEditing, FExecuteAction::CreateSP(this, &SVplWidget::ActivateInlineEditingCallback));
		CommandList->MapAction(VplUICommands::Get().Command_AutoFormatSelection, FExecuteAction::CreateSP(this, &SVplWidget::AutoFormatSelectionCallback));
		CommandList->MapAction(VplUICommands::Get().Command_FindFile, FExecuteAction::CreateSP(this, &SVplWidget::UnimplementedFunction));
		CommandList->MapAction(VplUICommands::Get().Command_GoToDefinition, FExecuteAction::CreateSP(this, &SVplWidget::GoToDefinition));
		CommandList->MapAction(VplUICommands::Get().Command_ToggleMenu, FExecuteAction::CreateSP(this, &SVplWidget::ToggleActionMenu));
		CommandList->MapAction(VplUICommands::Get().Command_ZoomIn, FExecuteAction::CreateSP(this, &SVplWidget::ZoomInCallback));
		CommandList->MapAction(VplUICommands::Get().Command_ZoomOut, FExecuteAction::CreateSP(this, &SVplWidget::ZoomOutCallback));
		CommandList->MapAction(VplUICommands::Get().Command_ToggleLineNumbers, FExecuteAction::CreateSP(this, &SVplWidget::ToggleLineNumbersCallback));
		CommandList->MapAction(VplUICommands::Get().Command_ToggleCodeOverview, FExecuteAction::CreateSP(this, &SVplWidget::ToggleCodeOverviewCallback));
		CommandList->MapAction(VplUICommands::Get().Command_AddOrSelectAttributeNode, FExecuteAction::CreateSP(this, &SVplWidget::AddOrSelectAttributeNode), FCanExecuteAction::CreateSP(this, &SVplWidget::CanAddOrSelectAttributeNode));
		CommandList->MapAction(VplUICommands::Get().Command_SaveFile, FExecuteAction::CreateSP(this, &SVplWidget::SaveFile));
		CommandList->MapAction(VplUICommands::Get().Command_LoadFile, FExecuteAction::CreateSP(this, &SVplWidget::LoadFile));
	}

	void InitActionMenu(bool bExpanded = false)
	{
		if (bIsTileMenu || !bEnableActionMenu)
		{
			return;
		}

		const VplUICommands& UICommands = VplUICommands::Get();

		const FVplThemeManager::FTileTripple& ActionMenuColors = FVplThemeManager::Get()->GetColor(FVplThemeManager::EIdeElement::ActionMenu);
		const FLinearColor& TextColor = ActionMenuColors.Foreground;
		const FLinearColor& BackgroundColor = ActionMenuColors.Background;

		const float WidthButtomColumn = 90.0f;

		const auto& ActionMenu_VBox = SNew(SVerticalBox);
		const auto& MoveKeys = SNew(SVerticalBox);
		const auto& MoveKeyTop = SNew(SHorizontalBox);
		const auto& MoveKeyBottom = SNew(SHorizontalBox);
		if (UICommands.Commands.Num() > 0)
		{
			for (int32 idx = 0; idx < 4; idx++)
			{
				TSharedPtr<FUICommandInfo> CurrCommand = UICommands.Commands[0].Key[idx];
				TSharedRef<const FInputChord> Chord = CurrCommand->GetFirstValidChord();
				FText Key = Chord->GetKeyText();
				MoveKeyTop->AddSlot().AutoWidth().Padding(FMargin(1.0f))[MakeButton(Key, BackgroundColor, TextColor)];
			}

			MoveKeyBottom->AddSlot().Padding(FMargin(1.0f)).AutoWidth()[MakeButton(VplStyle().Arrow_L, BackgroundColor, TextColor)];
			MoveKeyBottom->AddSlot().Padding(FMargin(1.0f)).AutoWidth()[MakeButton(VplStyle().Arrow_U, BackgroundColor, TextColor)];
			MoveKeyBottom->AddSlot().Padding(FMargin(1.0f)).AutoWidth()[MakeButton(VplStyle().Arrow_D, BackgroundColor, TextColor)];
			MoveKeyBottom->AddSlot().Padding(FMargin(1.0f)).AutoWidth()[MakeButton(VplStyle().Arrow_R, BackgroundColor, TextColor)];

			MoveKeys->AddSlot()[MoveKeyTop].HAlign(HAlign_Center);
			MoveKeys->AddSlot().AutoHeight().VAlign(VAlign_Center).HAlign(HAlign_Center)[SNew(STextBlock).Text(LOCTEXT("or", "or")).ColorAndOpacity(TextColor).TextStyle(&VplStyle().BoldTextBlock)];
			MoveKeys->AddSlot()[MoveKeyBottom].HAlign(HAlign_Center);
		}

		ActionMenu_VBox->InsertSlot(0).AutoHeight().Padding(FMargin(2.0f))[SNew(SOverlay) + SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)[SNew(SImage).Image(VplStyle().ActionBox).ColorAndOpacity(BackgroundColor)] +
																		   SOverlay::Slot().Padding(FMargin(2.0f))[SNew(SHorizontalBox) +
																												   SHorizontalBox::Slot()
																													   .Padding(FMargin(4.0f, 4.0f))
																													   .AutoWidth()[
																														   // SNew(SBox).WidthOverride(WidthButtomColumn).HAlign(HAlign_Left)
																														   //[
																														   MoveKeys
																														   //]
		] + SHorizontalBox::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center).Padding(FMargin(20.0f, 0.0f))[SNew(STextBlock).Text(LOCTEXT("Move Cursor", "Move Cursor")).ColorAndOpacity(TextColor).TextStyle(&VplStyle().BoldTextBlock)]]];

		const TArray<TPair<TArray<TSharedPtr<FUICommandInfo>>, int32>>& Commands = CursorControlPolicy->IsInterLineNavable() ? UICommands.Commands : UICommands.Commands_NTM;

		int32 SectionsShown = 0;
		for (const auto& CurrCommandPair : Commands)
		{
			if (SectionsShown < UICommands.SectionsToShow || bExpanded)
			{
				const TArray<TSharedPtr<FUICommandInfo>>& CurrCommandList = CurrCommandPair.Key;
				int32 NumActionsToShow = CurrCommandPair.Value;

				if (CurrCommandList != Commands[0].Key)
				{
					const auto& ActionSubList_VBox = SNew(SVerticalBox);
					int32 ActionsShown = 0;

					for (auto CurrCommand : CurrCommandList)
					{
						if (ActionsShown < NumActionsToShow || bExpanded)
						{
							if (CurrCommand.IsValid())
							{
								FText Label = CurrCommand->GetInputText();
								const FInputChord& Chord = CurrCommand->GetDefaultChord(EMultipleKeyBindingIndex(0));
								FText Key = Chord.GetKeyText();

								auto Keys_HBox = SNew(SHorizontalBox);
								if (Chord.HasAnyModifierKeys())
								{
									if (Chord.NeedsControl())
									{
										Keys_HBox->AddSlot().AutoWidth()[MakeButton(LOCTEXT("Ctrl", "Ctrl"), BackgroundColor, TextColor)];
									}

									if (Chord.NeedsShift())
									{
										Keys_HBox->AddSlot().AutoWidth()[MakeButton(LOCTEXT("Shift", "Shift"), BackgroundColor, TextColor)];
									}

									Keys_HBox->AddSlot().VAlign(VAlign_Center).HAlign(HAlign_Center).Padding(FMargin(2.0f, 0.0f))[SNew(STextBlock).Text(FText(LOCTEXT("+", "+"))).ColorAndOpacity(TextColor).TextStyle(&VplStyle().BoldTextBlock)];
								}
								Keys_HBox->AddSlot().AutoWidth().VAlign(VAlign_Center)[MakeButton(Key, BackgroundColor, TextColor)];

								ActionSubList_VBox->AddSlot().AutoHeight().VAlign(
									VAlign_Center)[SNew(SHorizontalBox)

												   + SHorizontalBox::Slot()[SNew(SHorizontalBox) + SHorizontalBox::Slot()
																									   .Padding(FMargin(5.0f, 5.0f))
																									   .AutoWidth()	   //.FillWidth(0.0f)
																										   [
																											   // SNew(SBox).WidthOverride(WidthButtomColumn).HAlign(HAlign_Left)
																											   //[
																											   Keys_HBox
																											   //]
								]] +
												   SHorizontalBox::Slot()
													   .HAlign(HAlign_Right)
													   .VAlign(VAlign_Center)
													   .Padding(FMargin(20.0f, 0.0f))
													   .AutoWidth()[SNew(STextBlock).Text(CurrCommand->GetDescription()).ColorAndOpacity(TextColor).TextStyle(&VplStyle().BoldTextBlock).WrapTextAt(200.0f)]];
							}
						}
						ActionsShown++;
					}

					ActionMenu_VBox->AddSlot().AutoHeight()[SNew(SOverlay) + SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill).Padding(FMargin(2.0f))[SNew(SImage).Image(VplStyle().ActionBox).ColorAndOpacity(BackgroundColor)] +
															SOverlay::Slot().Padding(FMargin(3.0f))[ActionSubList_VBox]];
				}
			}
			SectionsShown++;
		}

		if (CursorControlPolicy->IsInterLineNavable())
		{
			auto DotAnimL = [&]()
			{
				float DotAnimTVal = BounceCurve(HoldToExpandActionMenuAnimPercent, EInterpFunction::v_0_1_2_3);
				return FSlateRenderTransform(FVector2D(-90.0f * DotAnimTVal, 0.0f));
			};
			auto DotAnimR = [&]()
			{
				float DotAnimTVal = BounceCurve(HoldToExpandActionMenuAnimPercent, EInterpFunction::v_0_1_2_3);
				return FSlateRenderTransform(FVector2D(90.0f * DotAnimTVal, 0.0f));
			};

			ActionMenu_VBox->AddSlot().AutoHeight().HAlign(
				HAlign_Center)[SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth().Padding(FMargin(1.0f)).HAlign(HAlign_Right)[SNew(SImage).Image(VplStyle().SmallDot).ColorAndOpacity(TextColor).RenderTransform_Lambda(DotAnimL)] +
							   SHorizontalBox::Slot().AutoWidth().Padding(FMargin(1.0f)).HAlign(HAlign_Center)[SNew(SImage).Image(VplStyle().SmallDot).ColorAndOpacity(TextColor)] +
							   SHorizontalBox::Slot().AutoWidth().Padding(FMargin(1.0f)).HAlign(HAlign_Left)[SNew(SImage).Image(VplStyle().SmallDot).ColorAndOpacity(TextColor).RenderTransform_Lambda(DotAnimR)]];

			// Hit ctrl for more
			ActionMenu_VBox->AddSlot().AutoHeight().Padding(FMargin(
				3.0f))[SNew(SOverlay) + SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)[SNew(SImage).Image(VplStyle().CodeBlock_Background_Rounded_B).ColorAndOpacity(TextColor)] +
					   SOverlay::Slot()
						   .Padding(FMargin(0.0f))
						   .HAlign(HAlign_Center)	 //.HAlign(HAlign_Fill).VAlign(VAlign_Fill)
							   [SNew(SHorizontalBox) +
								   SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).HAlign(HAlign_Right)[SNew(STextBlock).Text(LOCTEXT("Hold", "Hold")).ColorAndOpacity(BackgroundColor).TextStyle(&VplStyle().BoldTextBlock_Small)] +
								   SHorizontalBox::Slot().AutoWidth().Padding(FMargin(5.0f, 0.0f)).VAlign(VAlign_Center).HAlign(HAlign_Center)[MakeButton(LOCTEXT("Ctrl", "Ctrl"), TextColor, BackgroundColor)] +
								   SHorizontalBox::Slot()
									   .AutoWidth()
									   .VAlign(VAlign_Center)
									   .HAlign(
										   HAlign_Left)[SNew(STextBlock).Text(bExpanded ? LOCTEXT("to show less", "to show less") : LOCTEXT("to show more", "to show more")).ColorAndOpacity(BackgroundColor).TextStyle(&VplStyle().BoldTextBlock_Small)]]];
		}

		// Create textbox for inline editing
		if (CursorControlPolicy->IsInterLineNavable())
		{
			SAssignNew(EditableTextBox, SEditableTextBox).Padding(FMargin(5.f, 3.f, 5.f, 3.f)).OnTextCommitted(this, &SVplWidget::OnInlineTextChanged).ClearKeyboardFocusOnCommit(false);
		}

		// Ideally both the Editable text and the action menu can exist at the same time, this will need to be addressed in: SOL-2563
		if (CursorControlPolicy->IsInterLineNavable() && bEnableInlineEditing)
		{
			ActionMenu = EditableTextBox.ToSharedRef();
		}
		else
		{
			ActionMenu = ActionMenu_VBox;
		}

		ChildSlot.AttachWidget(ActionMenu.ToSharedRef());
	}

private:
	void OnStructureChanged(const CStructureChangedEvent& e, bool bShouldAnimate)
	{
		LastAnimatedTileHover.Reset();

		const bool bIsSnapshot = e.Action() == CStructureChangedEvent::EAction::Snapshot;
		if (e.Action() == CStructureChangedEvent::EAction::Add || bIsSnapshot)
		{
			if (bIsSnapshot)
			{
				// MoveCursor(ECursorMoveDirection::Up);
				FVplCursorLocation UninitLoc;
				CursorLoc = UninitLoc;
				RebuildViewAndUpdateCursor(Program);
			}
			else
			{
				RebuildViewAndUpdateCursor(Program);
			}

			// Flash and scale in anim
			const Vst::TNodePtr<FVstNode> Node = GetNodeFromPath(Model->GetProgramSnippet().GetVst(), e.PathToNode());
			if (Node.IsValid() && Node->GetElementType() != EVstNodeType::Snippet)
			{
				FTileRange* Range = Program.VstToTile.Find(Node.AsRef());
				if (Range)
				{
					if (ensureAlwaysMsgf(Range != nullptr, TEXT("We never generated a tile for this node; this is probably a bug")))
					{
						FVplAnimation Anim = FVplAnimation(bShouldAnimate ? .25 : 0.0f, *Range, &Program)
												 .RenderScaleStart(FVector2D::ZeroVector)
												 .LayoutScaleStart(FVector2D::ZeroVector)
												 //.bHeatUp(true)
												 .OverrideColor(FLinearColor::Black)
												 .LayoutInterpOverride(EInterpFunction::BasicLinear)
												 .RenderInterpOverride(EInterpFunction::BasicLinear)
												 .bFadeText(true)
												 .bFadeTile(true)
												 .bRequestAutocompleteRefreshOnComplete(true);
						PlayAnim(MakeShared<FVplAnimation>(Anim));
					}
				}
			}
		}
		else if (e.Action() == CStructureChangedEvent::EAction::Remove)
		{
			const Vst::TNodePtr<FVstNode> Node = GetNodeFromPath(Model->GetProgramSnippet().GetVst(), e.PathToNode());

			{
				// this will be used when the deletion animation concludes
				CSnippetView* Snippet = FindMutableSnippetViewForVst(Node.AsRef());
				if (Snippet)
				{
					XOffsetOfLastMovement = DerivePinPosition_SnippetSpace(*Snippet, CursorLoc).X;
				}
			}

			// Flash and scale out anim
			if (Node)
			{
				FTileRange* Range = Program.VstToTile.Find(Node.AsRef());
				if (Range)
				{
					if (ensureAlwaysMsgf(Range != nullptr, TEXT("We never generated a tile for this node; this is probably a bug")))
					{
						FVplAnimation Anim = FVplAnimation(bShouldAnimate ? .20f : 0.0f, *Range, &Program)
												 .RenderScaleStart(FVector2D(0.0f, 0.0f))
												 .LayoutScaleStart(FVector2D(0.0f, 0.0f))
												 .bReverse(true)
												 //.bHeatUp(true)
												 .OverrideColor(FLinearColor::Gray)
												 .bFadeText(true)
												 .bRebuildViewOnComplete(true)
												 .bRequestAutocompleteRefreshOnComplete(true)
												 .RenderInterpOverride(EInterpFunction::BasicLinear)
												 .LayoutInterpOverride(EInterpFunction::BasicLinear)
												 .InterpFunction(EInterpFunction::BasicLinear);
						PlayAnim(MakeShared<FVplAnimation>(Anim));
					}
				}
			}
		}
	}

	// TODO: (YiLiangSiew) This might probably be ripe for deprecation as well.
	void OnPropertyChanged()
	{
		RebuildViewAndUpdateCursor(Program);
	}

	void RestoreCursorToLocus(const SLocus& InLocus, const Verse::Vst::TNodeRef<Verse::Vst::Snippet> VstSnippet)
	{
		// NOTE: (YiLiangSiew) Walk the VST snippet root and find the closest VST node that matches the
		// beginning row/column of the locus requested. Then move the VPL cursor to that node.
		// TODO: (YiLiangSiew) In the future, when cursor ranges are supported, this should just restore to the
		// cursor range.
		uLang::TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> Stack;
		Stack.Push(VstSnippet);
		Verse::Vst::TNodePtr<Verse::Vst::Node> VstNodeToRestoreCursorTo = nullptr;
		Verse::Vst::TNodePtr<Verse::Vst::Node> LastVstNodeSeen = nullptr;
		// NOTE: (YiLiangSiew) This assumes the VST children nodes are in ordered locus positions, which there is
		// no contract that they will be always. To do this reliably, a sort should be performed.
		while (!Stack.IsEmpty())
		{
			// TODO: (YiLiangSiew) This is not a Verse::Vst::TNodeRef<Verse::Vst::Node>& because only pvsstudio complains that
			// later usage in the `CurChildVstNode` reference becomes invalid when the temp. object returned by `Pop()`
			// gets destroyed...but how? For now, we'll make this a normal shared reference copy to make the static analyzer happy.
			// This only shows up in pvsstudio, not clang or msvc static analysis.
			const Verse::Vst::TNodeRef<Verse::Vst::Node> CurVstNode = Stack.Pop();
			if (!CurVstNode->IsA<Verse::Vst::Snippet>())
			{
				VstNodeToRestoreCursorTo = CurVstNode;
				const SLocus& CurVstNodeLocus = CurVstNode->Whence();
				if (CurVstNodeLocus == InLocus)
				{
					break;
				}
				const uint32_t CurVstNodeLocusBeginRow = CurVstNodeLocus.BeginRow();
				const uint32_t CurVstNodeLocusBeginColumn = CurVstNodeLocus.BeginColumn();
				const uint32_t InLocusBeginRow = InLocus.BeginRow();
				const uint32_t InLocusBeginColumn = InLocus.BeginColumn();
				if ((CurVstNodeLocusBeginRow == InLocusBeginRow && CurVstNodeLocusBeginColumn >= InLocusBeginColumn) || (CurVstNodeLocus.BeginRow() > InLocus.BeginRow()))
				{
					// TODO: (YiLiangSiew) Should compare both locii and decide which is "closer" based on actual
					// text range. For now, we favour the previous node seen rather than the next one.
					if (LastVstNodeSeen != nullptr)
					{
						VstNodeToRestoreCursorTo = LastVstNodeSeen;
					}
					break;
				}
				LastVstNodeSeen = CurVstNode;
			}
			for (int i = CurVstNode->GetChildCount() - 1; i >= 0; --i)
			{
				const Verse::Vst::TNodeRef<Verse::Vst::Node> CurChildVstNode = CurVstNode->GetChild(i);
				Stack.Add(CurChildVstNode);
			}
		}
		// NOTE: (YiLiangSiew) If we cannot find a valid VST node to navigate to, navigate to the top of the file.
		if (!VstNodeToRestoreCursorTo.IsValid())
		{
			// TODO: (YiLiangSiew) Need a "move to top of file" function even if the file has no lines.
			this->RequestNav(0);
			this->OnError_CursorFeedback();
			return;
		}
		const bool bCursorMoved = this->MoveCursor(VstNodeToRestoreCursorTo.AsRef(), false);
		check(bCursorMoved == true);
		return;
	}

	/// Updates all the caches so that the new snippet will be used to draw the tiles for the current view.
	void UpdateViewWithVstSnippet(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& NewVstSnippet)
	{
		this->TextToTile_Model.SetVst(NewVstSnippet);
		// TODO: (YiLiangSiew) Ok, if this is for the NTM only...doesn't the NTM already have its own TextToTile_Model
		// to use for displaying the text you type as tiles?
		this->TextToTile_Preview.SnippetModelPtr = &this->TextToTile_Model;
		this->Program.SnippetModelPtr = &this->TextToTile_Model;
		this->Model->SetProgramSnippet(NewVstSnippet);
		this->Model->GetDataSource()->SetVst(NewVstSnippet);
	}

	// NOTE: (YiLiangSiew) This is the "new" rebuild view paradigm.
	void RebuildView(const float DPIScale, CSnippetView& SnippetView, const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram)
	{
		// TODO: (YiLiangSiew) The theme manager should not cache the semantic program in this fashion, but for now it requires
		// it for draw, so we update it as needed. Ultimately it should just rely on the model itself.
		FVplThemeManager::Get()->SetSemanticProgram(SemanticProgram);
		SnippetView.RebuildView(DPIScale, SemanticProgram);
	}

	// TODO: (YiLiangSiew) This should just be combined with `RebuildView` above and not need retrieving the completions.
	void RebuildNTMView(const float DPIScale, CSnippetView& SnippetView, const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram)
	{
		const uLang::TArray<uLang::VerseAssist::SCompletionItem>& Completions = static_cast<const FVplTileMenuSource&>(this->Model->GetDataSource().Get()).GetCompletions();
		SnippetView.RebuildNTMView(LastDPIScale, Completions, SemanticProgram);
	}

	// TODO: (YiLiangSiew) This should ideally not be required. The various IDE views right now should just update themselves
	// based on the data in the CVplModel being updated without us having to broadcast the callback directly.
	void UpdateIdeViews(const TSharedRef<CVplModel>& VplModel, const uLang::TSPtr<uLang::CDiagnostics> Diagnostics)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SVplWidget::UpdateIdeViews);

		if (VplModel->OnRequestRefresh().IsBound())
		{
			// NOTE: (YiLiangSiew) `SVersaTilesIde::RefreshCurrentTabDelegate` is bound to this callback when the tab is first created.
			VplModel->OnRequestRefresh().Broadcast();

			//(jcotton) Update the ErrorList Widget with the new diagnostics
			if (GetErrorWidget().IsValid() && Diagnostics.IsValid())
			{
				GetErrorWidget()->SetDiagnostics(Diagnostics.AsRef());
			}
		}
	}

	uLang::SBuildResults SemanticallyAnalyzeVstProjectAndReplaceDataSource(TSharedRef<ISolIdeDataSource>& DataSource, const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& NewVstSnippet, const CUTF8StringView& NewSourceText,
		const uLang::TSRef<uLang::CSourceProject>& SourceProject, Verse::Vst::TNodeRef<Verse::Vst::Snippet>& OutVstSnippet, uLang::TSRef<uLang::CSemanticProgram>& OutSemanticProgram, uLang::TSRef<uLang::CProgramBuildManager>& OutBuildManager, uLang::TSPtr<uLang::CDiagnostics>& OutDiagnostics)
	{
		// TODO: (YiLiangSiew) We might use this in the very near future, so don't delete it just yet!
		/*
		 * I have text. This text has been edited. It may/may not have come from a source file on disk.
		 I need to make a new snippet out of this text with VST and AST info.
		 I need to call BuildProject with a CSourceProject that has my text.
		 CSourceProject has CSourcePackage -> CSourceModule -> ISourceSnippet
		 I need to replace the text of the right ISourceSnippet with my text.
		 Call BuildProject for only the parsing and semantic analysis steps, using injections to skip the latter steps.
		 Get the Vst::Project and CSemanticProgram that BuildProject gives me.
		 Find the right Vst::Snippet from that Vst::Project, replace it in the VV view.
		 Replace the VerseAssist CSemanticProgram with the new one.
		 */
		// TODO: (YiLiangSiew) This is a HACK, but we make a copy so that BuildProject doesn't crash when it deallocates the one
		// in the build manager.
		const uLang::SBuildManagerParams BuildManagerParams = {};
		uLang::TSRef<uLang::CProgramBuildManager> NewBuildManager = uLang::TSRef<uLang::CProgramBuildManager>::New(BuildManagerParams);
		const CUTF8String DataSourceFilePath = DataSource->GetPath();
		CUTF8String DataSourceFilePathCopyForSourceSnippet(DataSourceFilePath);
		CUTF8String NewSourceTextCopyForSourceSnippet(NewSourceText);
		uLang::CSourceDataSnippet SourceSnippet(Move(DataSourceFilePathCopyForSourceSnippet), Move(NewSourceTextCopyForSourceSnippet));
		// TODO: (YiLiangSiew) Need to update the snippet text in-place still in this path.
		uLang::TSRef<uLang::SVstInterceptInjection> VstCaptureInjection = uLang::TSRef<uLang::SVstInterceptInjection>::New();
		uLang::TSRef<uLang::SStopAfterSemanticAnalysisInjection> StopAfterSemanticAnalysisInjection = uLang::TSRef<uLang::SStopAfterSemanticAnalysisInjection>::New();
		uLang::SBuildContext BuildContext = {};
		// NOTE: (YiLiangSiew) We neither need a digest nor linking.
		BuildContext._Params._bGenerateDigests = false;
		BuildContext._Params._bGenerateCode = true;
		BuildContext._Params._LinkType = uLang::SBuildParams::ELinkParam::Default;
		BuildContext._AddedInjections._PreSemAnalysisInjections.Add(VstCaptureInjection);
		BuildContext._AddedInjections._PostSemAnalysisInjections.Add(StopAfterSemanticAnalysisInjection);
		// const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
		// TODO: (YiLiangSiew) I need to mutate the CSourceProject here.
		const uLang::SBuildResults BuildResults = NewBuildManager->BuildProject(*SourceProject.Get(), BuildContext);
		const Verse::Vst::TNodePtr<Verse::Vst::Project> CurrentVstProject = VstCaptureInjection->_VstProject;
		const Verse::Vst::Snippet* NewSemanticallyAnalyzedVstSnippet = CurrentVstProject->FindSnippetByFilePath(DataSourceFilePath);
		ensure(NewSemanticallyAnalyzedVstSnippet != nullptr);
		// NOTE: (YiLiangSiew) This is a dirty hack, but we need to do this to get a shared reference to the raw snippet.
		OutVstSnippet = const_cast<Verse::Vst::Snippet*>(NewSemanticallyAnalyzedVstSnippet)->GetSharedSelf().As<Verse::Vst::Snippet>();
		OutSemanticProgram = StopAfterSemanticAnalysisInjection->_SemanticProgram.AsRef();
		OutBuildManager = NewBuildManager;
		OutDiagnostics = BuildContext._Diagnostics;

		return BuildResults;
	}

	uLang::ECompilerResult SemanticallyAnalyzeVstProjectAndReplaceSnippet(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& NewVstSnippet, const Verse::Vst::TNodeRef<Verse::Vst::Project>& CurrentVstProject, uLang::TOptional<uLang::TSRef<uLang::CSemanticProgram>>& OutSemanticProgram,
		uLang::TSPtr<uLang::CProgramBuildManager>& OutBuildManager, uLang::TSPtr<uLang::CDiagnostics>& OutDiagnostics)
	{
		// NOTE: (YiLiangSiew) Ok, the problem here is that build manager deallocates its own VST project when it tries to
		// analyze it again. So we need to make a new build manager. This is a HACK.
		const uLang::SBuildManagerParams BuildManagerParams = {};
		uLang::TSRef<uLang::CProgramBuildManager> NewBuildManager = uLang::TSRef<uLang::CProgramBuildManager>::New(BuildManagerParams);
		// NOTE: (YiLiangSiew) Now that we have a new snippet, we must update the current project in-place and replace
		// the old snippet with our new one.
		// TODO: (YiLiangSiew) In the future this will have to be a GUID based replacement, not by file path,
		// since we want to be able to support non-file-backed buffers as well.
		const bool bSnippetReplaced = CurrentVstProject->ReplaceSnippet(NewVstSnippet->_Path, NewVstSnippet, nullptr);
		if (!bSnippetReplaced && !this->bIsTileMenu)
		{
			UE_LOGF(LogVisualVerse, Warning, "Unable to replace snippet %ls in existing VST project. Semantic analysis may not be accurate.", *FULangConversionUtils::ULangStrToFString(NewVstSnippet->_Path));
		}
		uLang::SBuildContext BuildContext = {};
		// NOTE: (YiLiangSiew) We neither need a digest nor linking.
		BuildContext._Params._bGenerateDigests = false;
		BuildContext._Params._bGenerateCode = true;
		BuildContext._Params._LinkType = uLang::SBuildParams::ELinkParam::Default;
		const uLang::ECompilerResult SemanticAnalysisResult = NewBuildManager->SemanticAnalyzeVst(OutSemanticProgram, CurrentVstProject, BuildContext);
		NewBuildManager->SetProjectVst(CurrentVstProject);
		OutBuildManager = NewBuildManager;
		OutDiagnostics = BuildContext._Diagnostics;

		return SemanticAnalysisResult;
	}

	uLang::ECompilerResult SemanticallyAnalyzeVstProjectWithTempSnippet(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& NewVstSnippet, const Verse::Vst::TNodeRef<Verse::Vst::Project>& CurrentVstProject, uLang::TOptional<uLang::TSRef<uLang::CSemanticProgram>>& OutSemanticProgram,
		uLang::TSPtr<uLang::CProgramBuildManager>& OutBuildManager, uLang::TSPtr<uLang::CDiagnostics>& OutDiagnostics)
	{
		// NOTE: (YiLiangSiew) Ok, the problem here is that build manager deallocates its own VST project when it tries to
		// analyze it again. So we need to make a new build manager. This is a HACK.
		const uLang::SBuildManagerParams BuildManagerParams = {};
		uLang::TSRef<uLang::CProgramBuildManager> NewBuildManager = uLang::TSRef<uLang::CProgramBuildManager>::New(BuildManagerParams);
		// NOTE: (YiLiangSiew) For the NTM, this cannot replace the snippet since it doesn't even exist. It would
		// need to be added manually, and after semantic analysis, be removed from the project as well.
		// For now, we add a temporary module and package containing our temporary snippet as well.
		static const CUTF8String TempModuleName = "NTMTemp";
		static const CUTF8String TempPackageName(TempModuleName);
		const Verse::Vst::TNodeRef<Verse::Vst::Module> NewTempModule = Verse::Vst::TNodeRef<Verse::Vst::Module>::New(TempModuleName);
		NewTempModule->AppendChild(NewVstSnippet);
		const Verse::Vst::TNodeRef<Verse::Vst::Package> NewTempPackage = Verse::Vst::TNodeRef<Verse::Vst::Package>::New(TempPackageName);
		NewTempPackage->AppendChild(NewTempModule);
		// NOTE: (YiLiangSiew) Our temp snippet technically should depend on everything that came before it,
		// so we append it to the end of the list of existing packages as well.
		CurrentVstProject->AppendChild(NewTempPackage);

		uLang::SBuildContext BuildContext = {};
		// NOTE: (YiLiangSiew) We neither need a digest nor linking.
		BuildContext._Params._bGenerateDigests = false;
		BuildContext._Params._bGenerateCode = true;
		BuildContext._Params._LinkType = uLang::SBuildParams::ELinkParam::Default;
		const uLang::ECompilerResult SemanticAnalysisResult = NewBuildManager->SemanticAnalyzeVst(OutSemanticProgram, CurrentVstProject, BuildContext);
		NewBuildManager->SetProjectVst(CurrentVstProject);
		OutBuildManager = NewBuildManager;
		OutDiagnostics = BuildContext._Diagnostics;

		// NOTE: (YiLiangSiew) Now remove the temp package we just added.
		const bool bPackageRemoved = CurrentVstProject->RemovePackagesWithName(TempPackageName);
		verify(bPackageRemoved == true);

		return SemanticAnalysisResult;
	}

	CUTF8String PreProcessFullSourceTextBeforeParse(const CUTF8StringView& SourceText, uLang::TSPtr<VplTextBufferDataOpaque> TextBufferData)
	{
		// TODO: (YiLiangSiew) If the text retrieved from the data source is blank (i.e. if someone loaded the
		// file in VV, then went and deleted everything from the file on-disk), we insert a placeholder automatically.
		// This isn't ideal, but otherwise we have no cursor position or initial tile to insert to. We should make a
		// cursor even for a VST snippet with no tiles.
		if (SourceText.IsEmpty())
		{
			static const CUTF8String TileStubSource = "stub{}";
			const CUTF8String NewSourceText = TileStubSource;
			return NewSourceText;
		}
		else
		{
			return SourceText;
		}
	}

	void OnModelTextBufferUpdated()
	{
		// NOTE: (YiLiangSiew) Attempt to get the current cursor locus so that it can be restored to later on.
		// The default behaviour here is to restore to the top of the snippet if no valid node can be found.
		SLocus OriginalCursorLocus = {0, 0, 0, 0};
		if (CursorLoc.Tile.IsValid())
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeToRestoreTo = this->CursorLoc.Tile->GetVstNode();
			if (VstNodeToRestoreTo.IsValid())
			{
				OriginalCursorLocus = VstNodeToRestoreTo->Whence();
			}
		}
		// NOTE: (YiLiangSiew) We got the new text from the model since the data source updated,
		// now we need to make sure it actually parses. If it doesn't, we roll back the update here.
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		ensure(VplModel.IsValid() == true);
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		ensure(TextBuffer.IsValid() == true);
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return;
		}
		// NOTE: (YiLiangSiew) Now restore the mouse cursor to the "best last known postiion".
		this->RestoreCursorToLocus(OriginalCursorLocus, NewVstSnippet);
	}

	void OnModelTextBufferUpdateFailure()
	{
		// TODO: (YiLiangSiew) Display an error message in the log window, or something!
		this->OnError_CursorFeedback();
	}

	void OnSnippetsChanged() override
	{
		// NOTE: (YiLiangSiew) If the data source has no text in it that generates any tiles, we "helpfully" insert
		// a stub in order to kickstart things along. In the future, we should do something less code-intrusive
		// and more user-facing, but this at least makes it so that every VPL widget starts with at least one selectable
		// tile without having to be prompted.
		if (!this->bIsTileMenu)
		{
			// TODO: (YiLiangSiew) This is highly inefficient. But ideally we should be rethinking UX of how to work
			// with an entirely blank file in general, rather than inserting a placeholder for the end-user and requiring an initial tile at all.
			const uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = this->GetModel()->GetTextBuffer();
			CUTF8String SourceText = GenerateTextBufferFullText(TextBuffer);
			uLang::TSRef<uLang::CProgramBuildManager> BuildManager = this->GetModel()->GetDataSource()->GetOwningEnvironment()->GetBuildManagerRef();
			Verse::Vst::TNodePtr<Verse::Vst::Snippet> NewVstSnippet;
			uLang::SBuildContext BuildContext = {};
			// NOTE: (YiLiangSiew) We neither need a digest nor linking.
			BuildContext._Params._bGenerateDigests = false;
			BuildContext._Params._bGenerateCode = true;
			BuildContext._Params._LinkType = uLang::SBuildParams::ELinkParam::Default;
			const uLang::ECompilerResult ParseResult = BuildManager->ParseSnippet(NewVstSnippet, CUTF8StringView(), SourceText, BuildContext);
			if (!uLang::IsCompileFailure(ParseResult) && NewVstSnippet && NewVstSnippet->IsEmpty())
			{
				const EVplTextBufferStatus WasAppended = DoTextBufferAppend(TextBuffer, "stub{}");
				verify(WasAppended == EVplTextBufferStatus::Success);
				SourceText = GenerateTextBufferFullText(TextBuffer);
				const uLang::ECompilerResult StubParseResult = BuildManager->ParseSnippet(NewVstSnippet, CUTF8StringView(), SourceText, BuildContext);
				verify(NewVstSnippet && !NewVstSnippet->IsEmpty());
				this->GetModel()->SetProgramSnippet(NewVstSnippet.AsRef());
			}
		}

		Program.SnippetModelPtr = &this->GetModel()->GetProgramSnippet();

		TWeakPtr<CVplModel> WeakModelPtr = Model;
		Program.SemanticInfoDelegate = CSnippetView::FSemanticInfoGetter::CreateLambda(
			[WeakModelPtr]() -> CSnippetView::FSemanticInfo
			{
				CSnippetView::FSemanticInfo SemanticInfo;

				if (WeakModelPtr.IsValid())
				{
					CVplModel* VplModelPtr = WeakModelPtr.Pin().Get();
					TSharedRef<IVplIde> Environment = VplModelPtr->GetDataSource()->GetOwningEnvironment();
					SemanticInfo.SemanticProgram = Environment->GetBuildManagerRef()->GetProgramContext()._Program;
				}
				return SemanticInfo;
			});
		Program.RebuildView(LastDPIScale);
	}

	const CSnippetView* FindSnippetViewForTile(const TSharedRef<FTile>& Tile) const
	{
		// Once SOL - 980 is complete this check can be removed
		if (Tile->GetVstNode()->AccessParent())
		{
			return SearchSnippetViewsForTile(Tile, TArray<const CSnippetView*>{&Program, &TextToTile_Preview});
		}
		else
		{
			return nullptr;
		}
	}

	CSnippetView* FindMutableSnippetViewForTile(const TSharedRef<FTile>& Tile)
	{
		if (Tile->GetVstNode()->AccessParent())
		{
			return SearchSnippetViewsForTile(Tile, TArray<CSnippetView*>{&Program, &TextToTile_Preview});
		}
		else
		{
			return nullptr;
		}
	}

	const CSnippetView* FindSnippetViewForVst(const Vst::TNodeRef<FVstNode>& InVst) const
	{
		if (InVst->AccessParent())
		{
			return SearchSnippetViewsForVst(InVst, TArray<const CSnippetView*>{&Program, &TextToTile_Preview});
		}
		else
		{
			return nullptr;
		}
	}

	CSnippetView* FindMutableSnippetViewForVst(const Vst::TNodeRef<FVstNode>& InVst)
	{
		if (InVst->AccessParent())
		{
			return SearchSnippetViewsForVst(InVst, TArray<CSnippetView*>{&Program, &TextToTile_Preview});
		}
		else
		{
			return nullptr;
		}
	}

	/** @returns true if we have a direct hit; false otherwise */
	static bool HitTestTile(const TArray<TSharedRef<FTile>>& Tiles, const FVector2D& RootTileSpaceCursorPos, TArray<int32>& OutPath)
	{
		//
		//   A Tile's Purview is the space where the tile or any of its children could exist.
		//   Just because we are in a Tile's Purview, does not mean that we hit the tile directly.
		//
		//         +-0---+  1   +-----+                           Location Classification:
		//     +---|  A  |------|  B 2|--+   +-----+                 0 - Q's Purview; no direct hit
		//   +-|   +-----+      +-----+  |---|     |-+               1 - Q's Purview; no direct hit
		//   | +-------------------------+ Q +-----+ |               2 - Direct hit on b's parent (group tile)
		//   +---------------------------------------+               A - Direct hit on the TextTile 'A'
		//                                                           B - Direct hit on the TextTile 'B'
		//

		const int32 NumTiles = Tiles.Num();
		for (int32 i = 0; i < NumTiles; i++)
		{
			const TSharedRef<FTile>& CurTile = Tiles[i];
			const FVector2D& Pos = CurTile->GetLocalPosition();
			const FVector2D& Size = CurTile->GetDesiredLayoutSize();

			// Tiles are arranged left to right. If the tile is to the right of the cursor,
			// then there is no chance to hit it.
			const bool bHitPossible = Pos.X < RootTileSpaceCursorPos.X;
			if (!bHitPossible)
			{
				// Early out!
				return false;
			}

			if (const bool bInTilePurview = bHitPossible && Pos.X + Size.X > RootTileSpaceCursorPos.X && Pos.Y + Size.Y > RootTileSpaceCursorPos.Y)
			{
				const bool bDirectHit = Pos.Y < RootTileSpaceCursorPos.Y;

				if (CurTile->IsGroup())
				{
					if (bDirectHit)
					{
						// We definitely hit this tile, so add it to the path.
						OutPath.Add(i);

						// We could still have a tile stacked on top of this one.
						HitTestTile(CurTile->AsGroup().Tiles, RootTileSpaceCursorPos, OutPath);

						// Caller needs to know about direct hits if they are a purview hit.
						return true;
					}
					else
					{
						// Pureview Hit; SPECULATIVELY add self to array.
						OutPath.Add(i);
						// Did we get a direct hit by traversing the hierarchy further?
						if (const bool bChildDirectHit = HitTestTile(CurTile->AsGroup().Tiles, RootTileSpaceCursorPos, OutPath))
						{
							return true;
						}
						else
						{
							// speculation failed; remove this tile from the stack
							OutPath.Pop();
						}
					}
				}
				else if (ensure(CurTile->IsText() || CurTile->IsScopeClose() || CurTile->IsInterline() || CurTile->IsImage()))
				{
					if (bDirectHit)
					{
						// Direct hit to a text tile; we have a valid path!
						OutPath.Add(i);
						return true;
					}
					else
					{
						return false;
					}
				}
			}
		}
		return false;
	}

	static FTileTraceResult PathToTraceResult(const CSnippetView& Snippet, const TArray<int32>& Path)
	{
		FTileTraceResult Result;

		const int32 PathLength = Path.Num();
		if (PathLength > 0)
		{
			const TArray<TSharedRef<FTile>>* Tiles;

			Result.Line = Snippet.Lines[Path[0]];
			Result.TraceSnippet = &Snippet;

			Tiles = &Snippet.Lines[Path[0]]->GetTiles();

			for (int i = 1; i < PathLength; ++i)
			{
				const int32 CurIndex = Path[i];
				const TSharedRef<FTile>& CurTile = (*Tiles)[CurIndex];
				if (!CurTile->IsCosmeticOnly())
				{
					Result.Tile = CurTile;

					if (CurTile->IsGroup())
					{
						Tiles = &CurTile->AsGroup().Tiles;
						Result.TileFragIndex = -1;
					}
					else if (ensure(CurTile->IsText() || CurTile->IsScopeClose() || CurTile->IsInterline() || CurTile->IsImage()))
					{
						Result.TileFragIndex = CurIndex;
					}
				}
				else if (CurTile->IsGroup())	//(jcotton) added to allow navigating to a tile that is nested ontop of a cosmetic tile
				{
					Tiles = &CurTile->AsGroup().Tiles;
					Result.TileFragIndex = -1;
				}
			}
		}

		return Result;
	}

	static FTileTraceResult HitTest(const TArray<const CSnippetView*>& Snippets, const FVector2D& FieldSpaceCursorPos)
	{
		for (const CSnippetView* Snippet : Snippets)
		{
			if (!Snippet || Snippet->Lines.Num() == 0)
			{
				continue;
			}

			const FVector2D& SnippetSpaceCursorPos = bShowLineNumbers ? FieldSpaceCursorPos - Snippet->GetBoardSpacePosition() - FVector2D(Snippet->GetLineNumbersPadding(), 0) - FVector2D(LeftGutterSymbolsWidth, 0)
																	  : FieldSpaceCursorPos - Snippet->GetBoardSpacePosition() - FVector2D(LeftGutterSymbolsWidth, 0);

			if (SnippetSpaceCursorPos.X >= 0 && SnippetSpaceCursorPos.Y >= 0 && SnippetSpaceCursorPos.X <= Snippet->DesiredSizeSu.X && SnippetSpaceCursorPos.Y < Snippet->DesiredSizeSu.Y)
			{
				TArray<int32> HitPath = HitTestLineAndTile(Snippet->Lines, SnippetSpaceCursorPos);
				return PathToTraceResult(*Snippet, HitPath);
			}
		}

		return FTileTraceResult();
	}

	static TArray<int32> HitTestLineAndTile(const TArray<TSharedRef<FTileLine>>& Lines, const FVector2D& SnippetLocalCursorPos)
	{
		const int32 HoveredLineIndex = FindLineAtOffset(Lines, SnippetLocalCursorPos.Y);

		TArray<int32> TilePath;
		if (HoveredLineIndex != INDEX_NONE)
		{
			TilePath.Add(HoveredLineIndex);

			if (Lines[HoveredLineIndex]->GetTiles().Num() > 0)
			{
				FVector2D RootTileLocalCursorPos = SnippetLocalCursorPos - Lines[HoveredLineIndex]->ComputeRootTileOffset_SnippetSpace();

				const TArray<TSharedRef<FTile>>& RootTiles = Lines[HoveredLineIndex]->GetTiles();
				if (const bool bNoHit = !HitTestTile(RootTiles, RootTileLocalCursorPos, TilePath))
				{
					TilePath.RemoveAt(1, TilePath.Num() - 1);
				}
			}
		}

		return TilePath;
	}

	virtual bool SupportsKeyboardFocus() const override
	{
		return true;
	}

	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		SetTargetScrollOffset(TargetScrollOffset + MouseEvent.GetWheelDelta() * FVector2D(0, -WheelScrollMultiplier), 15);

		return FReply::Handled();
	}

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (MouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton)
		{
			HistoryIdx = FMath::Max(HistoryIdx - 1, 0);
			MoveCursor(HistoryIdx, false);
			return FReply::Handled();
		}
		else if (MouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton2)
		{
			HistoryIdx = FMath::Min(HistoryIdx + 1, History.Num() - 1);
			MoveCursor(HistoryIdx, false);
			return FReply::Handled();
		}
		else if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			if (CursorControlPolicy.IsValid())
			{
				const CSnippetView* HoveredSnippet = HoveredLoc.TraceSnippet;
				CursorControlPolicy->HandleLeftMouseDownNav(*HoveredSnippet, CursorLoc, HoveredLoc);
				MoveCursor(ECursorMoveDirection::Refresh);
				return FReply::Handled();
			}

			return FReply::Unhandled();
		}
		else if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			if (CursorControlPolicy.IsValid())
			{
				const CSnippetView* HoveredSnippet = HoveredLoc.TraceSnippet;
				CursorControlPolicy->HandleLeftMouseDownNav(*HoveredSnippet, CursorLoc, HoveredLoc);
				MoveCursor(ECursorMoveDirection::Refresh);

				if (CursorLoc.InterlineSelection != FVplCursorLocation::EInterlineSelection::Interline)
				{
					FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), MakeContextMenu(), FSlateApplication::Get().GetCursorPos(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
				}

				return FReply::Handled();
			}

			return FReply::Unhandled();
		}
		else
		{
			return FReply::Unhandled();
		}
	}

	void RunVstCrawlerTests(const Verse::Vst::TNodeRef<Verse::Vst::Snippet> InSnippet, VstTraversalMode Mode)
	{
		VstTestCrawler(*this, InSnippet, Mode);
	}

	TSharedRef<SWidget> MakeContextMenu()
	{
		const bool bCloseAfterSelection = true;
		const bool bCloseSelfOnly = false;

		TSharedRef<IVplIde> Environment = Model->GetDataSource()->GetOwningEnvironment();
		uLang::TSRef<uLang::CSemanticProgram> SemanticProgram = Environment->GetBuildManagerRef()->GetProgramContext()._Program;

		FMenuBuilder MenuBuilder(bCloseAfterSelection, NULL, TSharedPtr<FExtender>(), bCloseSelfOnly, &FCoreStyle::Get());
		{
			MenuBuilder.AddMenuEntry(LOCTEXT("Cut", "Cut"), LOCTEXT("CutTooltip", "Copy and delete the current hovered selection."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::Cut)));
			MenuBuilder.AddMenuEntry(LOCTEXT("Copy", "Copy"), LOCTEXT("CopyTooltip", "Copy the current hovered selection."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::Copy)));
			MenuBuilder.AddMenuEntry(LOCTEXT("Paste", "Paste"), LOCTEXT("PasteTooltip", "Paste into the current hovered selection."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::Paste)));
			MenuBuilder.AddMenuEntry(LOCTEXT("Edit", "Edit"), LOCTEXT("EditTooltip", "Edit the current hovered selection."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::Select, true)));
			MenuBuilder.AddMenuEntry(LOCTEXT("AutoFormatSelection", "Auto-format selection"), LOCTEXT("AutoFormatSelectionTooltip", "Auto-format the code for the tile(s) selected."), FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::AutoFormatSelectionCallback)));
			MenuBuilder.AddMenuEntry(LOCTEXT("Search For...", "Search For..."), LOCTEXT("SearchTooltip", "Search this file for the current hovered selection."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::ToggleFindInFile)));
			MenuBuilder.AddMenuEntry(
				LOCTEXT("Go To Definition", "Go To Definition"), LOCTEXT("GoToDefinitionTooltip", "Search the project for the selected tiles definition."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::GoToDefinition)));
			MenuBuilder.AddMenuEntry(LOCTEXT("Add or Select Attributes", "Add or Select Attributes"), LOCTEXT("AddOrSelectAttributes", "Select attribute node or add one if one does not exist."), FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::AddOrSelectAttributeNode), FCanExecuteAction::CreateSP(this, &SVplWidget::CanAddOrSelectAttributeNode)));

			// TODO: (yiliang.siew) Deprecate usage of this for colouring.
			const VstNodeIdentity Identity = IdentifyVstNode(CursorLoc.Tile->GetVstNode(), *SemanticProgram.Get());

			//(jcotton) Temporary sub-menu for details, should ask UX about this
			MenuBuilder.AddSubMenu(LOCTEXT("RightClickSubActionsLabel", "Tile Details"), LOCTEXT("RightClickSubActionsTooltip", "Details about the tile such as Whence, Associated Nodes, etc."),
				FNewMenuDelegate::CreateLambda(
					[this, Identity](FMenuBuilder& InSubMenuBuilder)
					{
						InSubMenuBuilder.AddMenuEntry(FText::FromString(Verse::Vst::GetNodeTypeName(Identity.VstType)), LOCTEXT("VST Tooltip", "The VST node type of the selected tile."), FSlateIcon(),
							FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
						InSubMenuBuilder.AddMenuEntry(FText::FromString(FULangConversionUtils::ULangStrToFString(GetAstNodeTypeInfo(Identity.AstType)._CppClassName)), LOCTEXT("AST Tooltip", "The AST node type of the selected tile."), FSlateIcon(),
							FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
						InSubMenuBuilder.AddMenuEntry(FText::FromString(FULangConversionUtils::ULangStrToFString(TypeKindAsCString(Identity.AstTypeKind))), LOCTEXT("ETypeKind Tooltip", "The ETypeKind type of the selected tile."), FSlateIcon(),
							FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
						InSubMenuBuilder.AddMenuEntry(FText::FromString(FULangConversionUtils::ULangStrToFString(TypeKindAsCString(Identity.AstInnerTypeKind))),
							LOCTEXT("Inner ETypeKind Tooltip", "The Inner ETypeKind type of the selected tile (if it has one)."), FSlateIcon(), FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));

						// TODO: (jcotton) add this to VstNode.h... but why do CUTF8Strings lack utils for conversion from ints... or why are they hard to find?
						const SLocus& Whence = CursorLoc.Tile->GetVstNode()->Whence();
						FString WhenceText = "Whence: (R" + FString::FromInt(Whence.BeginRow()) + ",C" + FString::FromInt(Whence.BeginColumn()) + ")-(R" + FString::FromInt(Whence.EndRow()) + ",C" + FString::FromInt(Whence.EndColumn()) + ")";

						InSubMenuBuilder.AddMenuEntry(FText::FromString(WhenceText), LOCTEXT("Whence Tooltip", "The Whence (Start row/col and end row/col) of the selected tile."), FSlateIcon(),
							FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
					}));

			// TODO: (jcotton) Options which require debate as to their usefulness, moving to a sub menu for now
			MenuBuilder.AddSubMenu(LOCTEXT("RightClickSubActionsMoreLabel", "More Actions"), LOCTEXT("RightClickSubActionsMoreTooltip", "More availible actions that are less commonly used."),
				FNewMenuDelegate::CreateLambda(
					[this](FMenuBuilder& InSubMenuBuilder)
					{
						InSubMenuBuilder.AddMenuEntry(LOCTEXT("Wrap in Assignment", "Wrap in Assignment"), LOCTEXT("WrapAssign Tooltip", "Assign to this Identifier"), FSlateIcon(),
							FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::WrapInAssignment), FCanExecuteAction::CreateSP(this, &SVplWidget::CanWrapInAssignment)));
					}));

			// TODO: (jcotton) sub-menu to run VstTests, move to testing framework and remove at a later point
			MenuBuilder.AddSubMenu(LOCTEXT("RightClickSubTestsLabel", "Run Vst-Tests"), LOCTEXT("RightClickSubTestsTooltip", "Run tests in chosen traversal mode."),
				FNewMenuDelegate::CreateLambda(
					[this](FMenuBuilder& InSubMenuBuilder)
					{
						CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
						if (CursorSnippet)
						{
							if (bShowDebugAnimations)
							{
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("DisableAnimations", "Disable most animations."), LOCTEXT("DisableAnimationsTooltip", "Disable most animations to speed up testing of VST."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetAnimationsOn, false)));
							}
							else
							{
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("Re-EnableAnimations", "Re-enable animations."), LOCTEXT("Re-EnableAnimationsTooltip", "Re-enable disabled animations."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetAnimationsOn, true)));
							}
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("PostOrder", "Post-Order Testing"), LOCTEXT("PostOrderTooltip", "Run suite of tests on entire Vst tree of file snippet via post-order."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::RunVstCrawlerTests, CursorSnippet->GetVst(), VstTraversalMode::PostOrder)));
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("PreOrder", "Pre-Order Testing"), LOCTEXT("PreOrderTooltip", "Run suite of tests on entire Vst tree of file snippet via pre-order."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::RunVstCrawlerTests, CursorSnippet->GetVst(), VstTraversalMode::PreOrder)));
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("LevelOrder", "Level-Order Testing"), LOCTEXT("LevelOrderTooltip", "Run suite of tests on entire Vst tree of file snippet via level-order."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::RunVstCrawlerTests, CursorSnippet->GetVst(), VstTraversalMode::LevelOrder)));
						}
					}));
			MenuBuilder.EndSection();

			if (CVarEnableThemeManagerColorPicker->GetBool() == true)
			{
				// flag enabled sub-menus to allow color setting of tiles by UX designers
				bool bByAst = FVplThemeManager::Get()->GetActiveTheme()->AstTripples.Contains(Identity.AstType);
				bool bByEType = FVplThemeManager::Get()->GetActiveTheme()->ETypeKindTripples.Contains(Identity.AstTypeKind) || FVplThemeManager::Get()->GetActiveTheme()->ESubtypeKindTripples.Contains(Identity.AstInnerTypeKind);
				MenuBuilder.BeginSection(FName("Coloring By"), FText::FromString(bByEType ? FString("Coloring by ETypeKind") : bByAst ? FString("Coloring by Ast") : FString("Coloring by Vst")));
				MenuBuilder.AddSubMenu(LOCTEXT("RightClickSubMenuSetColorsVst", "Set Vst Coloring."), LOCTEXT("RightClickSubMenuSetColorsVstTooltip", "Set Vst Coloring."),
					FNewMenuDelegate::CreateLambda(
						[this, Identity](FMenuBuilder& InSubMenuBuilder)
						{
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBySingleValueVst", "Set By Single Value"), LOCTEXT("SetBySingleValueVstTooltip", "Set tile color by Single Value."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("All"), Identity, ColorPickerMode::Vst, false)));
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetForegrounVst", "Set Foreground"), LOCTEXT("SetForegroundVstTooltip", "Set tile foreground color for selected Node-Type."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Foreground"), Identity, ColorPickerMode::Vst, false)));
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBackgroundVst", "Set Background"), LOCTEXT("SetBackgroundVstTooltip", "Set tile Background color for selected Node-Type."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Background"), Identity, ColorPickerMode::Vst, false)));
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBorderVst", "Set Border"), LOCTEXT("SetBorderVstTooltip", "Set tile Border color for selected Node-Type."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Border"), Identity, ColorPickerMode::Vst, false)));
							InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetTextVst", "Set Text"), LOCTEXT("SetTextVstTooltip", "Set tile Text color for selected Node-Type."), FSlateIcon(),
								FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Text"), Identity, ColorPickerMode::Vst, false)));
						}));

				if (Identity.AstType != uLang::EAstNodeType::Error_)
				{
					MenuBuilder.AddSubMenu(LOCTEXT("RightClickSubMenuSetColorsAst", "Set Ast Coloring."), LOCTEXT("RightClickSubMenuSetColorsAstTooltip", "Set Ast Coloring."),
						FNewMenuDelegate::CreateLambda(
							[this, Identity, bByAst](FMenuBuilder& InSubMenuBuilder)
							{
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBySingleValueAst", "Set By Single Value"), LOCTEXT("SetBySingleValueAstTooltip", "Set tile color by Single Value."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("All"), Identity, ColorPickerMode::Ast, !bByAst)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetForegroundAst", "Set Foreground"), LOCTEXT("SetForegroundAstTooltip", "Set tile foreground color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Foreground"), Identity, ColorPickerMode::Ast, !bByAst)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBackgroundAst", "Set Background"), LOCTEXT("SetBackgroundAstTooltip", "Set tile Background color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Background"), Identity, ColorPickerMode::Ast, !bByAst)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBorderAst", "Set Border"), LOCTEXT("SetBorderAstTooltip", "Set tile Border color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Border"), Identity, ColorPickerMode::Ast, !bByAst)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetTextAst", "Set Text"), LOCTEXT("SetTextAstTooltip", "Set tile Text color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Text"), Identity, ColorPickerMode::Ast, !bByAst)));
								if (bByAst)
								{
									InSubMenuBuilder.AddMenuEntry(LOCTEXT("Remove Ast Coloring", "Remove Ast Coloring."), LOCTEXT("Remove Ast Coloring", "Remove Ast Coloring."), FSlateIcon(),
										FUIAction(FExecuteAction::CreateLambda(
											[this, Identity]
											{
												check(FVplThemeManager::Get() != nullptr);
												FVplThemeManager::Get()->RemoveAstColor(Identity);

												const SLocus OriginalCursorLocus(CursorLoc.Tile->GetVstNode()->Whence());
												this->RebuildView(LastDPIScale, Program, Model->GetDataSource()->GetOwningEnvironment()->GetBuildManagerRef()->GetProgramContext()._Program);
												this->RestoreCursorToLocus(OriginalCursorLocus, Model->GetDataSource()->GetVst());
											})));
								}
							}));
				}

				if (Identity.AstTypeKind != uLang::ETypeKind::Unknown)
				{
					MenuBuilder.AddSubMenu(LOCTEXT("RightClickSubMenuSetColorsETypeKind", "Set ETypeKind Coloring."), LOCTEXT("RightClickSubMenuSetColorsETypeKindTooltip", "Set ETypeKind Coloring."),
						FNewMenuDelegate::CreateLambda(
							[this, Identity, bByEType](FMenuBuilder& InSubMenuBuilder)
							{
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBySingleValueETypeKind", "Set By Single Value"), LOCTEXT("SetBySingleValueETypeKindTooltip", "Set tile color by Single Value."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("All"), Identity, ColorPickerMode::EType, !bByEType)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetForegroundETypeKind", "Set Foreground"), LOCTEXT("SetForegroundETypeKindTooltip", "Set tile foreground color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Foreground"), Identity, ColorPickerMode::EType, !bByEType)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBackgroundETypeKind", "Set Background"), LOCTEXT("SetBackgroundETypeKindTooltip", "Set tile Background color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Background"), Identity, ColorPickerMode::EType, !bByEType)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetBorderETypeKind", "Set Border"), LOCTEXT("SetBorderETypeKindTooltip", "Set tile Border color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Border"), Identity, ColorPickerMode::EType, !bByEType)));
								InSubMenuBuilder.AddMenuEntry(LOCTEXT("SetTextETypeKind", "Set Text"), LOCTEXT("SetTextETypeKindTooltip", "Set tile Text color for selected Node-Type."), FSlateIcon(),
									FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::OpenNodeColorPicker, CUTF8String("Text"), Identity, ColorPickerMode::EType, !bByEType)));
								if (bByEType)
								{
									InSubMenuBuilder.AddMenuEntry(LOCTEXT("Remove ETypeKind Coloring", "Remove ETypeKind Coloring."), LOCTEXT("Remove ETypeKind Coloring", "Remove ETypeKind Coloring."), FSlateIcon(),
										FUIAction(FExecuteAction::CreateLambda(
											[this, Identity]
											{
												check(FVplThemeManager::Get() != nullptr);
												FVplThemeManager::Get()->RemoveETypeKindColor(Identity);

												const SLocus OriginalCursorLocus(CursorLoc.Tile->GetVstNode()->Whence());
												this->RebuildView(LastDPIScale, Program, Model->GetDataSource()->GetOwningEnvironment()->GetBuildManagerRef()->GetProgramContext()._Program);
												this->RestoreCursorToLocus(OriginalCursorLocus, Model->GetDataSource()->GetVst());
											})));
								}
							}));
				}

				MenuBuilder.AddMenuEntry(LOCTEXT("SaveTheme", "Save Theme"), LOCTEXT("SaveThemeTooltip", "Save Theme."), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this, Identity] { FVplThemeManager::Get()->SaveTheme(); })));
				MenuBuilder.EndSection();
			}
		}

		return MenuBuilder.MakeWidget();
	}

	void OpenNodeColorPicker(CUTF8String Layer, VstNodeIdentity Identity, ColorPickerMode ColorMode, bool bRemoveColorOnCancel)
	{
		// TODO: (jcotton) make a single function for this kind of AST (Lowest to Highest abstractions) then VST definition get
		Vst::TNodeRef<FVstNode> FromNode = CursorLoc.Tile->GetVstNode();
		if (Identity.VstType == Verse::Vst::NodeType::Clause && FromNode->GetParent() && FromNode->GetParent()->IsA<Verse::Vst::FlowIf>())
		{
			Identity.VstType = Verse::Vst::NodeType::FlowIf;
		}

		FColorPickerArgs PickerArgs;
		const FVplThemeManager::FTileTripple OldTripple = FVplThemeManager::Get()->GetColorTripple(FromNode);
		PickerArgs.InitialColor = FVplThemeManager::Get()->GetColorTripple(FromNode).Foreground;
		if (Layer == "Background")
		{
			PickerArgs.InitialColor = FVplThemeManager::Get()->GetColorTripple(FromNode).Background;
		}
		else if (Layer == "Border")
		{
			PickerArgs.InitialColor = FVplThemeManager::Get()->GetColorTripple(FromNode).Border;
		}
		else if (Layer == "Text")
		{
			PickerArgs.InitialColor = FVplThemeManager::Get()->GetColorTripple(FromNode).Text;
		}
		PickerArgs.OnColorCommitted = FOnLinearColorValueChanged::CreateLambda(
			[this, Layer, OldTripple, Identity, ColorMode](FLinearColor Color)
			{
				FVplThemeManager* ThemeMgr = FVplThemeManager::Get();
				check(ThemeMgr != nullptr);
				FVplThemeManager::FTileTripple NewTripple;
				NewTripple.Foreground = OldTripple.Foreground;
				NewTripple.Background = OldTripple.Background;
				NewTripple.Border = OldTripple.Border;
				NewTripple.Text = OldTripple.Text;
				if (Layer == "All")
				{
					NewTripple = FVplThemeManager::Get()->MakeDarkTileTripple(Color.ToFColor(true));
				}
				else if (Layer == "Foreground")
				{
					NewTripple.Foreground = Color;
				}
				else if (Layer == "Background")
				{
					NewTripple.Background = Color;
				}
				else if (Layer == "Border")
				{
					NewTripple.Border = Color;
				}
				else if (Layer == "Text")
				{
					NewTripple.Text = Color;
				}

				if (ColorMode == ColorPickerMode::EType)
				{
					if (Identity.AstTypeKind == uLang::ETypeKind::Type)
					{
						ThemeMgr->SetColor(Identity.AstInnerTypeKind, NewTripple, true);
					}
					else
					{
						ThemeMgr->SetColor(Identity.AstTypeKind, NewTripple);
					}
				}
				else if (ColorMode == ColorPickerMode::Ast)
				{
					ThemeMgr->SetColor(Identity.AstType, NewTripple);
				}
				else
				{
					ThemeMgr->SetColor(Identity.VstType, NewTripple);
				}

				const SLocus OriginalCursorLocus(CursorLoc.Tile->GetVstNode()->Whence());
				this->RebuildView(LastDPIScale, Program, Model->GetDataSource()->GetOwningEnvironment()->GetBuildManagerRef()->GetProgramContext()._Program);
				this->RestoreCursorToLocus(OriginalCursorLocus, Model->GetDataSource()->GetVst());
			});
		PickerArgs.OnColorPickerCancelled = FOnColorPickerCancelled::CreateLambda(
			[this, OldTripple, Identity, ColorMode, bRemoveColorOnCancel](FLinearColor Color)
			{
				FVplThemeManager* ThemeMgr = FVplThemeManager::Get();
				check(ThemeMgr != nullptr);
				if (bRemoveColorOnCancel)
				{
					if (ColorMode == ColorPickerMode::EType)
					{
						ThemeMgr->RemoveETypeKindColor(Identity);
					}
					else if (ColorMode == ColorPickerMode::Ast)
					{
						ThemeMgr->RemoveAstColor(Identity);
					}
				}
				else
				{
					FVplThemeManager::FTileTripple NewTripple;
					NewTripple.Foreground = OldTripple.Foreground;
					NewTripple.Background = OldTripple.Background;
					NewTripple.Border = OldTripple.Border;
					NewTripple.Text = OldTripple.Text;

					if (ColorMode == ColorPickerMode::EType)
					{
						if (Identity.AstTypeKind == uLang::ETypeKind::Type)
						{
							ThemeMgr->SetColor(Identity.AstInnerTypeKind, NewTripple, true);
						}
						else
						{
							ThemeMgr->SetColor(Identity.AstTypeKind, NewTripple);
						}
					}
					else if (ColorMode == ColorPickerMode::Ast)
					{
						ThemeMgr->SetColor(Identity.AstType, NewTripple);
					}
					else
					{
						ThemeMgr->SetColor(Identity.VstType, NewTripple);
					}
				}

				const SLocus OriginalCursorLocus(CursorLoc.Tile->GetVstNode()->Whence());
				this->RebuildView(LastDPIScale, Program, Model->GetDataSource()->GetOwningEnvironment()->GetBuildManagerRef()->GetProgramContext()._Program);
				this->RestoreCursorToLocus(OriginalCursorLocus, Model->GetDataSource()->GetVst());
			});
		OpenColorPicker(PickerArgs);
	}

	bool CanAddOrSelectAttributeNode()
	{
		Verse::Vst::TNodeRef<Verse::Vst::Node> Node = CursorLoc.Tile->GetVstNode();
		return CursorLoc.Line->GetTiles()[0]->GetVstNode() == Node && (Node->GetAux() || Node->GetElementType() == EVstNodeType::Assignment || Node->GetElementType() == EVstNodeType::TypeSpec || Node->GetElementType() == EVstNodeType::Identifier);
	}

	void AddOrSelectAttributeNode()
	{
		if (CursorLoc.Tile)
		{
			if (CSnippetView* CursorSnippet = FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()))
			{
				Vst::TNodeRef<FVstNode> Node = CursorLoc.Tile->GetVstNode();
				if (Node->GetAux())
				{
					SearchForMatchingTile(Node->GetAux().AsRef(), true);
				}
				else
				{
					SPathToNode PathToAux;
					GeneratePathToNode(Node, CursorSnippet->GetVst(), PathToAux);
					PathToAux.AuxPath.Insert(-1, 0);
				}
			}
		}
	}

	FString GetTooltipForVstNode(const Vst::TNodeRef<Vst::Node>& VstNode, TWeakPtr<CVplModel>& WeakModelPtr)
	{
		CVplModel* VplModelPtr = WeakModelPtr.Pin().Get();
		TSharedRef<IVplIde> Environment = VplModelPtr->GetDataSource()->GetOwningEnvironment();
		uLang::VerseAssist::SDefinition Definition = {};
		const bool bDefinitionFound = uLang::VerseAssist::FindDefinitionOfNode(*VstNode, *Environment->GetBuildManagerRef()->GetProgramContext()._Program, Definition);
		if (!bDefinitionFound)
		{
			return "";
		}
		else
		{
			return FULangConversionUtils::ULangStrToFString(Definition.Tooltip);
		}
	}

	void GoToDefinition()
	{
		// NOTE: (yiliang.siew) Go to definition is not currently supported within the NTM.
		// We also need the VPL host to be valid, since we might be navigating to a different document where the original
		// definition is located.
		if (bIsTileMenu || !this->Host.IsValid())
		{
			return;
		}
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet == nullptr)
		{
			return;
		}
		const Vst::TNodeRef<Vst::Node> Node = CursorLoc.Tile->GetVstNode();
		uLang::VerseAssist::SDefinition Definition = {};
		TSharedRef<IVplIde> Environment = this->GetModel()->GetDataSource()->GetOwningEnvironment();
		const bool bHasDefinition = uLang::VerseAssist::FindDefinitionOfNode(*Node, *Environment->GetBuildManagerRef()->GetProgramContext()._Program, Definition);
		if (!bHasDefinition)
		{
			// TODO: (yiliang.siew) Display a message to the end-user that no definition could be found for the
			// symbol that they're looking for.
			OnError_CursorFeedback();
			return;
		}
		GoToDef(Definition); // Delegate call to FVersaTilesIde::GoToDefinition()
	}

	bool CanWrapInAssignment()
	{
		if (CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
		{
			return false;
		}
		if (!CursorLoc.Line->GetTiles().IsEmpty() && CursorLoc.Line->GetTiles()[0]->GetVstNode() == CursorLoc.Tile->GetVstNode())
		{
			const Vst::TNodeRef<FVstNode>& Node = CursorLoc.Tile->GetVstNode();
			return Node->GetElementType() == EVstNodeType::Identifier || Node->GetElementType() == EVstNodeType::CharLiteral || Node->GetElementType() == EVstNodeType::FloatLiteral || Node->GetElementType() == EVstNodeType::IntLiteral ||
				   Node->GetElementType() == EVstNodeType::StringLiteral;
		}
		return false;
	}

	void WrapInAssignment()
	{
		const Vst::TNodeRef<FVstNode>& CurrentlySelectedNode = CursorLoc.Tile->GetVstNode();
		if (CurrentlySelectedNode->IsA<Vst::Identifier>())
		{
			this->PasteText(" := stub{}", EPasteTextOptions::Append);
		}
		else
		{
			this->PasteText("stub{} := ", EPasteTextOptions::Prepend);
		}
	}

	void WrapInAssignmentCallback()
	{
		if (!CanWrapInAssignment())
		{
			return;
		}
		WrapInAssignment();
	}

	void MakePointerCallback()
	{
		this->PasteText("^", EPasteTextOptions::Append);
	}

	void MakeOptionalCallback()
	{
		this->PasteText("?", EPasteTextOptions::Append);
	}

	void MakeInverseCallback()
	{
		this->PasteText("!", EPasteTextOptions::Prepend);
	}

	void ToggleCommentCallback()
	{
		if (this->bIsTileMenu)
		{
			return;
		}
		if (this->CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
		{
			this->OnError_CursorFeedback();
			return;
		}
		TSharedPtr<Verse::FTile> CursorLocTile = this->CursorLoc.Tile;
		if (!CursorLocTile.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeToReplace = this->CursorLoc.Tile->GetVstNode();
		if (!VstNodeToReplace.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const SLocus& VstNodeLocus = VstNodeToReplace->Whence();
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		if (!VplModel.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		if (!TextBuffer.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		// TODO: (YiLiangSiew) Let's check if we are already a comment of any sort. If so, we need to uncomment the code
		// in the fashion that should be expected by removing the appropriate delimiters.
		const CUTF8String CurrentSourceText = GenerateTextBufferFullText(TextBuffer);
		const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(CurrentSourceText, VstNodeLocus);
		const uLang::SIdxRange VstNodeTextRange = CurrentSourceText.ToStringView().SubRange(CurrentVstNodeStringView);
		uLang::SIdxRange FinalTextRangeForEdit(VstNodeTextRange);
		CUTF8StringBuilder FinalTextToReplace(CurrentVstNodeStringView);
		if (VstNodeToReplace->IsA<Vst::Comment>())
		{
			const Vst::Comment& CommentVstNode = VstNodeToReplace->As<Vst::Comment>();
			switch (CommentVstNode._Type)
			{
				case Vst::Comment::EType::block:
				{
					const int32_t IndexOfStartCommentDelimiter = CurrentVstNodeStringView.Find("<#");
					const int32_t IndexOfEndCommentDelimiter = CurrentVstNodeStringView.Find("#>");
					if (IndexOfStartCommentDelimiter == uLang::IndexNone || IndexOfEndCommentDelimiter == uLang::IndexNone || IndexOfEndCommentDelimiter <= IndexOfStartCommentDelimiter)
					{
						break;
					}
					// TODO: (YiLiangSiew) We must also remove any trailing whitespace surrounding the text sandwiched by the delimiters,
					// along with auto-indenting if necessary.
					FinalTextToReplace.ReplaceRange({static_cast<uint32_t>(IndexOfEndCommentDelimiter), static_cast<uint32_t>(IndexOfEndCommentDelimiter + 2)}, "");
					FinalTextToReplace.ReplaceRange({static_cast<uint32_t>(IndexOfStartCommentDelimiter), static_cast<uint32_t>(IndexOfStartCommentDelimiter + 2)}, "");
					break;
				}
				case Vst::Comment::EType::line:
				{
					const int32_t IndexOfStartCommentDelimiter = CurrentVstNodeStringView.Find("#");
					if (IndexOfStartCommentDelimiter == uLang::IndexNone)
					{
						break;
					}
					FinalTextToReplace.ReplaceRange({static_cast<uint32_t>(IndexOfStartCommentDelimiter), static_cast<uint32_t>(IndexOfStartCommentDelimiter + 1)}, "");
					break;
				}
				case Vst::Comment::EType::ind:
				{
					const int32_t IndexOfStartCommentDelimiter = CurrentVstNodeStringView.Find("<#>");
					if (IndexOfStartCommentDelimiter == uLang::IndexNone)
					{
						break;
					}
					FinalTextToReplace.ReplaceRange({static_cast<uint32_t>(IndexOfStartCommentDelimiter), static_cast<uint32_t>(IndexOfStartCommentDelimiter + 3)}, "");
					// TODO: (YiLiangSiew) Also need to un-indent all the text under the comment!
					break;
				}
				case Vst::Comment::EType::frag:	   // falls through
				default:
					break;
			}
		}
		else
		{
			// NOTE: (YiLiangSiew) We default to using a block comment for tiles since it's the most foolproof.
			FinalTextToReplace.InsertAt(0, "<#");
			FinalTextToReplace.Append("#>");
		}
		uint32_t PositionToRestoreCursorTo = FinalTextRangeForEdit._Begin + FinalTextToReplace.ByteLen();
		const EVplTextBufferStatus WasReplaced = DoTextBufferReplaceRange(TextBuffer, FinalTextRangeForEdit._Begin, FinalTextRangeForEdit.GetLength(), FinalTextToReplace);
		if (WasReplaced != EVplTextBufferStatus::Success)
		{
			this->OnError_CursorFeedback();
			return;
		}
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return;
		}
		const uint32_t LengthOfFinalTextToInsert = FinalTextToReplace.ByteLen();
		const SIdxRange NewCursorLocusRange = {PositionToRestoreCursorTo, PositionToRestoreCursorTo};
		const SLocus NewCursorLocus = uLang::IndexRangeToTextRange(NewCursorLocusRange, NewSourceText);
		this->RestoreCursorToLocus(NewCursorLocus, NewVstSnippet);
		this->OnInteract_CursorFeedback();
	}

	void ToggleNewlineAfterCallback()
	{
		if (this->bIsTileMenu)
		{
			return;
		}
		if (this->CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
		{
			this->OnError_CursorFeedback();
			return;
		}
		TSharedPtr<Verse::FTile> CursorLocTile = this->CursorLoc.Tile;
		if (!CursorLocTile.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeToReplace = this->CursorLoc.Tile->GetVstNode();
		if (!VstNodeToReplace.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const SLocus& VstNodeLocus = VstNodeToReplace->Whence();
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		if (!VplModel.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		if (!TextBuffer.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const CUTF8String CurrentSourceText = GenerateTextBufferFullText(TextBuffer);
		const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(CurrentSourceText, VstNodeLocus);
		const uLang::SIdxRange VstNodeTextRange = CurrentSourceText.ToStringView().SubRange(CurrentVstNodeStringView);
		uLang::SIdxRange FinalTextRangeForEdit(VstNodeTextRange);
		CUTF8StringBuilder FinalTextToReplace(CurrentVstNodeStringView);
		const VPLUtils::ELineEndings CurrentLineEndings = VPLUtils::DetermineLineEndingsFromText(FinalTextToReplace);
		uint32_t PositionToRestoreCursorTo = FinalTextRangeForEdit._Begin + FinalTextToReplace.ByteLen();
		// TODO: (YiLiangSiew) This might handle auto-indentation as well when adding a newline. The UX needs to be thought out a bit for this feature.
		if (CurrentLineEndings == VPLUtils::ELineEndings::ELineEndings_CRLF)
		{
			FinalTextToReplace.InsertAt(0, "\r\n");
			PositionToRestoreCursorTo += 2;
		}
		else
		{
			FinalTextToReplace.InsertAt(0, "\n");
			++PositionToRestoreCursorTo;
		}
		const EVplTextBufferStatus WasReplaced = DoTextBufferReplaceRange(TextBuffer, FinalTextRangeForEdit._Begin, FinalTextRangeForEdit.GetLength(), FinalTextToReplace);
		if (WasReplaced != EVplTextBufferStatus::Success)
		{
			this->OnError_CursorFeedback();
			return;
		}
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return;
		}
		const uint32_t LengthOfFinalTextToInsert = FinalTextToReplace.ByteLen();
		const SIdxRange NewCursorLocusRange = {PositionToRestoreCursorTo, PositionToRestoreCursorTo};
		const SLocus NewCursorLocus = uLang::IndexRangeToTextRange(NewCursorLocusRange, NewSourceText);
		this->RestoreCursorToLocus(NewCursorLocus, NewVstSnippet);
		this->OnInteract_CursorFeedback();
	}

	void ActivateInlineEditingCallback()
	{
		// TODO: (YiLiangSiew) Implement.
		// bEnableInlineEditing = !bEnableInlineEditing;
	}

	void AutoFormatSelectionCallback()
	{
		if (this->bIsTileMenu)
		{
			return;
		}
		if (this->CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
		{
			this->OnError_CursorFeedback();
			return;
		}
		TSharedPtr<Verse::FTile> CursorLocTile = this->CursorLoc.Tile;
		if (!CursorLocTile.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeToReplace = this->CursorLoc.Tile->GetVstNode();
		if (!VstNodeToReplace.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const SLocus& VstNodeLocus = VstNodeToReplace->Whence();
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		if (!VplModel.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		if (!TextBuffer.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const CUTF8String CurrentSourceText = GenerateTextBufferFullText(TextBuffer);
		const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(CurrentSourceText, VstNodeLocus);
		const uLang::SIdxRange VstNodeTextRange = CurrentSourceText.ToStringView().SubRange(CurrentVstNodeStringView);
		uLang::SIdxRange FinalTextRangeForEdit(VstNodeTextRange);
		const CUTF8String FinalTextToReplace = Verse::PrettyPrintVst(VstNodeToReplace);
		const uint32_t PositionToRestoreCursorTo = FinalTextRangeForEdit._Begin + FinalTextToReplace.ByteLen();
		const EVplTextBufferStatus WasReplaced = DoTextBufferReplaceRange(TextBuffer, FinalTextRangeForEdit._Begin, FinalTextRangeForEdit.GetLength(), FinalTextToReplace);
		if (WasReplaced != EVplTextBufferStatus::Success)
		{
			this->OnError_CursorFeedback();
			return;
		}
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return;
		}
		const uint32_t LengthOfFinalTextToInsert = FinalTextToReplace.ByteLen();
		const SIdxRange NewCursorLocusRange = {PositionToRestoreCursorTo, PositionToRestoreCursorTo};
		const SLocus NewCursorLocus = uLang::IndexRangeToTextRange(NewCursorLocusRange, NewSourceText);
		this->RestoreCursorToLocus(NewCursorLocus, NewVstSnippet);
		this->OnInteract_CursorFeedback();
	}

	void ZoomInCallback()
	{
		FSlateApplication::Get().SetApplicationScale(FMath::Clamp(FSlateApplication::Get().GetApplicationScale() + ScaleRate, MinScale, MaxScale));
	}

	void ZoomOutCallback()
	{
		FSlateApplication::Get().SetApplicationScale(FMath::Clamp(FSlateApplication::Get().GetApplicationScale() - ScaleRate, MinScale, MaxScale));
	}

	void ToggleLineNumbersCallback()
	{
		bShowLineNumbers = !bShowLineNumbers;
	}

	void ToggleCodeOverviewCallback()
	{
		bRenderMiniMap = !bRenderMiniMap;
	}

	FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (MouseEvent.IsMouseButtonDown(EKeys::RightMouseButton))
		{
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		else
		{
			return FReply::Unhandled();
		}
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			Copy();
			return FReply::Handled();
		}

		return FReply::Unhandled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (HasMouseCapture() && MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			return FReply::Handled().ReleaseMouseCapture();
		}
		else
		{
			return FReply::Unhandled();
		}
	}

	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		const FVector2D FieldSpaceCursorPos = DerivedScrollOffset + FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));

		CursorLoc.MouseLocation = FieldSpaceCursorPos;
		HoveredLoc = HitTest(TArray<const CSnippetView*>{&Program, &TextToTile_Preview}, FieldSpaceCursorPos);

		if (const bool bIsPanning = HasMouseCapture())
		{
			SetTargetScrollOffset(TargetScrollOffset - FVector2D(MouseEvent.GetCursorDelta()));
		}

		return FReply::Unhandled();
	}

	void OnError_CursorFeedback()
	{
		// Error Heat Glow feedback
		static const float HeatUpRate = 4.0f;
		static const float CoolDownCoeff = 4.5f;
		ErrorHeat += HeatUpRate;
		if (!CursorErrorHeatCooldown.IsValid())
		{
			CursorErrorHeatCooldown = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
																	[&](double InCurrentTime, float InDeltaTime)
																	{
																		Invalidate(EInvalidateWidgetReason::Paint);

																		ErrorHeat = FMath::Lerp(ErrorHeat, 0.0f, FMath::Clamp(CoolDownCoeff * InDeltaTime, 0.0f, 1.0f));

																		if (const bool CooledOff = FMath::IsNearlyZero(ErrorHeat, 0.01f))
																		{
																			ErrorHeat = 0.0f;
																			return EActiveTimerReturnType::Stop;
																		}
																		else
																		{
																			return EActiveTimerReturnType::Continue;
																		}
																	}));
		}
	}

	void OnInteract_CursorFeedback()
	{
		// Hella Temp!
		// Error Heat Glow feedback
		static const float HeatUpRate = 4.0f;
		static const float CoolDownCoeff = 6.5f;
		Heat += HeatUpRate;
		if (!CursorHeatCooldown.IsValid())
		{
			CursorHeatCooldown = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
															   [&](double InCurrentTime, float InDeltaTime)
															   {
																   Invalidate(EInvalidateWidgetReason::Paint);
																   Heat = FMath::Lerp(Heat, 0.0f, FMath::Clamp(CoolDownCoeff * InDeltaTime, 0.0f, 1.0f));

																   if (const bool CooledOff = FMath::IsNearlyZero(Heat, 0.01f))
																   {
																	   Heat = 0.0f;
																	   return EActiveTimerReturnType::Stop;
																   }
																   else
																   {
																	   return EActiveTimerReturnType::Continue;
																   }
															   }));
		}
	}

	void Copy() override
	{
		// NOTE: (YiLiangSiew) Get the current node's text and put it into the clipboard.
		this->OnInteract_CursorFeedback();
		if (!CursorLoc.Tile.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeToCopy = this->CursorLoc.Tile->GetVstNode();
		if (!VstNodeToCopy.IsValid())
		{
			this->OnError_CursorFeedback();
			return;
		}

		// NOTE: (YiLiangSiew) Play an animation to indicate the range of what is being copied.
		const FTileRange* TileRangeToAnimate = this->Program.VstToTile.Find(VstNodeToCopy);
		if (TileRangeToAnimate != nullptr)
		{
			FVplAnimationParams AnimationParams;
			InitializeDefaultFVplAnimationParams(AnimationParams);
			const FVplThemeManager* ThemeMgr = FVplThemeManager::Get();
			if (ThemeMgr == nullptr)
				check(ThemeMgr != nullptr);
			AnimationParams.Duration = ThemeMgr->GetAnimationDuration();
			AnimationParams.RenderScaleStart = {1.0f, 0.5f};
			AnimationParams.bHeatUp = true;
			AnimationParams.bRebuildViewOnComplete = false;
			AnimationParams.bRequestAutocompleteRefreshOnComplete = false;
			const FVplAnimation AnimationToPlay = FVplAnimation(*TileRangeToAnimate, &this->Program, AnimationParams);
			this->PlayAnim(MakeShared<FVplAnimation>(AnimationToPlay));
		}

		const SLocus& VstNodeLocus = VstNodeToCopy->Whence();
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		if (!VplModel.IsValid())
		{
			return;
		}
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		if (!TextBuffer.IsValid())
		{
			return;
		}
		const CUTF8String CurrentSourceText = GenerateTextBufferFullText(TextBuffer);
		const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(CurrentSourceText, VstNodeLocus);
		const CUTF8String CurrentVstNodeSourceText(CurrentVstNodeStringView);
		FPlatformApplicationMisc::ClipboardCopy(*FULangConversionUtils::ULangStrToFString(CurrentVstNodeSourceText));
		Verse::Clipboard.Text = CurrentVstNodeSourceText;

		return;
	}

	/// This is just a wrapper for the callback executed by the `FExecuteAction` API.
	// TODO: (YiLiangSiew) Find a way to remove the need for this abstraction.
	void DeleteWrapper()
	{
		Delete();
	}

	bool ShouldDeleteReplaceWithPlaceholder(const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeToDelete)
	{
		// TODO: (YiLiangSiew) Not everything works out here under all circumstances.
		// But if we crash the parser after a delete, that syntax needs to be reported and fixed in the parser.
		// NOTE: (YiLiangSiew) A delete operation in VV cannot always be a pure "delete" in the sense of
		// the word; for example, we can't delete the `a` LHS expression in the following:
		// `a:int = 5`
		// as it would result in unparse-able code and no resulting VST. We have to insert a `stub{}`:
		// `stub{}:int = 5`
		// in order for the parser to still give a valid VST that we can display for interaction with.
		// Thus, there is some logic here to decide when a delete operation actually means "replace with a placeholder" instead.
		// We also replace with a placeholder if we are literally deleting the last tile in a file.
		// NOTE: (YiLiangSiew) Let end-users decide if they want to delete placeholders, or not.

		bool bIsReplacement = false;
		if (VstNodeToDelete->AccessParent() && VstNodeToDelete->AccessParent()->AccessParent())
		{
			const Vst::Node* ParentOfUserSelectedNode = VstNodeToDelete->GetParent();
			const Vst::Node* GrandparentOfUserSelectedNode = ParentOfUserSelectedNode->GetParent();

			// Determine if this is a function call or function declaration
			const bool bIsFunctionCallParam = DetermineIfFunctionCall(VstNodeToDelete);

			if (const bool bIsInsertionIntoClauseAtIdx0 =
					ParentOfUserSelectedNode->GetElementType() == Vst::NodeType::Clause && GrandparentOfUserSelectedNode && GrandparentOfUserSelectedNode->IsA<Vst::Assignment>() && ParentOfUserSelectedNode->GetChildCount() == 1)
			{
				ParentOfUserSelectedNode = GrandparentOfUserSelectedNode;
			}

			const Vst::NodeInfo& ParentNodeInfo = ParentOfUserSelectedNode->GetElementInfo();

			const int32 NodeIndexInParent = ParentOfUserSelectedNode->GetChildren().Find(CursorLoc.Tile->GetVstNode());
			const bool bParentIsTrailingOnly = ParentNodeInfo.SupportsManyChildren == Vst::ESupportsManyChildren::TrailingOnly;
			const bool bParentHasEnoughChildren = ParentOfUserSelectedNode->GetChildCount() > ParentNodeInfo.RequiredChildren;
			const bool bIsTrailingChild = NodeIndexInParent >= ParentOfUserSelectedNode->GetElementInfo().RequiredChildren;
			const bool bIsComment = VstNodeToDelete->IsA<Vst::Comment>();

			if (ParentOfUserSelectedNode->GetElementInfo().ChildDeletionBehavior == Vst::EChildDeletionBehavior::Default)
			{
				if ((!bParentHasEnoughChildren || (bParentIsTrailingOnly && !bIsTrailingChild) || bIsFunctionCallParam) && !bIsComment)
				{
					bIsReplacement = true;
				}
			}

			if (ParentOfUserSelectedNode->GetElementInfo().ChildDeletionBehavior == Vst::EChildDeletionBehavior::CreatePlaceholder)
			{
				bIsReplacement = true;
			}
			else if (ParentOfUserSelectedNode->GetElementInfo().ChildDeletionBehavior == Vst::EChildDeletionBehavior::Delete)
			{
				bIsReplacement = false;
			}
		}

		return bIsReplacement;
	}

	bool DetermineDeletionRange(const Vst::TNodePtr<Vst::Node>& VstNodeToDelete, const CUTF8String& CurrentSourceText, uLang::SIdxRange& TextRangeForEdit, const uLang::CUTF8String& FullSourceText)
	{
		Vst::Node* Parent = VstNodeToDelete->AccessParent();
		if (Parent)
		{
			// bool IsAuxDescendant = false;
			// IsAuxDescendant = CheckForAuxDescendance(VstNodeToDelete);
			// if (IsAuxDescendant)
			//{
			//	++TextRangeForEdit._End;
			//	--TextRangeForEdit._Begin;
			//	return true;
			// }

			if (Parent->IsA<Verse::Vst::Clause>())
			{
				// Since function calls are replaced with stubs, this deletion logic should only run for function declarations
				if (!DetermineIfFunctionCall(VstNodeToDelete))
				{
					if (Parent->AccessChildren().Num() > 1)
					{
						// Find Sibling
						const int32 IdxInParent = Parent->AccessChildren().Find(VstNodeToDelete.AsRef());
						if (IdxInParent < 0)
						{
							return false;
						}

						// If we are at idx 0 we are performing a prepend deletion opposed to the default postpend deletion
						const bool IsPrependDelete = IdxInParent == 0;
						const Vst::TNodePtr<Vst::Node>& Sibling = Parent->AccessChildren()[IdxInParent + (IsPrependDelete ? 1 : -1)];
						const SLocus& SiblingLocus = Sibling->Whence();

						// Get Idx range of sibling
						const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(FullSourceText, SiblingLocus);
						const uLang::SIdxRange VstNodeTextRange = CurrentSourceText.ToStringView().SubRange(CurrentVstNodeStringView);

						// TODO reconsider which comma to delete

						// Function ( ParamA, ParamB, ParamC )
						// Del A      |------|     ||      |
						// Del B            |------||      |
						// Del C                    |------|

						// at index 0, we will be deleting A, deleting the comma and space AFTER
						if (IsPrependDelete)
						{
							TextRangeForEdit._End = VstNodeTextRange._Begin;
						}
						// at index 1-n, we will be deleting B,C,etc deleting the comma and space BEFORE
						else
						{
							TextRangeForEdit._Begin = VstNodeTextRange._End;
						}

						return true;
					}
					else
					{
						// only one child, delete as usual
						return true;
					}
				}
			}
		}

		// Deleting Dotted Expressions

		// fig 1.
		//   Delete: nop
		//   |   Delete: nop
		//   |   |   Delete removes "C"
		//   A . B . C

		// fig 2.
		//   Delete: nop
		//   |   Delete: nop
		//   |   |   Delete removes "C ( params )"
		//   |   |   |          Delete removes "(params)"
		//   |   |   |          |
		//   D . E . F ( params )
		if (VstNodeToDelete->AccessParent()->IsA<Vst::PrePostCall>())
		{
			if (Parent && Parent->AccessChildren().Num() > 0)
			{
				const Verse::Vst::TNodePtr<Verse::Vst::Node> LastChild = Parent->AccessChildren().Last();
				Vst::PrePostCall::Op LastOp = LastChild->GetTag<Vst::PrePostCall::Op>();
				// Establish this is an expression with () or []
				if (LastChild->IsA<Vst::Clause>() && (LastOp == Vst::PrePostCall::Op::SureCall || LastOp == Vst::PrePostCall::Op::FailCall))
				{
					// Pointed at the ")" in "(params)" from Fig 2.
					if (VstNodeToDelete->IsA<Vst::Clause>())
					{
						return true;
					}
					// Pointed at F in Fig 2.
					else if (Parent->AccessChildren().Num() > 1 && Parent->AccessChildren()[Parent->AccessChildren().Num() - 2] == VstNodeToDelete)
					{
						// Include '.' in range
						--TextRangeForEdit._Begin;

						const SLocus& BracketNodeLocus = Parent->AccessChildren().Last()->Whence();
						const CUTF8StringView TrailingBracketStringView = TextRangeToStringView(CurrentSourceText, BracketNodeLocus);
						uLang::SIdxRange VstNodeTextRangeIncludingParams = CurrentSourceText.ToStringView().SubRange(TrailingBracketStringView);
						TextRangeForEdit._End = VstNodeTextRangeIncludingParams._End;
						return true;
					}
					// Pointed at nops
					else
					{
						return false;
					}
				}
				// Pointed at the last expression
				else if (Parent->AccessChildren().Last() == VstNodeToDelete)
				{
					// Include '.' in range
					--TextRangeForEdit._Begin;
					return true;
				}
				// Pointed at nops
				else
				{
					return false;
				}
			}
			else
			{
				// ensure? we should have a parent...
				return false;
			}
		}

		return true;
	}

	bool Delete() override
	{
		// NOTE: (YiLiangSiew) In order of operations:
		// - Find the current tile we are trying to delete.
		// - Then find the locus and text range.
		// - Apply that delete/placeholder replacement to the text buffer and propagate that replacement to the data source.
		// - Re-generate the full text, re-parse the text buffer into a VST.
		// - Now update the VST in-place and restore the mouse cursor.
		if (!CursorLoc.Tile.IsValid())
		{
			return false;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(SVplWidget::Delete);

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeToDelete = this->CursorLoc.Tile->GetVstNode();
		if (!VstNodeToDelete.IsValid())
		{
			this->OnError_CursorFeedback();
			return false;
		}
		// NOTE: (YiLiangSiew) Play an animation to indicate the range of what is being deleted.
		const FTileRange* TileRangeToAnimate = this->Program.VstToTile.Find(VstNodeToDelete);
		if (TileRangeToAnimate != nullptr)
		{
			FVplAnimationParams AnimationParams;
			InitializeDefaultFVplAnimationParams(AnimationParams);
			const FVplThemeManager* ThemeMgr = FVplThemeManager::Get();
			check(ThemeMgr != nullptr);
			AnimationParams.Duration = ThemeMgr->GetAnimationDuration();
			AnimationParams.RenderScaleEnd = {0.001f, 0.001f};
			AnimationParams.bHeatUp = true;
			AnimationParams.bRebuildViewOnComplete = true;
			AnimationParams.bRequestAutocompleteRefreshOnComplete = false;
			AnimationParams.bFadeTile = true;
			AnimationParams.bFadeText = true;
			const FVplAnimation AnimationToPlay = FVplAnimation(*TileRangeToAnimate, &this->Program, AnimationParams);
			this->PlayAnim(MakeShared<FVplAnimation>(AnimationToPlay));
		}
		const bool bReplaceWithStubInsteadOfDelete = this->ShouldDeleteReplaceWithPlaceholder(VstNodeToDelete);
		const SLocus& VstNodeLocus = VstNodeToDelete->Whence();
		const SLocus OriginalCursorLocus(VstNodeLocus);
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		if (!VplModel.IsValid())
		{
			this->OnError_CursorFeedback();
			return false;
		}
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		if (!TextBuffer.IsValid())
		{
			this->OnError_CursorFeedback();
			return false;
		}
		const CUTF8String CurrentSourceText = GenerateTextBufferFullText(TextBuffer);
		const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(CurrentSourceText, VstNodeLocus);
		uLang::SIdxRange VstNodeTextRange = CurrentSourceText.ToStringView().SubRange(CurrentVstNodeStringView);

		if (!DetermineDeletionRange(VstNodeToDelete, CurrentSourceText, VstNodeTextRange, CurrentSourceText))
		{
			this->OnError_CursorFeedback();
			return false;
		}

		EVplTextBufferStatus WasEditSuccess = EVplTextBufferStatus::UnknownFailure;
		uint32_t PositionToRestoreCursorTo = VstNodeTextRange._Begin;
		if (bReplaceWithStubInsteadOfDelete)
		{
			WasEditSuccess = DoTextBufferReplaceRange(TextBuffer, VstNodeTextRange._Begin, VstNodeTextRange.GetLength(), "stub{}");
			PositionToRestoreCursorTo -= 6;
		}
		else
		{
			WasEditSuccess = DoTextBufferDelete(TextBuffer, VstNodeTextRange._Begin, VstNodeTextRange.GetLength());
		}
		if (WasEditSuccess != EVplTextBufferStatus::Success)
		{
			this->OnError_CursorFeedback();
			return false;
		}
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return true;
		}
		this->RestoreCursorToLocus(OriginalCursorLocus, NewVstSnippet);
		return true;
	}

	void Cut()
	{
		Copy();
		Delete();
		return;
	}

	void Undo() override
	{
		if (CursorLoc.Tile.IsValid())
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeSelected = this->CursorLoc.Tile->GetVstNode();
			if (!VstNodeSelected.IsValid())
			{
				this->OnError_CursorFeedback();
			}
		}
		// TODO: (YiLiangSiew) Play animations.

		TSharedPtr<CVplModel> VplModel = this->GetModel();
		ensure(VplModel.IsValid() == true);
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		EVplTextBufferStatus WasUndone = DoTextBufferUndo(TextBuffer);
		switch (WasUndone)
		{
			case EVplTextBufferStatus::UndoLimitReached:	// falls through
			case EVplTextBufferStatus::NoEditsMadeYet:
				this->OnError_CursorFeedback();
				return;
			case EVplTextBufferStatus::Success:
				break;
			default:
				ensureMsgf(true, TEXT("An error occurred while attempting to undo the edit!"));
				break;
		}
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return;
		}
		// NOTE: (YiLiangSiew) We restore the cursor by gathering the range of the last edit that was undone,
		// and restoring to the end of that edit.
		const VplTextBufferRegionEditInfo NextEdit = GetNextEditForTextBuffer(TextBuffer);
		const SIdxRange CursorRangeToRestore = {static_cast<uint32_t>(NextEdit.RangeStart), static_cast<uint32_t>(NextEdit.RangeStart + NextEdit.Edit.ByteLen())};
		const SLocus CursorPosToRestore = IndexRangeToTextRange(CursorRangeToRestore, NewSourceText);
		this->RestoreCursorToLocus(CursorPosToRestore, NewVstSnippet);

		return;
	}

	void Redo() override
	{
		// TODO: (YiLiangSiew) Play animations.
		SLocus OldCursorLocus = {};
		if (CursorLoc.Tile.IsValid())
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeSelected = this->CursorLoc.Tile->GetVstNode();
			if (!VstNodeSelected.IsValid())
			{
				this->OnError_CursorFeedback();
			}
			OldCursorLocus = VstNodeSelected->Whence();
		}
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		ensure(VplModel.IsValid() == true);
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		const EVplTextBufferStatus WasRedone = DoTextBufferRedo(TextBuffer);
		switch (WasRedone)
		{
			case EVplTextBufferStatus::NoEditsMadeYet:	  // falls through
			case EVplTextBufferStatus::RedoLimitReached:
				this->OnError_CursorFeedback();
				return;
			case EVplTextBufferStatus::Success:
				break;
			default:
				ensureMsgf(true, TEXT("An error occurred while attempting to redo!"));
				break;
		}
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return;
		}

		// NOTE: (YiLiangSiew) We restore the cursor by gathering the range of the last edit that was redone,
		// and restoring to the end of that edit.
		const VplTextBufferRegionEditInfo PreviousEdit = GetPreviousEditForTextBuffer(TextBuffer);
		const uint32_t CursorPosToRestore = static_cast<uint32_t>(PreviousEdit.RangeStart + PreviousEdit.Edit.ByteLen());
		const SIdxRange CursorRangeToRestore = {CursorPosToRestore, CursorPosToRestore};
		const SLocus CursorLocusToRestore = IndexRangeToTextRange(CursorRangeToRestore, NewSourceText);
		this->RestoreCursorToLocus(CursorLocusToRestore, NewVstSnippet);
	}

	void ToggleFindInFile()
	{
		const bool bIsInterlineAndOpensNoScope =
			Program.Lines.Num() != 0 && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline && Program.Lines[FMath::Min(CursorLoc.GetLineIndex() + 1, Program.Lines.Num() - 1)]->GetScopesOpened().Num() == 0;
		Host.Pin()->ToggleInFileSearch(CursorLoc.Tile, CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline);
	}

	// When OutPathToNode is null, this function is just being used to see if an insert is possible
	TOptional<EPreposition> CalcInsertActionInfoAtCursor(SPathToNode* OutPathToNode) const
	{
		const CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (!CursorSnippet)
		{
			if (OutPathToNode)
			{
				OutPathToNode->Path.Add(0);
			}
			return EPreposition::NewLineInsertion;
		}

		// When the interline of an opened scope is selected, we need to be inserting into index 0 of the deepest scope
		if (CursorSnippet->Lines.Num() > CursorLoc.GetLineIndex() + 1 && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline &&
			CursorSnippet->Lines[CursorLoc.GetLineIndex() + 1]->GetTiles()[0]->TileSkin != ETileSkin::AttributeTile)
		{
			const TArray<TWeakPtr<Verse::FTile>>& ScopesOpened = CursorSnippet->Lines[CursorLoc.GetLineIndex() + 1]->GetScopesOpened();
			if (ScopesOpened.Num() > 0)
			{
				if (OutPathToNode)
				{
					GeneratePathToNode(CursorSnippet->Lines[CursorLoc.GetLineIndex() + 1]->GetTiles()[0]->GetVstNode(), CursorSnippet->GetVst(), *OutPathToNode);
				}
				return EPreposition::NewLineInsertion;
			}
		}

		const Vst::TNodeRef<FVstNode>& UserSelectedNode = CursorLoc.Tile->GetVstNode();
		if (OutPathToNode)
		{
			GeneratePathToNode(UserSelectedNode, CursorSnippet->GetVst(), *OutPathToNode);
		}

		// Inserting into the top of a snippet
		if (CursorLoc.Tile->IsInterline() && CursorLoc.GetLineIndex() == 0)
		{
			return EPreposition::Insertion;
		}

		if (CursorLoc.Tile->HasDot() && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
		{
			return EPreposition::Insertion;
		}

		TOptional<EPreposition> InsertType;
		EVstNodeType SelectedTileType = CursorLoc.Tile->GetVstNode()->GetElementType();

		if (CursorLoc.Tile->GetVstNode()->GetParent()->GetElementType() == EVstNodeType::PrePostCall && !(OutPathToNode && !OutPathToNode->AuxPath.IsEmpty()))
		{
			using Op = Verse::Vst::PrePostCall::Op;
			int32 idxOfLast = -1;
			// search for last ident (ignore hats and such) check if its the ident that the cursor is pointed at
			for (int32 idx = CursorLoc.Tile->GetVstNode()->GetParent()->GetChildCount() - 1; idx >= 0; idx--)
			{
				if (CursorLoc.Tile->GetVstNode()->GetParent()->GetChild(idx) == CursorLoc.Tile->GetVstNode())
				{
					idxOfLast = idx;
					break;
				}

				// Early out, as we have encountered a dot ident that is not the one we have selected
				if (CursorLoc.Tile->GetVstNode()->GetParent()->GetChild(idx)->GetTag<Op>() == Op::DotIdentifier)
				{
					break;
				}
			}

			// only allow insertion at the end of dot syntax, else return invalid optional
			if (idxOfLast >= 0 && CursorLoc.Tile->GetVstNode()->GetParent()->GetChild(idxOfLast) == CursorLoc.Tile->GetVstNode())
			{
				if (OutPathToNode)
				{
					OutPathToNode->Path.Empty();
					GeneratePathToNode(CursorLoc.Tile->GetVstNode()->GetParent()->GetChildren().Last(), CursorSnippet->GetVst(), *OutPathToNode);
					OutPathToNode->Path[0]++;
				}
				return EPreposition::Insertion;
			}
			else
			{
				return InsertType;
			}
		}
		else if (UserSelectedNode->GetElementType() == Vst::NodeType::Placeholder)
		{
			InsertType = EPreposition::Replacement;
		}
		else if (CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode && (SelectedTileType == EVstNodeType::FlowIf))
		{
			return InsertType = EPreposition::Insertion;
		}
		else if (CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
		{
			InsertType = EPreposition::NewLineInsertion;

			// Check if the node associated with the tile on the next line is a child of the current node
			const Vst::TNodeRef<FVstNode>& NodeToFind = CursorSnippet->Lines[FMath::Min(CursorSnippet->Lines.Num() - 1, CursorLoc.GetLineIndex() + 1)]->GetTiles()[0]->GetVstNode();
			const int32 NodeIndexInParent = CursorLoc.Tile->GetVstNode()->GetChildren().Find(NodeToFind);

			if (OutPathToNode)
			{
				const bool bDoesCurrentNodeStartANewScope = (NodeIndexInParent != INDEX_NONE);
				if (bDoesCurrentNodeStartANewScope)
				{
					// Since we want to insert at the beginning of this scope, we want the node to be added as the 0th child of the current selected node
					OutPathToNode->Path.Insert(NodeIndexInParent, 0);
				}
				else
				{
					// We found the node we wanted to be inserted after, now adjust the path to be AFTER the node we want
					OutPathToNode->Path[0] += 1;
				}
			}
		}
		else
		{
			int32 PathLeafIndex = 0;
			if (OutPathToNode)
			{
				PathLeafIndex = OutPathToNode->Path[0];
			}
			else
			{
				SPathToNode PathToNode;
				GeneratePathToNode(UserSelectedNode, CursorSnippet->GetVst(), PathToNode);
				check(PathToNode.Path.Num() > 0);
				if (PathToNode.Path.Num() > 0)
				{
					PathLeafIndex = PathToNode.Path[0];
				}
			}

			if (!CursorLoc.Tile->GetVstNode()->AccessParent())
			{
				return InsertType;
			}
			const FVstNode* ParentOfUserSelectedNode = UserSelectedNode->AccessParent();

			// Check if node allows more children than we already have
			const int32 NodeIndexInParent = ParentOfUserSelectedNode->GetChildren().Find(CursorLoc.Tile->GetVstNode());

			const Verse::Vst::NodeType ParentOfUserSelectedNodeType = ParentOfUserSelectedNode->GetElementType();
			const Verse::Vst::ESupportsManyChildren ParentSupportsManyChildren = ParentOfUserSelectedNode->GetElementInfo().SupportsManyChildren;

			if ((UserSelectedNode->GetElementInfo().RequiredChildren < PathLeafIndex && UserSelectedNode->GetElementInfo().SupportsManyChildren == Vst::ESupportsManyChildren::TrailingOnly) ||
				UserSelectedNode->GetElementInfo().SupportsManyChildren == Vst::ESupportsManyChildren::Anywhere)
			{
				if (OutPathToNode)
				{
					if (OutPathToNode->AuxPath.IsEmpty())
					{
						// for ArrayLiterals we want to insert at the end of the array
						OutPathToNode->Path.Insert(UserSelectedNode->AccessChildren().Num(), 0);
					}
					else
					{
						// handling cases for Aux Nodes
						if (OutPathToNode->AuxPath[0] == -1)
						{
							OutPathToNode->AuxPath[0] = 0;
						}
						else
						{
							OutPathToNode->AuxPath.Insert(UserSelectedNode->AccessChildren().Num(), 0);
						}
					}
				}
				InsertType = EPreposition::Insertion;
			}
			else
			{
				// Now we run the mode children check on the parent

				// @nicka, @sree : This should probably be a lookup, right?
				const bool bIsBinaryOp = (ParentOfUserSelectedNodeType == EVstNodeType::BinaryOpCompare || ParentOfUserSelectedNodeType == EVstNodeType::BinaryOpAddSub || ParentOfUserSelectedNodeType == EVstNodeType::BinaryOpMulDivInfix ||
										  ParentOfUserSelectedNodeType == EVstNodeType::BinaryOpLogicalAnd || ParentOfUserSelectedNodeType == EVstNodeType::BinaryOpLogicalOr || ParentOfUserSelectedNodeType == EVstNodeType::BinaryOpRange ||
										  ParentOfUserSelectedNodeType == EVstNodeType::BinaryOpArrow);

				// @TODO: Should we be using PathLeafIndex here? Or do we need the parent's index?
				const bool bHasRequiredChildren = (ParentOfUserSelectedNode->GetElementInfo().RequiredChildren <= PathLeafIndex && ParentSupportsManyChildren == Vst::ESupportsManyChildren::TrailingOnly);

				const bool bIsDot = CursorLoc.Tile->HasDot();
				// @jira SOL-1050 : MemberAccess nodes were absorbed into PrePostCall, but the test needs to be more involved.
				const bool bParentIsMemberAccess = ParentOfUserSelectedNodeType == EVstNodeType::PrePostCall;
				const bool bAllowInsertForDot = bIsDot && bParentIsMemberAccess;

				if ((bIsBinaryOp && bHasRequiredChildren) || ParentSupportsManyChildren == Vst::ESupportsManyChildren::Anywhere || bAllowInsertForDot)
				{
					InsertType = EPreposition::Insertion;
				}
			}
		}

		return InsertType;
	}

	/** Return the tag that should be applied to the node being pasted*/
	TOptional<uint8_t> CalcNewTag() const
	{
		if (CursorLoc.Tile.IsValid())
		{
			const bool bPastingOnInterline = CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline;

			const Vst::TNodeRef<Vst::Node>& NodeUnderCursor = CursorLoc.Tile->GetVstNode();
			const Vst::Node* ParentNode = NodeUnderCursor->AccessParent();

			if (const bool bPastingIntoEmptyIf = !bPastingOnInterline && NodeUnderCursor->GetElementType() == Vst::NodeType::FlowIf && NodeUnderCursor->GetChildCount() < 2)
			{
				using ClauseTag = Verse::Vst::FlowIf::ClauseTag;
				return static_cast<uint8_t>(ClauseTag::then_body);
			}
			else if (const bool bPastingIntoFirstLine = bPastingOnInterline && !CursorLoc.Tile->IsDivider() && NodeUnderCursor->GetElementType() == Vst::NodeType::FlowIf)
			{
				using ClauseTag = Verse::Vst::FlowIf::ClauseTag;
				return static_cast<uint8_t>(ClauseTag::then_body);
			}
			else if (const bool bPastingOntoElse = CursorLoc.Tile->IsDivider() && NodeUnderCursor->GetElementType() == Vst::NodeType::FlowIf)
			{
				using ClauseTag = Verse::Vst::FlowIf::ClauseTag;
				return static_cast<uint8_t>(ClauseTag::else_body);
			}
			else if (const bool bPastingIntoIf = (ParentNode != nullptr && ParentNode->GetElementType() == Vst::NodeType::FlowIf))
			{
				const Vst::NodeArray& Peers = ParentNode->GetChildren();
				const int32_t NodeUnderCursor_Index = Peers.IndexOfByKey(NodeUnderCursor);
				const Vst::TNodePtr<Vst::Node> PrevNode = Peers.IsValidIndex(NodeUnderCursor_Index - 1) ? Peers[NodeUnderCursor_Index - 1] : Vst::TNodePtr<Vst::Node>();
				const Vst::TNodePtr<Vst::Node> NextChild = Peers.IsValidIndex(NodeUnderCursor_Index + 1) ? Peers[NodeUnderCursor_Index + 1] : Vst::TNodePtr<Vst::Node>();

				using ClauseTag = Verse::Vst::FlowIf::ClauseTag;

				switch (NodeUnderCursor->GetTag<ClauseTag>())
				{
					case ClauseTag::condition:
						if (bPastingOnInterline && NextChild && NextChild->GetTag<ClauseTag>() != ClauseTag::condition)
						{
							return NextChild->GetTag<uint8_t>();
						}
						else
						{
							return static_cast<uint8_t>(ClauseTag::condition);
						}

					case ClauseTag::then_body:
						return static_cast<uint8_t>(ClauseTag::then_body);
					case ClauseTag::else_body:
						return static_cast<uint8_t>(ClauseTag::else_body);
					default:
						break;
				}
			}
			else if (CursorLoc.Tile->GetVstNode().IsValid())
			{
				return CursorLoc.Tile->GetVstNode()->GetTag<uint8_t>();
			}
		}

		return TOptional<uint8_t>();
	}

	bool CanInsertTextAtCursor()
	{
		return CalcInsertActionInfoAtCursor(/*OutPathToNode=*/nullptr).IsSet();
	}

	//@!sree - only works for grouptiles
	TSharedPtr<FTile> WalkChildrenForFirstSelectableTile(TSharedPtr<FTile> Tile)
	{
		FTileGroup& GroupTile = Tile->AsGroup();
		for (TSharedPtr<FTile> CurTile : GroupTile.Tiles)
		{
			if (CurTile->IsGroup())
			{
				return CurTile;
			}
			else if (!CurTile->IsCosmeticOnly())
			{
				return CurTile;
			}
		}

		return nullptr;
	}

	TSharedPtr<FTile> FindLeftMostLeaf(TSharedPtr<FTile> Tile)
	{
		if (Tile->GetVstNode()->GetChildCount() > 0)
		{
			const CSnippetView* CursorSnippet = FindSnippetViewForTile(Tile.ToSharedRef());
			if (!CursorSnippet)
			{
				return nullptr;
			}

			const FTileRange* PastedTilesChild_0 = CursorSnippet->VstToTile.Find(Tile->GetVstNode()->GetChild(0)->GetSharedSelf());
			if (PastedTilesChild_0)
			{
				return FindLeftMostLeaf(PastedTilesChild_0->GetFirst().Tile);
			}
			else
			{
				return Tile;
			}
		}
		else
		{
			if (Tile->IsGroup())
			{
				FTileGroup& GroupTile = Tile->AsGroup();
				if (GroupTile.Tiles.Num() > 0)
				{
					return FindLeftMostLeaf(WalkChildrenForFirstSelectableTile(Tile));
				}
				else
				{
					return Tile;
				}
			}
			if (Tile->IsText())
			{
				return Tile;
			}
		}

		return nullptr;
	}

	bool SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(const uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer, const TSharedPtr<CVplModel> VplModel, CUTF8String& NewSourceText, Verse::Vst::TNodeRef<Verse::Vst::Snippet>& NewVstSnippet)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SVplWidget::SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews);

		// TODO: (yiliang.siew) This is getting messy. We should probably separate this into semantically/non-semantically analyzed versions
		// to avoid the need for a branch here. The problem is that this is called from the `CVplModel` callback, which is shared between the NTM
		// and the normal VV editor widget.
		// NOTE: (YiLiangSiew) Now re-generate the VST and replace it in the view.
		NewSourceText = GenerateTextBufferFullText(TextBuffer);
		NewSourceText = this->PreProcessFullSourceTextBeforeParse(NewSourceText, TextBuffer);
		const TSharedRef<ISolIdeDataSource>& DataSource = VplModel->GetDataSource();
		const CUTF8String DataSourceFilePath = DataSource->GetPath();
		uLang::TSRef<uLang::CProgramBuildManager> BuildManager = DataSource->GetOwningEnvironment()->GetBuildManagerRef();
		// TODO: (YiLiangSiew) However, some deletes can end up with invalid syntax crashing the parser altogether...
		// What do we do to recover from this? Either fix the parser...or have it in a separate thread that can recover from.
		uLang::SBuildContext BuildContext = {};
		BuildContext._Params._bGenerateDigests = false;
		BuildContext._Params._bGenerateCode = true;
		BuildContext._Params._LinkType = uLang::SBuildParams::ELinkParam::Default;
		Verse::Vst::TNodePtr<Verse::Vst::Snippet> ParsedSnippet;
		const uLang::ECompilerResult ParseResult = BuildManager->ParseSnippet(ParsedSnippet, NewVstSnippet->GetPath(), NewSourceText, BuildContext);
		if (ParsedSnippet)
		{
			NewVstSnippet = ParsedSnippet.AsRef();
		}
		// NOTE: (YiLiangSiew) What do we do for an edit that doesn't parse? We un-do the edit made for them.
		if (uLang::IsCompileFailure(ParseResult))
		{
			// NOTE: (YiLiangSiew) If we are in the NTM and a requested text doesn't parse, we just pretend it's an identifier.
			// This allows you to insert things like a single `if` statement on its own, which otherwise wouldn't parse.
			// We do this by first removing the search text itself, parsing the rest of the snippet, and then inserting our identifier manually
			// at the top of the snippet.
			if (this->bIsTileMenu && this->Host.IsValid())
			{
				CUTF8StringBuilder SearchTextRemoved(NewSourceText);
				SearchTextRemoved.ReplaceRange({0, static_cast<uint32_t>(this->PreviewText.ByteLen())}, "");
				const CUTF8String SearchTextRemovedStr = SearchTextRemoved.MoveToString();
				Verse::Vst::TNodePtr<Verse::Vst::Snippet> FallbackSnippet;
				BuildManager->ParseSnippet(FallbackSnippet, NewVstSnippet->GetPath(), SearchTextRemovedStr, BuildContext);
				if (FallbackSnippet)
				{
					NewVstSnippet = FallbackSnippet.AsRef();
				}
				Verse::Vst::TNodeRef<Verse::Vst::Identifier> NewIdentifier = Verse::Vst::TNodeRef<Verse::Vst::Identifier>::New(this->PreviewText, IndexRangeToTextRange({0, static_cast<uint32_t>(this->PreviewText.ByteLen())}, NewSourceText));
				NewIdentifier->SetNewLineAfter(true);
				NewVstSnippet->AppendChildAt(NewIdentifier, 0);
			}
			else
			{
				// TODO: (YiLiangSiew) We should also probably log the errors to the error list widget so that
				// the end-user can take action on them.
				const EVplTextBufferStatus DidUndo = DoTextBufferUndo(TextBuffer);
				ensureMsgf(DidUndo == EVplTextBufferStatus::Success, TEXT("Undo was unsuccessful!"));

				//(jcotton) Update the ErrorList Widget with errors which forced us to undo
				if (Host.IsValid() && GetErrorWidget().IsValid())
				{
					GetErrorWidget()->LogEditErrors(BuildContext._Diagnostics);
				}
				this->OnError_CursorFeedback();
				return false;
			}
		}
		// NOTE: (YiLiangSiew) Even though this doesn't really have a file backing, we set the file path so that
		// we can search the Vst::Project to replace it with later.
		// TODO: (YiLiangSiew) Snippets/datasources need a GUID for non-file-backed buffers.
		NewVstSnippet->_Path = DataSourceFilePath;

		// NOTE: (YiLiangSiew) We also propogate our delete back to the original data source (so that this change
		// can now be saved to disk the next time it's requested for.)  We don't broadcast `OnDataChanged`, because
		// that would cause the `CVplModel` to again store another edit of the full source text which we don't want,
		// since we've already done the edit in the code right above.
		DataSource->ResetFromSourceTextNoBroadcasts(NewSourceText);

		// NOTE: (YiLiangSiew) Even though this doesn't really have a file backing, we set the file path so that
		// we can search the Vst::Project to replace it with later.
		// TODO: (YiLiangSiew) Snippets/datasources need a GUID for non-file-backed buffers.
		NewVstSnippet->_Path = DataSourceFilePath;

		// NOTE: (yiliang.siew) While we don't need to semantically analyze the snippet in the NTM (since it most likely never
		// will pass in the general case due to placeholders), it is a good way to tease out potential problems in the semantic
		// analyzer. For that reason, we leave this toggle available.
		uLang::TOptional<uLang::TSRef<uLang::CSemanticProgram>> NewSemanticProgram = uLang::TSRef<uLang::CSemanticProgram>::New();
		uLang::TSPtr<uLang::CDiagnostics> OutDiagnostics = nullptr;
		if (!this->bIsTileMenu || (this->bIsTileMenu && CVarEnableSemanticAnalysisInNTM->GetBool() == true))
		{
			const Verse::Vst::TNodePtr<Verse::Vst::Project>& CurrentVstProject = BuildManager->GetProjectVst();
			ensure(CurrentVstProject.IsValid() == true);
			uLang::TSPtr<uLang::CProgramBuildManager> NewBuildManager;
			const uLang::ECompilerResult SemanticAnalysisResult = this->SemanticallyAnalyzeVstProjectAndReplaceSnippet(NewVstSnippet, CurrentVstProject.AsRef(), NewSemanticProgram, NewBuildManager, OutDiagnostics);
			if ((!NewSemanticProgram.IsSet() || uLang::IsCompileFailure(SemanticAnalysisResult)) && !this->bIsTileMenu)
			{
				// TODO: (YiLiangSiew) We won't roll back (since it parsed), but we should output the compilation errors
				// to the error list widget here or display them to the end-user somehow.
				this->OnError_CursorFeedback();
			}
			// NOTE: (YiLiangSiew) We update the build manager in the IVplIde so that everything can refer to the
			// new Vst::Project with the newly-semantically analyzed VST <-> AST mappings.
			DataSource->GetOwningEnvironment()->SetBuildManagerRef(NewBuildManager.AsRef());
		}
		// NOTE: (YiLiangSiew) Now update the view with our new VST.
		this->UpdateViewWithVstSnippet(NewVstSnippet);
		if (this->bIsTileMenu)
		{
			this->RebuildNTMView(this->LastDPIScale, this->Program, NewSemanticProgram.GetValue());
		}
		else
		{
			this->UpdateIdeViews(VplModel.ToSharedRef(), OutDiagnostics);
			this->RebuildView(this->LastDPIScale, this->Program, NewSemanticProgram.GetValue());
		}

		return true;
	}

	// TODO: populate this data from VerseGrammar.h
	CUTF8String TypeToDelimiter(const Vst::NodeType InType)
	{
		switch (InType)
		{
			case Vst::NodeType::BinaryOpLogicalOr:
				return "or";
			case Vst::NodeType::BinaryOpLogicalAnd:
				return "and";
			case Vst::NodeType::BinaryOpAddSub:
				return "+";
			case Vst::NodeType::BinaryOpMulDivInfix:
				return "*";
			default:
				break;
		}

		return "";
	}

	// Mangle the given text and insertion range to work with various special cases
	CUTF8String PreProcessPrependText(const Vst::TNodePtr<Vst::Node>& SelectedVstNode, const CUTF8StringView& TextToInsert, uLang::SIdxRange& TextRangeForEdit)
	{
		// Adding to the front of a binary op
		if (SelectedVstNode->IsA<Vst::BinaryOpMulDivInfix>() || SelectedVstNode->IsA<Vst::BinaryOpAddSub>() || SelectedVstNode->IsA<Vst::BinaryOpLogicalAnd>() || SelectedVstNode->IsA<Vst::BinaryOpLogicalOr>())
		{
			CUTF8StringBuilder InsertionTextWithDelimiter = CUTF8StringBuilder(TextToInsert);
			InsertionTextWithDelimiter.Append(TypeToDelimiter(SelectedVstNode->GetElementType()));
			return InsertionTextWithDelimiter.MoveToString();
		}

		// Adding to the front of an array
		else if (SelectedVstNode->IsA<Vst::Clause>())
		{
			// Move cursor past the '{'
			// TODO: We should be scanning for the '{' to find its real location
			++TextRangeForEdit._Begin;
			CUTF8StringBuilder InsertionTextWithComma = CUTF8StringBuilder(TextToInsert);
			InsertionTextWithComma.Append(", ");
			return InsertionTextWithComma.MoveToString();
		}

		return TextToInsert;
	}

	// Mangle the given text and insertion range to work with various special cases
	CUTF8String PreProcessAppendText(const Vst::TNodePtr<Vst::Node>& SelectedVstNode, const CUTF8StringView& TextToInsert, uLang::SIdxRange& TextRangeForEdit)
	{
		const Vst::Node* Parent = SelectedVstNode->AccessParent();
		// Series of special cases modifying the insertion text
		// TODO: Use data in NodeDecls.inl to identify these cases

		// Dotting off an identifier or function
		if (CursorLoc.Tile->HasDot() && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
		{
			// When adding to a dotted expression, we add a preceding dot
			CUTF8StringBuilder AdjustedInsertionText = CUTF8StringBuilder(".");
			AdjustedInsertionText.Append(TextToInsert);
			return AdjustedInsertionText.MoveToString();
		}

		// bool bIsAuxDecendant = false;
		// bIsAuxDecendant = CheckForAuxDescendance(SelectedVstNode);
		// if (bIsAuxDecendant)
		//{
		//	++TextRangeForEdit._Begin;
		//	CUTF8StringBuilder WrappedInsertionText= CUTF8StringBuilder("");
		//	WrappedInsertionText.Append("<");
		//	WrappedInsertionText.Append(TextToInsert);
		//	WrappedInsertionText.Append(">");
		//	return WrappedInsertionText.MoveToString();
		// }

		// Appending to the parameter list in a function declaration
		else if (SelectedVstNode->IsA<Vst::PrePostCall>() && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
		{
			// Move cursor to the character before the ')' in a function closure
			--TextRangeForEdit._End;

			if (SelectedVstNode->AccessChildren().Last()->AccessChildren().Num() > 0)
			{
				// Insertion when there are multipule params, we add a preceding comma
				CUTF8StringBuilder AdjustedInsertionText = CUTF8StringBuilder(", ");
				AdjustedInsertionText.Append(TextToInsert);
				return AdjustedInsertionText.MoveToString();
			}
			else
			{
				// Inserting into empty function declaration, no further work needed
				return TextToInsert;
			}
		}

		// Appending in a Binary Op
		else if (Parent->IsA<Vst::BinaryOpMulDivInfix>() || Parent->IsA<Vst::BinaryOpAddSub>() || Parent->IsA<Vst::BinaryOpLogicalAnd>() || Parent->IsA<Vst::BinaryOpLogicalOr>())
		{
			CUTF8StringBuilder AdjustedInsertionText = CUTF8StringBuilder(TypeToDelimiter(Parent->GetElementType()));
			AdjustedInsertionText.Append(TextToInsert);
			return AdjustedInsertionText.MoveToString();
		}

		return TextToInsert;
	}

	bool PasteText(const uLang::CUTF8String& Text, const EPasteTextOptions PasteOptions) override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SVplWidget::PasteText);

		// NOTE: (YiLiangSiew) Find the current tile we are trying to paste at.
		// Then find the locus and text range.
		// Apply that insertion/replacement to the text buffer.
		// Re-generate the full text, re-parse the text buffer into a VST.
		// Now update the VST in-place and restore the mouse cursor.
		TSharedPtr<Verse::FTile> CursorLocTile = this->CursorLoc.Tile;
		if (!CursorLocTile.IsValid())
		{
			this->OnError_CursorFeedback();
			return false;
		}

		const Vst::TNodeRef<Vst::Node>& SelectedVstNode = this->CursorLoc.Tile->GetVstNode();
		if (!SelectedVstNode.IsValid())
		{
			this->OnError_CursorFeedback();
			return false;
		}
		this->OnInteract_CursorFeedback();

		// NOTE: (YiLiangSiew) Play an animation to indicate the range of what is being removed,
		// and then an animation to indicate what is getting pasted in its place.
		const FTileRange* TileRangeToAnimate = this->Program.VstToTile.Find(SelectedVstNode);
		if (TileRangeToAnimate != nullptr)
		{
			FVplAnimationParams AnimationParams;
			InitializeDefaultFVplAnimationParams(AnimationParams);
			const FVplThemeManager* ThemeMgr = FVplThemeManager::Get();
			check(ThemeMgr != nullptr);
			AnimationParams.Duration = ThemeMgr->GetAnimationDuration();
			AnimationParams.RenderScaleEnd = {0.001f, 0.001f};
			AnimationParams.bHeatUp = true;
			AnimationParams.bRebuildViewOnComplete = false;
			AnimationParams.bRequestAutocompleteRefreshOnComplete = false;
			AnimationParams.bFadeTile = true;
			AnimationParams.bFadeText = true;
			const FVplAnimation AnimationToPlay = FVplAnimation(*TileRangeToAnimate, &this->Program, AnimationParams);
			this->PlayAnim(MakeShared<FVplAnimation>(AnimationToPlay));
		}
		const SLocus& VstNodeLocus = SelectedVstNode->Whence();
		TSharedPtr<CVplModel> VplModel = this->GetModel();
		if (!VplModel.IsValid())
		{
			this->OnError_CursorFeedback();
			return false;
		}
		uLang::TSPtr<VplTextBufferDataOpaque> TextBuffer = VplModel->GetTextBuffer();
		if (!TextBuffer.IsValid())
		{
			this->OnError_CursorFeedback();
			return false;
		}
		const CUTF8String CurrentSourceText = GenerateTextBufferFullText(TextBuffer);
		const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(CurrentSourceText, VstNodeLocus);
		const uLang::SIdxRange VstNodeTextRange = CurrentSourceText.ToStringView().SubRange(CurrentVstNodeStringView);
		uLang::SIdxRange FinalTextRangeForEdit(VstNodeTextRange);
		CUTF8StringBuilder TextToInsert(Text);
		int32_t NumNewlineCharsAdded = 0;
		// NOTE: (YiLiangSiew) This is for only VST nodes which span multiple lines. If we are on an interline, we
		// might need to append a line ending.
		bool bExtendFinalTextRangeToEditByNewline = false;
		bool bShouldAppendNewlineToEdit = false;
		bool bShouldPrependNewlineToEdit = false;
		// TODO: (YiLiangSiew) This logic could probably be cleaned up and optimized a bit. Need to think about it.
		if (this->CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode && CursorLocTile->IsInterline())
		{
			// NOTE: (YiLiangSiew) If we are at the first line in the snippet, there is a "fake" interline tile
			// for selection. If we identify that we are at such a tile, we will modify the insert locus position accordingly
			// to insert before the current VST node's locus.
			FinalTextRangeForEdit._End = FinalTextRangeForEdit._Begin;
			bShouldAppendNewlineToEdit = true;
			// NOTE: (YiLiangSiew) As a final stopgap, check the location we're pasting in, since a VST node's locus may or
			// may not include the final newline character. If we are on an interline, and pasting at a location that does
			// not have a newline prior in its text range, we must increment past the newline character.
			const CUTF8StringView LastCharOfFinalTextRangeForEdit = CurrentSourceText.ToStringView().SubView(FinalTextRangeForEdit._End - 1, 1);
			if (LastCharOfFinalTextRangeForEdit.LastByte() != '\n')
			{
				// NOTE: (YiLiangSiew) If we are at the last character of the file, we must prepend a newline to the text to be inserted.
				if (CurrentSourceText.ByteLen() - 1 == FinalTextRangeForEdit._End)
				{
					bShouldPrependNewlineToEdit = true;
				}
				else
				{
					bExtendFinalTextRangeToEditByNewline = true;
				}
			}
			// NOTE: (YiLiangSiew) Check if the text we're inserting already ends with a newline. If it does, we don't need to
			// append another one.
			if (TextToInsert.LastByte() == '\n')
			{
				bShouldAppendNewlineToEdit = false;
			}
		}
		else if (this->CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
		{
			// NOTE: (YiLiangSiew) Must determine how much indentation is appropriate, and insert the necessary
			// indentation before the actual text. If we are not inserting on an interline, we never auto-indent
			// since we would be replacing a VST node in-place and that already has the correct locus column to make the edit
			// at. If we are on an interline, there are cases where the VST node selected has a locus spanning the entirety of
			// its range and children. In such a case, we need to actually insert after the first actual newline, not the actual
			// VST node's locus. This is an exception, but can be generalized to being "if we are on an interline, _always_
			// insert after the first newline from a VST node's locus source text". Additionally, in order to determine
			// indentation, we check for the presence of the `:` token, which indicates that the next line should be indented
			// under the class as its parent.
			bShouldAppendNewlineToEdit = true;
			const int32_t NumExistingIndentsOnFirstLine = VstNodeLocus.BeginColumn();
			const int32_t FirstNewlineIndex = CurrentVstNodeStringView.Find('\n');
			int32_t NumIndentsToUse = 0;
			VPLUtils::EIndentationMethod IndentationMethod = VPLUtils::EIndentationMethod::EIndentationMethod_Spaces;
			if (FirstNewlineIndex != uLang::IndexNone)
			{
				// Unfortunately, because we have "fake" interlines for cursor selection after such VST nodes, we must identify them as
				// such via checking if they are "cosmetic", along with if they are of "scope closure" types.
				if (CursorLocTile->IsCosmeticOnly() && CursorLocTile->IsScopeClose())
				{
					const SLocus CurrentLineIndentationLocus = {VstNodeLocus.BeginRow(), 0, VstNodeLocus.BeginRow(), static_cast<uint32_t>(FirstNewlineIndex)};
					const CUTF8StringView CurrentLineIndentation = TextRangeToStringView(CurrentSourceText, CurrentLineIndentationLocus);
					IndentationMethod = VPLUtils::DetermineIndentationMethodForText(CurrentLineIndentation, NumIndentsToUse);
				}
				else
				{
					// NOTE: (YiLiangSiew) Since we know the exact point where the edit should go, we set it here.
					// Whether it's CR/LF, doesn't matter, because we've already found the LF character, so we can safely increment by 1.
					FinalTextRangeForEdit._End = FinalTextRangeForEdit._Begin + FirstNewlineIndex + 1;
					// NOTE: (YiLiangSiew) We walk backwards and check for the `:` character since there can be trailing whitespace.
					bool bShouldIndent = false;
					int32_t ColonIndex = FirstNewlineIndex - 1;
					for (; ColonIndex > 0; --ColonIndex)
					{
						const UTF8Char CurrentChar = CurrentVstNodeStringView[ColonIndex];
						if (!uLang::CUnicode::IsWhitespaceASCII(CurrentChar))
						{
							// The first non-whitespace character before the newline should be the `:` token
							if (CurrentVstNodeStringView[ColonIndex] == ':')
							{
								bShouldIndent = true;
							}
							break;
						}
					}
					// NOTE: (YiLiangSiew) Now we also check if the next line is already indented. If it is, we follow indentation
					// that rule since this accounts for things like function definitions (which don't have the `:` token to check for.)
					const CUTF8StringView CurrentVstNodeAfterFirstNewlineStringView = CurrentVstNodeStringView.SubViewTrimBegin(FirstNewlineIndex + 1);
					IndentationMethod = VPLUtils::DetermineIndentationMethodForText(CurrentVstNodeAfterFirstNewlineStringView, NumIndentsToUse);
					if (NumIndentsToUse == 0 && bShouldIndent == true)
					{
						constexpr int32_t VerseCanonicalIndentSize = 4;
						NumIndentsToUse += VerseCanonicalIndentSize;
					}
				}
			}
			// NOTE: (YiLiangSiew) This is for VST nodes whose locii only span a single line. (i.e. No newline characters as part of the locus.)
			else
			{
				const SLocus CurrentLineIndentationLocus = {VstNodeLocus.BeginRow(), 0, VstNodeLocus.BeginRow(), VstNodeLocus.EndColumn()};
				const CUTF8StringView CurrentLineIndentation = TextRangeToStringView(CurrentSourceText, CurrentLineIndentationLocus);
				IndentationMethod = VPLUtils::DetermineIndentationMethodForText(CurrentLineIndentation, NumIndentsToUse);
			}
			// NOTE: (YiLiangSiew) We always use spaces for indentation in canonical Verse code. But we best match
			// the end-user's indentation choice here, regardless of what the user chooses to indent with.
			if (NumIndentsToUse > 0)
			{
				const CUTF8String IndentedText = VPLUtils::IndentText(TextToInsert, NumIndentsToUse, IndentationMethod);
				TextToInsert = CUTF8StringBuilder(IndentedText);
			}
			// NOTE: (YiLiangSiew) As a final stopgap, check the location we're pasting in, since a VST node's locus may or
			// may not include the final newline character. If we are on an interline, and pasting at a location that does
			// not have a newline prior in its text range, we must increment past the newline character.
			// If this is the _only_ line in the whole file, we can't just extend the range.
			// We have to prepend a newline to the edit instead.
			if (!CurrentSourceText.ToStringView().Contains('\n'))
			{
				bShouldPrependNewlineToEdit = true;
			}
			else
			{
				const CUTF8StringView LastCharOfFinalTextRangeForEdit = CurrentSourceText.ToStringView().SubView(FinalTextRangeForEdit._End - 1, 1);
				if (LastCharOfFinalTextRangeForEdit.LastByte() != '\n')
				{
					if (CurrentSourceText.ByteLen() == FinalTextRangeForEdit._End)
					{
						bShouldPrependNewlineToEdit = true;
					}
					else
					{
						bExtendFinalTextRangeToEditByNewline = true;
					}
				}
			}
			// NOTE: (YiLiangSiew) Check if the text we're inserting already ends with a newline. If it does, we don't need to
			// append another one.
			if (TextToInsert.LastByte() == '\n')
			{
				bShouldAppendNewlineToEdit = false;
			}
		}
		// TODO: (YiLiangSiew) This should be set per-file/model, not determined at runtime like this.
		const VPLUtils::ELineEndings CurrentLineEndings = VPLUtils::DetermineLineEndingsFromText(CurrentSourceText);
		CUTF8String LineEndingStr = "\n";
		int32_t LineEndingStrLen = 1;
		if (CurrentLineEndings == VPLUtils::ELineEndings::ELineEndings_CRLF)
		{
			LineEndingStr = "\r\n";
			LineEndingStrLen = 2;
		}
		if (bShouldPrependNewlineToEdit == true)
		{
			TextToInsert.InsertAt(0, LineEndingStr);
			NumNewlineCharsAdded += LineEndingStrLen;
		}
		if (bShouldAppendNewlineToEdit == true)
		{
			TextToInsert.Append(LineEndingStr);
			NumNewlineCharsAdded += LineEndingStrLen;
		}
		if (bExtendFinalTextRangeToEditByNewline == true)
		{
			// NOTE: (YiLiangSiew) We do this so that we paste _after_ the existing line's newline, since the
			// VST node locus itself does not include the CR/LF characters. This only applies to VST nodes
			// that are single-line (multi-line VST nodes, of course, include the CR/LF characters as part of their locus.)
			FinalTextRangeForEdit._End += LineEndingStrLen;
		}
		CUTF8String FinalTextToInsert = TextToInsert.MoveToString();
		uint32_t PositionToRestoreCursorTo = 0;
		switch (PasteOptions)
		{
			case EPasteTextOptions::Prepend:
			{
				// Prepare the text for insertion
				// TODO: This function call should happen BEFORE paste text is called
				FinalTextToInsert = PreProcessPrependText(SelectedVstNode, FinalTextToInsert, FinalTextRangeForEdit);

				const EVplTextBufferStatus WasInserted = DoTextBufferInsert(TextBuffer, FinalTextRangeForEdit._Begin, FinalTextToInsert);
				PositionToRestoreCursorTo = FinalTextRangeForEdit._Begin + FinalTextToInsert.ByteLen() - NumNewlineCharsAdded - 1;
				if (WasInserted != EVplTextBufferStatus::Success)
				{
					this->OnError_CursorFeedback();
					return false;
				}
				break;
			}
			case EPasteTextOptions::Append:
			{
				// Prepare the text for insertion
				// TODO: This function call should happen BEFORE paste text is called
				FinalTextToInsert = PreProcessAppendText(SelectedVstNode, FinalTextToInsert, FinalTextRangeForEdit);

				// Do insertion
				const EVplTextBufferStatus WasInserted = DoTextBufferInsert(TextBuffer, FinalTextRangeForEdit._End, FinalTextToInsert);
				PositionToRestoreCursorTo = FinalTextRangeForEdit._End + FinalTextToInsert.ByteLen() - NumNewlineCharsAdded - 1;
				if (WasInserted != EVplTextBufferStatus::Success)
				{
					this->OnError_CursorFeedback();
					return false;
				}
				break;
			}
			case EPasteTextOptions::Replace:
			{
				const EVplTextBufferStatus WasReplaced = DoTextBufferReplaceRange(TextBuffer, FinalTextRangeForEdit._Begin, FinalTextRangeForEdit.GetLength(), FinalTextToInsert);
				PositionToRestoreCursorTo = FinalTextRangeForEdit._Begin + FinalTextToInsert.ByteLen() - NumNewlineCharsAdded - 1;
				if (WasReplaced != EVplTextBufferStatus::Success)
				{
					this->OnError_CursorFeedback();
					return false;
				}
				break;
			}
			default:
				ensureMsgf(true, TEXT("Invalid paste options were specified!"));
				this->OnError_CursorFeedback();
				return false;
		}
		CUTF8String NewSourceText;
		Verse::Vst::TNodeRef<Verse::Vst::Snippet> NewVstSnippet = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
		const bool bShouldContinue = this->SemanticallyAnalyzeTextBufferTextAndUpdateIdeViews(TextBuffer, VplModel, NewSourceText, NewVstSnippet);
		if (!bShouldContinue)
		{
			this->OnError_CursorFeedback();
			return true;
		}
		// NOTE: (YiLiangSiew) Since we want to restore the cursor to _after_ the pasted text, not before, we find the
		// new locus to restore to here.
		const uint32_t LengthOfFinalTextToInsert = FinalTextToInsert.ByteLen();
		const SIdxRange NewCursorLocusRange = {PositionToRestoreCursorTo, PositionToRestoreCursorTo};
		const SLocus NewCursorLocus = uLang::IndexRangeToTextRange(NewCursorLocusRange, NewSourceText);
		this->RestoreCursorToLocus(NewCursorLocus, NewVstSnippet);
		return true;
	}

	// Determine this is a function call or declaration
	// Use VerseAssist for this
	bool DetermineIfFunctionCall(const Verse::Vst::TNodePtr<Verse::Vst::Node>& NodeToCheck)
	{
		if (NodeToCheck->AccessParent() && NodeToCheck->AccessParent()->AccessParent())
		{
			const Vst::Node* ParentOfUserSelectedNode = NodeToCheck->GetParent();
			const Vst::Node* GrandparentOfUserSelectedNode = ParentOfUserSelectedNode->GetParent();

			// If the GreatGrandParent is a type spec, this is a function shows a return value and is thus a declaration rather than a Call
			if (ParentOfUserSelectedNode->IsA<Vst::Clause>() && GrandparentOfUserSelectedNode && GrandparentOfUserSelectedNode->IsA<Vst::PrePostCall>() &&
				(GrandparentOfUserSelectedNode->GetParent() && GrandparentOfUserSelectedNode->GetParent()->GetParent() && !GrandparentOfUserSelectedNode->GetParent()->IsA<Vst::TypeSpec>()))
			{
				return true;
			}
		}

		return false;
	}

	/*
	bool CheckForAuxDescendance( const Verse::Vst::TNodePtr<Verse::Vst::Node>& FromNode, int32 SearchDepth = -1) const
	{
		return CheckForAuxDescendance(FromNode, FromNode, SearchDepth);
	}

	bool CheckForAuxDescendance(const Verse::Vst::TNodePtr<Verse::Vst::Node>& OriginalNode, const Verse::Vst::TNodePtr<Verse::Vst::Node>& CurrentNode, int32 SearchDepth) const
	{
		if (SearchDepth == 0)
		{
			return false;
		}

		if (CurrentNode->AccessParent())
		{
			if (CurrentNode->AccessParent()->GetAux().IsValid())
			{
				for (Verse::Vst::TNodeRef<Verse::Vst::Node>& AuxChild : CurrentNode->AccessParent()->GetAux()->AccessChildren())
				{
					if (AuxChild->AccessChildren().Contains(OriginalNode))
					{
						return true;
					}
				}
			}

			if (CurrentNode->AccessParent()->GetAux() && CurrentNode->AccessParent()->GetAux()->GetChildren().Contains(OriginalNode))
			{
				return true;
			}
			else
			{
				return CheckForAuxDescendance(OriginalNode, CurrentNode->AccessParent()->GetSharedSelf(), SearchDepth - 1);
			}
		}
		else
		{
			return false;
		}
	}
	*/

	EPasteTextOptions DeterminePasteTextType() const
	{
		const FVplCursorLocation::EInterlineSelection InterlineSelection = this->CursorLoc.InterlineSelection;
		if (InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
		{
			return EPasteTextOptions::Append;
		}

		const Verse::Vst::TNodeRef<Verse::Vst::Node>& SelectedVstNode = this->CursorLoc.Tile->GetVstNode();
		const Verse::Vst::Node* Parent = SelectedVstNode->AccessParent();

		// Appending to function declaration, as this is the only time you would be pasting into a prepost call
		if (SelectedVstNode->IsA<Vst::PrePostCall>() && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
		{
			return EPasteTextOptions::Append;
		}

		// TODO We need the locus of attributes to include its "<>" brackets, which should remove the need for this speical case.
		// else if (CheckForAuxDescendance(SelectedVstNode))
		//{
		//	return EPasteTextOptions::Append;
		//}

		if (SelectedVstNode.IsValid() && Parent)
		{
			// List of things always appended too...
			// TODO: This could be data stored in NodeDecls.inl
			if (InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline || Parent->IsA<Vst::BinaryOpMulDivInfix>() || Parent->IsA<Vst::BinaryOpAddSub>() || Parent->IsA<Vst::BinaryOpLogicalAnd>() ||
				Parent->IsA<Vst::BinaryOpLogicalOr>())
			{
				return EPasteTextOptions::Append;
			}

			// If we are Dotting off something, we are appending
			if (CursorLoc.Tile->HasDot() && InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
			{
				return EPasteTextOptions::Append;
			}

			// NOTE: (YiLiangSiew) If I am on an identifier itself, we assume we want to replace the name of the
			// identifier with whatever we're trying to paste in.

			// TODO: Futher UX discussion to be had here about when we want to allow paste over things...
			// For now this is very helpful.
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeSelected = this->CursorLoc.Tile->GetVstNode();
			if (VstNodeSelected->IsA<Verse::Vst::Identifier>() || VstNodeSelected->IsA<Verse::Vst::Placeholder>() || VstNodeSelected->IsA<Verse::Vst::IntLiteral>() || VstNodeSelected->IsA<Verse::Vst::FloatLiteral>() ||
				VstNodeSelected->IsA<Verse::Vst::CharLiteral>() || VstNodeSelected->IsA<Verse::Vst::StringLiteral>() || VstNodeSelected->IsA<Verse::Vst::PathLiteral>() || VstNodeSelected->IsA<Verse::Vst::FlowIf>())
			{
				return EPasteTextOptions::Replace;
			}
		}

		// TODO: Rather than prepend being the fall through case, cases for prepends should be identified
		return EPasteTextOptions::Prepend;
	}

	// NOTE: (YiLiangSiew) This callback is executed on the system paste shortcut.
	void Paste() override
	{
		FString FStrToPaste = "";
		FPlatformApplicationMisc::ClipboardPaste(FStrToPaste);
		CUTF8String TextToPaste = FULangConversionUtils::FStringToULangStr(FStrToPaste);
		if (TextToPaste.IsEmpty())
		{
			TextToPaste = Clipboard.Text;
		}
		const EPasteTextOptions PasteType = this->DeterminePasteTextType();
		this->PasteText(TextToPaste, PasteType);
	}

	FReply PickSelectedTile() override
	{
		if (OnTilePicked.IsBound())
		{
			const bool bIsInterlineAndOpensNoScope =
				Program.Lines.Num() != 0 && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline && Program.Lines[FMath::Min(CursorLoc.GetLineIndex() + 1, Program.Lines.Num() - 1)]->GetScopesOpened().Num() == 0;
			return OnTilePicked.Execute(CursorLoc.Tile, CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline);
		}
		else
		{
			return FReply::Unhandled();
		}
	}

	bool IsEditMode() override
	{
		return bEditMode;
	}

	void SetEditMode(bool Mode) override
	{
		bEditMode = Mode;
	}

	bool ExecuteCommandWithName(const FString& CommandId) override
	{
		const TSharedPtr<const FUICommandInfo> CommandInfo = this->GetCommandInfoWithName(CommandId);
		if (!CommandInfo.IsValid())
		{
			return false;
		}
		return this->CommandList->TryExecuteAction(CommandInfo.ToSharedRef());
	}

	TSharedPtr<const FUICommandInfo> GetCommandInfoWithName(const FString& CommandId) override
	{
		const VplUICommands& Commands = VplUICommands::Get();
		for (const TPair<TArray<TSharedPtr<FUICommandInfo>>, int32>& CommandPair : Commands.Commands)
		{
			const TArray<TSharedPtr<FUICommandInfo>>& UICommandInfos = CommandPair.Key;
			for (const TSharedPtr<const FUICommandInfo> UICommand : UICommandInfos)
			{
				if (!UICommand.IsValid())
				{
					continue;
				}

				if (UICommand->GetCommandName().ToString() == CommandId)
				{
					return UICommand;
				}
			}
		}
		return nullptr;
	}

	virtual void SetAnimationsOn(const bool Setting) override
	{
		bShowDebugAnimations = Setting;
	}

	virtual TSharedPtr<SWidget> GetActionMenu() override
	{
		if (!ActionMenu)
		{
			InitActionMenu();
		}
		return ActionMenu;
	}

	void ToggleActionMenu() override
	{
		if (bIsTileMenu)
		{
			TSharedPtr<SWidget> OtherActionMenu = Host.Pin()->GetOuterHost()->GetVplWidget()->GetActionMenu();
			if (OtherActionMenu)
			{
				if (OtherActionMenu->GetVisibility() == EVisibility::Hidden)
				{
					OtherActionMenu->SetVisibility(EVisibility::Visible);
				}
				else
				{
					OtherActionMenu->SetVisibility(EVisibility::Hidden);
				}
			}
		}
		else
		{
			bEnableActionMenu = !bEnableActionMenu;
			if (!ActionMenu)
			{
				InitActionMenu();
			}

			if (ActionMenu->GetVisibility() == EVisibility::Hidden)
			{
				ActionMenu->SetVisibility(EVisibility::Visible);
			}
			else
			{
				ActionMenu->SetVisibility(EVisibility::Hidden);
			}
		}
	}

	const EInsertionMode GetCurrentInsertionMode() override
	{
		if (this->CursorLoc.Tile == nullptr || this->CursorLoc.Tile->GetVstNode() == nullptr)
		{
			return EInsertionMode::Disabled;
		}
		Vst::TNodeRef<FVstNode> Node = CursorLoc.Tile->GetVstNode();
		const Vst::Node* Parent = CursorLoc.Tile->GetVstNode()->GetParent();
		ETileSkin NodeTileSkin = CursorLoc.Tile->TileSkin;

		using ClauseTag = Vst::FlowIf::ClauseTag;
		using EOp = Vst::Assignment::EOp;
		if (CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode && CursorLoc.Tile.IsValid() && PointingAtFunctionParamInsertionPoint(CursorLoc.Tile->GetVstNode()))
		{
			return EInsertionMode::ParameterInsertion;
		}
		else if (bEditMode)
		{
			return EInsertionMode::Edit;
		}
		else if (const bool DisabledFlowIfActions = (Node->IsA<Vst::Clause>() && Node->GetTag<ClauseTag>() == ClauseTag::else_body) && NodeTileSkin == ETileSkin::DefaultText)
		{
			return EInsertionMode::Disabled;
		}
		else if (const bool IsAssignment = Node->GetElementType() == Vst::NodeType::Assignment && NodeTileSkin == ETileSkin::DefaultText)
		{
			return EInsertionMode::Disabled;
		}
		else if (const bool IsFlowIfSelection = NodeTileSkin != ETileSkin::ScopeCloseTile && NodeTileSkin != ETileSkin::ScopedConditional &&
												(Node->IsA<Vst::FlowIf>() || (Node->IsA<Vst::Clause>() && Node->GetParent() && Node->GetParent()->IsA<Verse::Vst::FlowIf>() && Node->GetTag<ClauseTag>() != ClauseTag::else_body)))
		{
			return EInsertionMode::FlowIfMenu;
		}
		else if (const bool ComparisonMenu = Node->IsA<Vst::BinaryOpCompare>() && NodeTileSkin != ETileSkin::DefaultTile)
		{
			return EInsertionMode::ComparisonMenu;
		}
		else if (const bool MathMenu = Node->IsA<Vst::Operator>() && Parent && (Parent->IsA<Vst::BinaryOpAddSub>() || Parent->IsA<Vst::BinaryOpMulDivInfix>()))
		{
			return EInsertionMode::MathMenu;
		}
		else if (const bool MathAssignmentMenu = Node->IsA<Vst::Assignment>() && Node->GetChildren().Last()->GetTag<EOp>() != EOp::assign && NodeTileSkin != ETileSkin::DefaultTile)
		{
			return EInsertionMode::MathAssignmentMenu;
		}
		else if (const bool LogicMenu = (Node->IsA<Vst::BinaryOpLogicalAnd>() || Node->IsA<Vst::BinaryOpLogicalOr>()) && NodeTileSkin != ETileSkin::DefaultTile)
		{
			return EInsertionMode::LogicMenu;
		}

		return EInsertionMode::Standard;
	}

	void Select(const bool bEdit = false)
	{
		// TODO: (YiLiangSiew) This needs to be deprecated at some point and consolidate the logic for deciding
		// what kind of insertion it is. Even if we need special casing, this is difficult to follow the flow for.
		if (this->CursorLoc.Tile == nullptr || this->CursorLoc.Tile->GetVstNode() == nullptr)
		{
			OnError_CursorFeedback();
			return;
		}
		this->bEditMode = bEdit;
		const EInsertionMode Mode = this->GetCurrentInsertionMode();	// checks node and tile for validity
		CSnippetView* CursorSnippet = &this->TextToTile_Preview;
		check(CursorSnippet != nullptr);
		// Make Selection Twitch
		const FTileLoc FirstTile{this->CursorLoc.Line, this->CursorLoc.Tile};
		if (this->CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode && Mode != EInsertionMode::ParameterInsertion)
		{
			const FTileRange* Range = CursorSnippet->VstToTile.Find(CursorLoc.Tile->GetVstNode());
			if (Range != nullptr)
			{
				const FVplAnimation TwitchAnim = FVplAnimation(.2f, *Range, CursorSnippet).RenderScaleStart(FVector2D(0.8f, 0.8f));
				this->PlayAnim(MakeShared<FVplAnimation>(TwitchAnim));
			}
		}

		switch (Mode)
		{
			case EInsertionMode::ComparisonMenu:
			{
				FSlateApplication::Get().PushMenu(
					AsShared(), FWidgetPath(), MakeComparisonOperatorsMenu(), this->GetTickSpaceGeometry().LocalToAbsolute(FVector2f(CursorRenderLoc - DerivedScrollOffset)), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			}
			break;

			case EInsertionMode::Disabled:
			{
				OnError_CursorFeedback();
			}
			break;

			case EInsertionMode::Edit:
			{
				if (EditNodeCheck(CursorLoc.Tile->GetVstNode()))
				{
					PickSelectedTile();
				}
			}
			break;

			case EInsertionMode::FlowIfMenu:
			{
				FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), MakeIfFlowMenu(), this->GetTickSpaceGeometry().LocalToAbsolute(FVector2f(CursorRenderLoc - DerivedScrollOffset)), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			}
			break;

			case EInsertionMode::LogicMenu:
			{
				FSlateApplication::Get().PushMenu(
					AsShared(), FWidgetPath(), MakeLogicalOperatorsMenu(), this->GetTickSpaceGeometry().LocalToAbsolute(FVector2f(CursorRenderLoc - DerivedScrollOffset)), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			}
			break;

			case EInsertionMode::MathAssignmentMenu:
			{
				FSlateApplication::Get().PushMenu(
					AsShared(), FWidgetPath(), MakeMathAssignmentOperatorsMenu(), this->GetTickSpaceGeometry().LocalToAbsolute(FVector2f(CursorRenderLoc - DerivedScrollOffset)), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			}
			break;

			case EInsertionMode::MathMenu:
			{
				FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), MakeMathOperatorsMenu(), this->GetTickSpaceGeometry().LocalToAbsolute(FVector2f(CursorRenderLoc - DerivedScrollOffset)), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			}
			break;

			case EInsertionMode::ParameterInsertion:
			{
				PasteText("stub{UnnamedParameter}:stub{ type }", EPasteTextOptions::Append);
				MoveCursor(CursorLoc.Tile->GetVstNode(), false);
				MoveCursor(ECursorMoveDirection::Right);
				MoveCursor(ECursorMoveDirection::Right);
				MoveCursor(ECursorMoveDirection::Right);
				return;
			}

			case EInsertionMode::Standard:
			{
				PickSelectedTile();
			}
			break;

			default:
				break;
		}
	}

	TSharedRef<SWidget> MakeLogicalOperatorsMenu()
	{
		const bool bCloseAfterSelection = true;
		const bool bCloseSelfOnly = false;
		const Vst::TNodeRef<Vst::Node> LogicalOperatorNode = CursorLoc.Tile->GetVstNode();
		FMenuBuilder MenuBuilder(bCloseAfterSelection, NULL, TSharedPtr<FExtender>(), bCloseSelfOnly, &FCoreStyle::Get());
		{
			MenuBuilder.BeginSection("Math Logical Operators", LOCTEXT("LogicalOperators", "Logical Operators"));
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("And (&&)", "And (&&)"), LOCTEXT("And (&&) Tooltip", "And (&&) operator."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetLogicalOp, LogicalOperatorNode, Vst::NodeType::BinaryOpLogicalAnd), FCanExecuteAction::CreateSP(this, &SVplWidget::CanMakeAnd, LogicalOperatorNode)));
				MenuBuilder.AddMenuEntry(LOCTEXT("Or (||)", "Or (||)"), LOCTEXT("Or (||) Tooltip", "Or (||) operator."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetLogicalOp, LogicalOperatorNode, Vst::NodeType::BinaryOpLogicalOr), FCanExecuteAction::CreateSP(this, &SVplWidget::CanMakeOr, LogicalOperatorNode)));
			}
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	bool CanMakeAnd(const Vst::TNodeRef<Vst::Node> LogicalOperatorNode)
	{
		return LogicalOperatorNode->IsA<Vst::BinaryOpLogicalOr>();
	}

	bool CanMakeOr(const Vst::TNodeRef<Vst::Node> LogicalOperatorNode)
	{
		return LogicalOperatorNode->IsA<Vst::BinaryOpLogicalAnd>();
	}

	void SetLogicalOp(const Vst::TNodeRef<Vst::Node> LogicNode, Vst::NodeType InOp)
	{
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet == nullptr)
		{
			return;
		}
		if (InOp == Vst::NodeType::BinaryOpLogicalAnd)
		{
			this->PasteText("and", EPasteTextOptions::Replace);
		}
		else if (InOp == Vst::NodeType::BinaryOpLogicalOr)
		{
			this->PasteText("or", EPasteTextOptions::Replace);
		}
	}

	TSharedRef<SWidget> MakeMathAssignmentOperatorsMenu()
	{
		const bool bCloseAfterSelection = true;
		const bool bCloseSelfOnly = false;
		const Vst::TNodeRef<Vst::Node> AssignmentNode = CursorLoc.Tile->GetVstNode();
		FMenuBuilder MenuBuilder(bCloseAfterSelection, NULL, TSharedPtr<FExtender>(), bCloseSelfOnly, &FCoreStyle::Get());
		{
			MenuBuilder.BeginSection("Math Assignment Operators", LOCTEXT("MathAssignmentOperators", "Math Assignment Operators"));
			{
				MenuBuilder.AddMenuEntry(
					LOCTEXT("AssignmentAddition", "+="), LOCTEXT("AssignmentAdditionTooltip", "Addition (+=) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathAssigmentOp, AssignmentNode, Vst::Assignment::EOp::addAssign)));
				MenuBuilder.AddMenuEntry(
					LOCTEXT("AssignmentSubtraction", "-="), LOCTEXT("AssignmentSubtractionTooltip", "Subtraction (-=) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathAssigmentOp, AssignmentNode, Vst::Assignment::EOp::subAssign)));
				MenuBuilder.AddMenuEntry(LOCTEXT("AssignmentMultiplication", "*="), LOCTEXT("AssignmentMultiplicationTooltip", "Multiplication (*=) operator."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathAssigmentOp, AssignmentNode, Vst::Assignment::EOp::mulAssign)));
				MenuBuilder.AddMenuEntry(
					LOCTEXT("AssignmentDivision", "/="), LOCTEXT("AssignmentDivisionTooltip", "Division (/=) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathAssigmentOp, AssignmentNode, Vst::Assignment::EOp::divAssign)));
			}
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	void SetMathAssigmentOp(const Vst::TNodeRef<Vst::Node> AssignmentNode, Vst::Assignment::EOp InOp)
	{
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet == nullptr)
		{
			return;
		}
		switch (InOp)
		{
			case Vst::Assignment::EOp::addAssign:
				this->PasteText("+=", EPasteTextOptions::Replace);
				break;
			case Vst::Assignment::EOp::assign:
				this->PasteText("=", EPasteTextOptions::Replace);
				break;
			case Vst::Assignment::EOp::divAssign:
				this->PasteText("/=", EPasteTextOptions::Replace);
				break;
			case Vst::Assignment::EOp::mulAssign:
				this->PasteText("*=", EPasteTextOptions::Replace);
				break;
			case Vst::Assignment::EOp::subAssign:
				this->PasteText("-=", EPasteTextOptions::Replace);
				break;
			default:
				break;
		}
	}

	TSharedRef<SWidget> MakeMathOperatorsMenu()
	{
		const bool bCloseAfterSelection = true;
		const bool bCloseSelfOnly = false;
		const Vst::TNodeRef<Vst::Node> MathOpNode = CursorLoc.Tile->GetVstNode();
		FMenuBuilder MenuBuilder(bCloseAfterSelection, NULL, TSharedPtr<FExtender>(), bCloseSelfOnly, &FCoreStyle::Get());
		{
			MenuBuilder.BeginSection("Math Operators", LOCTEXT("MathOperators", "Math Operators"));
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("Insert", "Insert"), LOCTEXT("InsertTooltip", "Insert another operand previous to this one."), FSlateIcon(),
					FUIAction(
						// jcotton: couldn't figure out how to bind this properly using CreateSP with a FReply.... used lambda to substitute
						FExecuteAction::CreateLambda([&]() { PickSelectedTile(); })));
				MenuBuilder.AddMenuEntry(LOCTEXT("Addition", "+"), LOCTEXT("AdditionTooltip", "Addition (+) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathOp, MathOpNode, CUTF8String("+"))));
				MenuBuilder.AddMenuEntry(LOCTEXT("Subtraction", "-"), LOCTEXT("SubtractionTooltip", "Subtraction (-) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathOp, MathOpNode, CUTF8String("-"))));
				MenuBuilder.AddMenuEntry(LOCTEXT("Multiplication", "*"), LOCTEXT("MultiplicationTooltip", "Multiplication (*) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathOp, MathOpNode, CUTF8String("*"))));
				MenuBuilder.AddMenuEntry(LOCTEXT("Division", "/"), LOCTEXT("DivisionTooltip", "Division (/) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetMathOp, MathOpNode, CUTF8String("/"))));
			}
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	void SetMathOp(const Vst::TNodeRef<Vst::Node> MathOpNode, CUTF8String InOp)
	{
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet == nullptr)
		{
			return;
		}
		this->PasteText(InOp, EPasteTextOptions::Replace);
	}

	TSharedRef<SWidget> MakeComparisonOperatorsMenu()
	{
		const bool bCloseAfterSelection = true;
		const bool bCloseSelfOnly = false;
		const Vst::TNodeRef<Vst::Node> BinaryCompareNode = CursorLoc.Tile->GetVstNode().As<Vst::BinaryOpCompare>();
		FMenuBuilder MenuBuilder(bCloseAfterSelection, NULL, TSharedPtr<FExtender>(), bCloseSelfOnly, &FCoreStyle::Get());
		{
			MenuBuilder.BeginSection("Comparison Operators", LOCTEXT("ComparisonOperators", "Comparison Operators"));
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("InsertEq", "="), LOCTEXT("InsertEqTooltip", "Equal (=) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetCompareOp, BinaryCompareNode, Vst::BinaryOpCompare::op::eq)));
				MenuBuilder.AddMenuEntry(
					LOCTEXT("InsertNotEq", "!="), LOCTEXT("InsertNotEqTooltip", "NotEqual (!=) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetCompareOp, BinaryCompareNode, Vst::BinaryOpCompare::op::noteq)));
				MenuBuilder.AddMenuEntry(
					LOCTEXT("InsertLessThan", "<"), LOCTEXT("InsertLessThanTooltip", "Less-Than (<) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetCompareOp, BinaryCompareNode, Vst::BinaryOpCompare::op::lt)));
				MenuBuilder.AddMenuEntry(
					LOCTEXT("InsertLessThanEq", "<="), LOCTEXT("InsertLessThanEqTooltip", "Less-Than-Eq (<=) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetCompareOp, BinaryCompareNode, Vst::BinaryOpCompare::op::lteq)));
				MenuBuilder.AddMenuEntry(
					LOCTEXT("InsertGreaterThan", ">"), LOCTEXT("InsertGreaterThanTooltip", "Greater-Than (>) operator."), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetCompareOp, BinaryCompareNode, Vst::BinaryOpCompare::op::gt)));
				MenuBuilder.AddMenuEntry(LOCTEXT("InsertGreaterThanEq", ">="), LOCTEXT("InsertGreaterThanEqTooltip", "Greater-Than-Eq (>=) operator."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::SetCompareOp, BinaryCompareNode, Vst::BinaryOpCompare::op::gteq)));
			}
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	void SetCompareOp(const Vst::TNodeRef<Vst::Node> Node, Vst::BinaryOpCompare::op Op)
	{
		const Vst::TNodeRef<Vst::Node> ChildNode = Node->GetChildren().Last();
		SPathToNode PathToNode;
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet == nullptr)
		{
			return;
		}
		switch (Op)
		{
		case Vst::BinaryOpCompare::op::eq:
			this->PasteText("=", EPasteTextOptions::Replace);
			break;
		case Vst::BinaryOpCompare::op::gt:
			this->PasteText(">", EPasteTextOptions::Replace);
			break;
		case Vst::BinaryOpCompare::op::gteq:
			this->PasteText(">=", EPasteTextOptions::Replace);
			break;
		case Vst::BinaryOpCompare::op::lt:
			this->PasteText("<", EPasteTextOptions::Replace);
			break;
		case Vst::BinaryOpCompare::op::lteq:
			this->PasteText("<=", EPasteTextOptions::Replace);
			break;
		case Vst::BinaryOpCompare::op::noteq:
			this->PasteText("<>", EPasteTextOptions::Replace);
			break;
		default:
			break;
		}
	}

	TSharedRef<SWidget> MakeIfFlowMenu()
	{
		Vst::TNodeRef<Vst::Node> Node = CursorLoc.Tile->GetVstNode();

		const bool bCloseAfterSelection = true;
		const bool bCloseSelfOnly = false;
		FMenuBuilder MenuBuilder(bCloseAfterSelection, NULL, TSharedPtr<FExtender>(), bCloseSelfOnly, &FCoreStyle::Get());
		{
			MenuBuilder.BeginSection("FlowIfOptions", LOCTEXT("FlowIfOptionsHeading", "FlowIf Actions"));
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("AddElse", "Else"), LOCTEXT("AddElseTooltip", "Appends an 'Else' statement to the current FlowIf."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::AppendElse, Node, CUTF8String("")), FCanExecuteAction::CreateSP(this, &SVplWidget::CanAppendElse, Node)));

				MenuBuilder.AddMenuEntry(LOCTEXT("AddThen", "Then"), LOCTEXT("AddThenTooltip", "Adds a 'Then' body to a FlowIf wihtout one."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateSP(this, &SVplWidget::AppendThen, Node, CUTF8String("")), FCanExecuteAction::CreateSP(this, &SVplWidget::CanAppendThen, Node)));
			}
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	bool CanAppendThen(const Vst::TNodeRef<Vst::Node> Node) const
	{
		const Vst::TNodeRef<Vst::Node> FlowIfNode = Node->IsA<Vst::FlowIf>() ? Node : Node->AccessParent()->GetSharedSelf();
		return (Node->IsA<Vst::FlowIf>() || (Node->IsA<Vst::Clause>() && Node->GetParent() && Node->GetParent()->IsA<Vst::FlowIf>())) && FlowIfNode->GetChildCount() == 2;
	}

	void AppendThen(const Vst::TNodeRef<Vst::Node> Node, const CUTF8String ThenText = "")
	{
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet == nullptr)
		{
			return;
		}
		this->PasteText(ThenText, EPasteTextOptions::Append);
	}

	bool CanAppendElse(const Vst::TNodeRef<Vst::Node> Node) const
	{
		using ClauseTag = Verse::Vst::FlowIf::ClauseTag;
		const Vst::TNodeRef<Vst::Node> FlowIfNode = Node->IsA<Vst::FlowIf>() ? Node : Node->AccessParent()->GetSharedSelf();
		return (Node->IsA<Vst::FlowIf>() || (Node->IsA<Vst::Clause>() && Node->GetParent() && Node->GetParent()->IsA<Vst::FlowIf>())) && FlowIfNode->GetChildren().Last()->GetTag<ClauseTag>() != ClauseTag::else_body;
	}

	void AppendElse(const Vst::TNodeRef<Vst::Node> Node, const CUTF8String ElseText = "")
	{
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet == nullptr)
		{
			return;
		}
		this->PasteText(ElseText, EPasteTextOptions::Append);
	}

	/// @deprecated This should not be used to block editing; the tile should know what interactions are/aren't allowed.
	bool EditNodeCheck(const Verse::Vst::TNodeRef<Verse::Vst::Node> Node) override
	{
		if (!bEditMode)
		{
			return false;
		}
		if (Node->HasParent() && Node->GetParent()->IsA<Verse::Vst::PrePostCall>())
		{
			// Error on attempting to edit lone pointer and optional tiles
			using Op = Verse::Vst::PrePostCall::Op;
			if (Node->IsA<Verse::Vst::Clause>())
			{
				if (Node->GetTag<Op>() == Op::Pointer || Node->GetTag<Op>() == Op::Option)
				{
					OnError_CursorFeedback();
					return false;
				}
			}
		}
		// TODO: (jcotton) disabled editing on clauses as rendering them in the NTM is not worth immediate work 2022/01/19 (Aux nodes will need this)
		if (Node->IsA<Verse::Vst::Clause>())
		{
			OnError_CursorFeedback();
			return false;
		}

		return true;
	}

	virtual FNavigationReply OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent) override
	{
		if (RequestNav(InNavigationEvent))
		{
			return FNavigationReply::Stop();
		}
		return FNavigationReply::Escape();
	}

	EActiveTimerReturnType ThumbstickRepeater(double InCurrentTime, float InDeltaTime, double StartTime)
	{
		float AnimLen = FMath::Lerp(MaxRepeatTime, MinRepeatTime, FMath::Clamp((RepeatCount - RepeatsBeforeTimeChange) / (float) RepeatsForMinTime, 0.0f, 1.0f));
		if (RepeatCount == 0)
		{
			AnimLen = DelayAfterFirstInteraction;
		}
		if (InCurrentTime > StartTime + AnimLen)
		{
			bInputAllowed = true;
			return EActiveTimerReturnType::Stop;
		}

		return EActiveTimerReturnType::Continue;
	}

	void MoveCursorAndStartRepeater(ECursorMoveDirection Direction)
	{
		MoveCursor(Direction);
		bInputAllowed = false;

		if (Direction == LastMove)
		{
			RepeatCount++;
		}
		else
		{
			RepeatCount = 0;
			LastMove = Direction;
		}

		double StartTime = FSlateApplication::Get().GetCurrentTime();
		if (ThumbstickRepeaterTimer.IsValid())
		{
			UnRegisterActiveTimer(ThumbstickRepeaterTimer.ToSharedRef());
		}
		ThumbstickRepeaterTimer = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateRaw(this, &SVplWidget::ThumbstickRepeater, StartTime));
	}

	virtual FReply OnAnalogValueChanged(const FGeometry& MyGeometry, const FAnalogInputEvent& InAnalogInputEvent) override
	{
		const FKey KeyPressed = InAnalogInputEvent.GetKey();

		if (KeyPressed == EKeys::Gamepad_LeftX)
		{
			CachedThumbstickValue_X = InAnalogInputEvent.GetAnalogValue();
		}
		else if (KeyPressed == EKeys::Gamepad_LeftY)
		{
			CachedThumbstickValue_Y = InAnalogInputEvent.GetAnalogValue();
		}

		const float Polar = FMath::Atan2(CachedThumbstickValue_Y, CachedThumbstickValue_X);
		const float DeadZone = .55f;
		const bool bPassesDeadzoneTest = FMath::Abs(CachedThumbstickValue_X) < DeadZone && FMath::Abs(CachedThumbstickValue_Y) < DeadZone;

		if (bPassesDeadzoneTest)
		{
			bInputAllowed = true;
			RepeatCount = 0;
			LastMove = ECursorMoveDirection::Refresh;
			return FReply::Handled();
		}

		if (!bInputAllowed)
		{
			return FReply::Handled();
		}

		float DeadZoneAngle = (PI / 8.0f) * 1.3f;
		if (Polar < PI / 2.0f + DeadZoneAngle && Polar > PI / 2.0f - DeadZoneAngle)
		{
			MoveCursorAndStartRepeater(ECursorMoveDirection::Up);
		}
		else if (Polar < -PI / 2.0f + DeadZoneAngle && Polar > -PI / 2.0f - DeadZoneAngle)
		{
			MoveCursorAndStartRepeater(ECursorMoveDirection::Down);
		}
		else if (Polar > PI - DeadZoneAngle || Polar < -PI + DeadZoneAngle)
		{
			MoveCursorAndStartRepeater(ECursorMoveDirection::Left);
		}
		else if (Polar < DeadZoneAngle || Polar < -DeadZoneAngle)
		{
			MoveCursorAndStartRepeater(ECursorMoveDirection::Right);
		}

		return FReply::Handled();
	}

	FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override
	{
		if (ThumbstickRepeaterTimer.IsValid())
		{
			UnRegisterActiveTimer(ThumbstickRepeaterTimer.ToSharedRef());
		}
		bInputAllowed = true;

		return Host.Pin()->FocusSearchBox();
	}

	EActiveTimerReturnType HoldToExpandActionMenu(double InCurrentTime, float InDeltaTime, double StartTime)
	{
		const float HoldAnimTime = .4f;

		if (InCurrentTime - StartTime > HoldAnimTime)
		{
			InitActionMenu(ToggleExpandedMenu ^= true);
			HoldControlTimer = nullptr;
			HoldToExpandActionMenuAnimPercent = 0.0f;
			return EActiveTimerReturnType::Stop;
		}
		HoldToExpandActionMenuAnimPercent = ((float) (InCurrentTime - StartTime)) / HoldAnimTime;

		return EActiveTimerReturnType::Continue;
	}

	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		const FKey PressedKey = InKeyEvent.GetKey();

		if (PressedKey == EKeys::LeftControl || PressedKey == EKeys::RightControl)
		{
			if (HoldControlTimer.IsValid())
			{
				UnRegisterActiveTimer(HoldControlTimer.ToSharedRef());
				HoldControlTimer = nullptr;
				HoldToExpandActionMenuAnimPercent = 0.0f;
				return FReply::Handled();
			}
		}

		return FReply::Unhandled();
	}

	CSnippetView* DeriveCursorSnippetFromCursorLoc()
	{
		CSnippetView* CursorSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
		if (CursorSnippet)
		{
			RebuildViewAndUpdateCursor(*CursorSnippet);
		}
		return CursorSnippet;
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		if (CommandList->ProcessCommandBindings(InKeyEvent))
		{
			return FReply::Handled();
		}

		const FKey PressedKey = InKeyEvent.GetKey();
		const FModifierKeysState& ModifiersState = InKeyEvent.GetModifierKeys();
		const bool bIsShiftDown = ModifiersState.IsShiftDown();
		const bool bIsControlDown = ModifiersState.IsControlDown();
		const bool bIsAltDown = ModifiersState.IsAltDown();
		if (PressedKey == EKeys::LeftControl || PressedKey == EKeys::RightControl)
		{
			if (HoldControlTimer.IsValid())
			{
				return FReply::Handled();
			}
			double StartTime = FSlateApplication::Get().GetCurrentTime();
			HoldControlTimer = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateRaw(this, &SVplWidget::HoldToExpandActionMenu, StartTime));
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	void AnimateMatchingTiles(const Vst::TNodeRef<Vst::Node> CurrNode, const CUTF8String& SourceText, CSnippetView* OwningSnippet, const bool bAnimateIn)
	{
		if (CurrNode->IsA<Vst::Identifier>())
		{
			const Vst::Identifier& AsIdentifier = CurrNode->As<Vst::Identifier>();
			if (AsIdentifier.GetSourceText() == SourceText)
			{
				FTileRange* AnimRange = OwningSnippet->VstToTile.Find(CurrNode);

				if (bAnimateIn)
				{
					if (AnimRange)
					{
						FVplAnimation Anim = FVplAnimation(.2f, *AnimRange, OwningSnippet).AnimateRecursively(false).OverrideColor(FVplThemeManager::Get()->AnimFlash).bHeatUp(true).bReverse(false);
						auto This = (SVplWidget*) (this);
						This->PlayAnim(MakeShared<FVplAnimation>(Anim));
					}
					return;
				}
				else
				{
					if (AnimRange)
					{
						FVplAnimation Anim = FVplAnimation(.2f, *AnimRange, OwningSnippet).AnimateRecursively(false).OverrideColor(FVplThemeManager::Get()->AnimFlash).bHeatUp(true).bReverse(true);
						auto This = (SVplWidget*) (this);
						This->PlayAnim(MakeShared<FVplAnimation>(Anim));
					}
					return;
				}
			}
		}
		const int32 NumTiles = CurrNode->AccessChildren().Num();

		for (int32 i = 0; i < NumTiles; i += 1)
		{
			auto Tile = CurrNode->AccessChildren()[i];
			AnimateMatchingTiles(Tile, SourceText, OwningSnippet, bAnimateIn);
		}
	}

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
	{
		bool bNeedsRecomputeLayout = false;
		bool bNeedsScrollWindowUpdate = false;
		if (LastDPIScale != AllottedGeometry.Scale)
		{
			LastDPIScale = AllottedGeometry.Scale;
			bNeedsRecomputeLayout = true;
		}
		if (LastLocalWidgetSize != FVector2D(AllottedGeometry.GetLocalSize()))
		{
			LastLocalWidgetSize = FVector2D(AllottedGeometry.GetLocalSize());
			bNeedsScrollWindowUpdate = true;
		}
		if (bNeedsRecomputeLayout)
		{
			Program.RecomputeLayout(LastDPIScale);
			TextToTile_Preview.RecomputeLayout(LastDPIScale);
		}
		if (bNeedsScrollWindowUpdate)
		{
			// The easiest way to update all the things about
			// the view is to scroll to where we already are.
			SetTargetScrollOffset(TargetScrollOffset);
		}

		bool doReset = false;
		if (!HoveredLoc.Tile.IsValid() || (LastAnimatedTileHover.IsValid() && LastAnimatedTileHover.Pin()->GetVstNode() != HoveredLoc.Tile->GetVstNode()))
		{
			// TODO: (YiLiangSiew) Come back to this HACK, because I need to understand how the animation system works before I can decide what the best solve is.
			if (LastAnimatedTileHover.IsValid() && LastAnimatedTileHover.Pin()->GetVstNode() != nullptr && LastAnimatedTileHover.Pin()->GetVstNode()->GetMappedAstNode() != nullptr)
			{
				// exclude node types here
				Vst::TNodeRef<FVstNode> Node = LastAnimatedTileHover.Pin()->GetVstNode();
				if (CSnippetView* OwningSnippet = FindMutableSnippetViewForTile(LastAnimatedTileHover.Pin().ToSharedRef()))
				{
					FTileRange* Range = OwningSnippet->VstToTile.Find(Node);

					if (ensureMsgf(Range, TEXT("This should never be null, there may be an issue in TileGen")))
					{
						FVplAnimation Anim = FVplAnimation(.2f, *Range, OwningSnippet).AnimateRecursively(false).OverrideColor(FVplThemeManager::Get()->AnimFlash).bHeatUp(true).bReverse(false);
						auto This = (SVplWidget*) (this);
						This->PlayAnim(MakeShared<FVplAnimation>(Anim));
					}
					if (Node->IsA<Vst::Identifier>() && OwningSnippet->Lines.IsValidIndex(0))
					{
						const Vst::Identifier& AsIdentifier = Node->As<Vst::Identifier>();
						const CUTF8String& SourceText = AsIdentifier.GetSourceText();
						const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& aVST = OwningSnippet->GetVst();
						AnimateMatchingTiles(aVST, SourceText, OwningSnippet, true);
					}
				}
				LastAnimatedTileHover.Reset();
			}
		}

		if (HoveredLoc.Tile.IsValid())
		{
			if (!LastAnimatedTileHover.IsValid() || LastAnimatedTileHover.Pin()->GetVstNode() != HoveredLoc.Tile->GetVstNode())
			{
				if (HoveredLoc.Tile->IsGroup() || HoveredLoc.Tile->IsText())
				{
					if (HoveredLoc.Tile.IsValid())
					{
						// exclude node types here
						Vst::TNodeRef<FVstNode> Node = HoveredLoc.Tile->GetVstNode();
						if (CSnippetView* OwningSnippet = FindMutableSnippetViewForTile(HoveredLoc.Tile.ToSharedRef()))
						{
							FTileRange* Range = OwningSnippet->VstToTile.Find(Node);

							if (ensureMsgf(Range, TEXT("This should never be null, there may be an issue in TileGen")))
							{
								FVplAnimation Anim = FVplAnimation(.2f, *Range, OwningSnippet).AnimateRecursively(false).OverrideColor(FVplThemeManager::Get()->AnimFlash).bHeatUp(true).bReverse(true);

								this->PlayAnim(MakeShared<FVplAnimation>(Anim));
							}

							if (Node->IsA<Vst::Identifier>() && OwningSnippet->Lines.IsValidIndex(0))
							{
								const Vst::Identifier& AsIdentifier = Node->As<Vst::Identifier>();
								const CUTF8String& SourceText = AsIdentifier.GetSourceText();
								const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& aVST = OwningSnippet->GetVst();
								AnimateMatchingTiles(aVST, SourceText, OwningSnippet, false);
							}
						}
					}
				}
			}

			LastAnimatedTileHover = HoveredLoc.Tile;
		}
	}

	using FVplSlot = FSingleWidgetChildrenWithBasicLayoutSlot;

	virtual FChildren* GetChildren() override
	{
		return &ChildSlot;
	}
	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override
	{
		// Inline editing box
		if (ActionMenu.IsValid() && bEnableInlineEditing)
		{
			FVector2D AdjustedRenderPosition = ActionMenu_RenderPosition;
			AdjustedRenderPosition.Y -= DerivedScrollOffset.Y + 30.0f;
			AdjustedRenderPosition.X += 100.0f;
			ArrangedChildren.AddWidget(ActionMenu->GetVisibility(), AllottedGeometry.MakeChild(ActionMenu.ToSharedRef(), FVector2f(AdjustedRenderPosition), ActionMenu->GetDesiredSize()));
		}
		// Action Menu
		else if (ActionMenu.IsValid())
		{
			FVector2D AdjustedRenderPosition = ActionMenu_RenderPosition;
			if (CursorControlPolicy->IsInterLineNavable())
			{
				AdjustedRenderPosition = FVector2D(AllottedGeometry.GetLocalSize() - ActionMenu->GetDesiredSize() - FVector2f(15.0f, 15.0f));
			}

			ArrangedChildren.AddWidget(ActionMenu->GetVisibility(), AllottedGeometry.MakeChild(ActionMenu.ToSharedRef(), FVector2f(AdjustedRenderPosition), ActionMenu->GetDesiredSize()));
		}
	}
	static int32 FindLineAtOffset(const TArray<TSharedRef<FTileLine>>& Lines, float VerticalOffset)
	{
		return (Lines.Num() > 0) ? FindLineAtOffset(Lines, VerticalOffset, 0, Lines.Num() - 1) : INDEX_NONE;
	}
	static int32 FindLineAtOffset(const TArray<TSharedRef<FTileLine>>& Lines, float VerticalOffset, int32 LowerBound, int32 UpperBound)
	{
		const int32 Pivot = (UpperBound + LowerBound) / 2;
		const float BaselineAtPivot = Lines[Pivot]->GetBaseline();
		const float BaselineBeforePivot = Pivot - 1 >= 0 ? Lines[Pivot - 1]->GetBaseline() : 0.0f;
		// Binary search for large segments. When we hit a threshold, switch to linear.
		static const int32 LINEAR_SEARCH_THRESHOLD = 10;
		if ((UpperBound - LowerBound) < LINEAR_SEARCH_THRESHOLD)
		{
			for (int32 i = LowerBound; i <= UpperBound; ++i)
			{
				if (VerticalOffset <= Lines[i]->GetBaseline())
				{
					return FMath::Max(0, i);
				}
			}
			return INDEX_NONE;
		}
		else if (VerticalOffset > BaselineAtPivot)
		{
			return FindLineAtOffset(Lines, VerticalOffset, Pivot + 1, UpperBound);
		}
		else
		{
			return FindLineAtOffset(Lines, VerticalOffset, LowerBound, Pivot);
		}
	}

	/** @returns the line where we gave up */
	static void PaintScopes(const FVector2D WidgetSpaceOrigin, const TArray<TSharedRef<FTileLine>> Lines, const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffect,
		FVplCursorLocation CursorLoc, float LeftPadding)
	{
		auto PaintScope = [&](const TSharedRef<FTile> ScopeStart, const TSharedRef<FTile> ScopeEnd, int32 IndentLevel, int32 StartLine, int32 EndLine, int32 ScopesHighlighted, bool bHighlightLine)
		{
			// Calculate start and end points of this scope
			const float HalfWireThickness = 0.5f * CSnippetView::ScopeWireWidth;
			const float XCoord = WidgetSpaceOrigin.X + HalfWireThickness + IndentLevel * CSnippetView::LineIndent + CSnippetView::LineIndent + 5.0f;
			float Y0Coord = WidgetSpaceOrigin.Y + Lines[StartLine]->ComputeRootTileOffset_SnippetSpace().Y + ScopeStart->GetLocalPosition().Y + 20.0f;
			float Y1Coord = WidgetSpaceOrigin.Y + Lines[EndLine]->ComputeRootTileOffset_SnippetSpace().Y + ScopeEnd->GetLocalPosition().Y;
			if (bool IsAux = ScopeEnd->GetVstNode()->GetParent() && ScopeEnd->GetVstNode()->GetParent()->GetAux() == ScopeEnd->GetVstNode())
			{
				Y0Coord -= 4.5f;
				Y1Coord += 10.0f;
			}
			const FLinearColor& LineColor = FVplThemeManager::Get()->GetColorTripple(ScopeEnd->GetVstNode()).Border * FLinearColor(ScopeBrightness, ScopeBrightness, ScopeBrightness, 1.0f);

			// Draw Vertical Scope line
			FVector2f RenderOffset = FVector2f(LeftPadding, 0.0f);
			FVector2f EndpointRenderOffset = FVector2f(0.0f, -4.0f);

			const int32 NumScopesToHighlight = 2;
			const float HighlightStr = FMath::Clamp(1.0f - (float) ScopesHighlighted / (float) NumScopesToHighlight, 0.0f, 1.0f);
			const float HighlightScaler = bHighlightLine ? (HighlightStr * 3.0f + 1.0f) : 1.0f;

			TArray<FVector2f> ScopePoints = {FVector2f(XCoord, Y0Coord) + RenderOffset, FVector2f(XCoord, Y1Coord) + RenderOffset + EndpointRenderOffset + FVector2f(0.0f, -HighlightScaler / 2.0f)};
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), ScopePoints, ESlateDrawEffect::None, LineColor, true, CSnippetView::ScopeWireWidth * AllottedGeometry.Scale * HighlightScaler * .5f);
		};

		int32 ScopesHighlighted = 0;

		TArray<TPair<TWeakPtr<Verse::FTile>, int32>> ScopeStartStack;
		const int32 NumLines = Lines.Num();
		for (int32 LineIdx = 0; LineIdx < NumLines; LineIdx += 1)
		{
			// check if we have any scopes closed by this line
			if (ScopeStartStack.Num() > 0)
			{
				const TArray<TWeakPtr<Verse::FTile>>& ScopesClosed = Lines[LineIdx]->GetScopesClosed();
				if (ScopesClosed.Num() > 0)
				{
					constexpr int ScopeIdx = 0;
					// If the top of our stack matches the scope to close, render a line between the two nodes
					if (ScopesClosed[ScopeIdx].Pin()->GetVstNode() == ScopeStartStack.Top().Key.Pin()->GetVstNode())
					{
						int32 ScopeStartLine = ScopeStartStack.Top().Value;
						const bool bHighlightLine = CursorLoc.GetLineIndex() < LineIdx && CursorLoc.GetLineIndex() >= ScopeStartLine;
						PaintScope(ScopeStartStack.Top().Key.Pin().ToSharedRef(), ScopesClosed[ScopeIdx].Pin().ToSharedRef(), Lines[LineIdx]->GetIndentLevel() - 1, ScopeStartLine, LineIdx, ScopesHighlighted, bHighlightLine);
						ScopeStartStack.Pop();

						if (bHighlightLine)
						{
							ScopesHighlighted++;
						}
					}
					else
					{
						// TODO: (jcotton) purposefully make an extra scope open and see if this handles them better than previously
						ensureMsgf(false, TEXT("(jcotton) The scope stack has a scope open with no matching close. This shouldn't occur and most likely means an extra scope open has been created (extra scope closes have yet to occur as a bug). See "
											   "line VplSnippetView::NewLine() for a likely source of extra open scopes."));
						int32 BadOpenScopes = 0;
						for (int32 ScopeOpenIdx = (ScopeStartStack.Num() - 1); ScopeOpenIdx >= 0; ScopeOpenIdx--)
						{
							if (ScopesClosed[ScopeIdx].Pin()->GetVstNode() == ScopeStartStack[ScopeOpenIdx].Key.Pin()->GetVstNode())
							{
								PaintScope(ScopeStartStack[ScopeOpenIdx].Key.Pin().ToSharedRef(), ScopesClosed[ScopeIdx].Pin().ToSharedRef(), Lines[LineIdx]->GetIndentLevel() - 1, ScopeStartStack.Top().Value, LineIdx, ScopesHighlighted, false);
								break;
							}
							BadOpenScopes++;
						}

						// remove unmatched scopeOpens as they will no longer make sense to draw in the future (if they were legitimate they should have been inside the scope we are now drawing).
						// hopefully in the worse case scenario all OpenScopes are removed this will clear it for the next set of scopes which will then work.
						for (int32 i = 0; i < BadOpenScopes; i++)
						{
							ScopeStartStack.Pop();
						}
					}
				}
			}

			// TODO: (jcotton) build a more robust system that does not break ALL scopes if a single unintended open/close scope is created. Instead, have ensures to inform us of the issue*
			//  record if there are any scopes opening on this line
			const TArray<TWeakPtr<Verse::FTile>>& ScopesOpened = Lines[LineIdx]->GetScopesOpened();
			for (int32 ScopeIdx = 0; ScopeIdx < ScopesOpened.Num(); ScopeIdx++)
			{
				// only add the scope open, if it has not been added already. If/Else for example, the scope open would get added for both If and Else
				auto ScopeStart = TPair<TWeakPtr<Verse::FTile>, int32>(ScopesOpened[ScopeIdx], LineIdx);
				auto ComparisonPredicate = [&ScopeStart](const TPair<TWeakPtr<Verse::FTile>, int32>& Var) { return ScopeStart.Key.Pin()->GetVstNode() == Var.Key.Pin()->GetVstNode(); };

				if (ScopeStartStack.ContainsByPredicate(ComparisonPredicate))
				{
					ensureMsgf(!ScopeStartStack.ContainsByPredicate(ComparisonPredicate), TEXT("The scope stack has duplicate Vst nodes, this should never happen. -- There is an issue with comments and Ifs, reflected in: SOL-2562"));
				}
				else
				{
					ScopeStartStack.Add(ScopeStart);
				}
			}
		}
	}

	static int32 PaintSprites(const FVector2D& SnippetOrigin_WidgetSpace, const TArray<TSharedPtr<FSprite>>& Sprites, const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffects)
	{
		for (const TSharedPtr<FSprite>& Sprite : Sprites)
		{
			if (Sprite->bIsVisible)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(Sprite->RenderScale), FSlateLayoutTransform(FVector2f(SnippetOrigin_WidgetSpace + Sprite->Position))), Sprite->SlateBrush, DrawEffects, Sprite->Color);
			}
		}

		LayerId += 1;
		return LayerId;
	}

	static int32 PaintLines(const FVector2D& SnippetOrigin_WidgetSpace, const TArray<TSharedRef<FTileLine>>& Lines, const FTileTraceResult& Hovered, const FTileRange& Hilite, const FGeometry& AllottedGeometry,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffect, bool bShowProgramTile, const TSharedPtr<IErrorListWidget>& ErrorWidget, const FText& SearchQuery, const FVplCursorLocation& CursorLoc,
		TArray<TPair<const TSharedRef<FTile>, FVector2D>>& CachedTiles, const TArray<int32>& LinesEdited, const TArray<int32>& LinesBookmarked, const FVplCursorLocation& CursorLocAtTimeOfDragging, const FVector2D& DerivedScrollOffset,
		const bool bIsTileMenu, float LeftPadding, const CUTF8StringView& SourceText, const FVector2D Interline_RenderScale, const FVector2D Interline_RenderPosition)
	{
		const int32 BaseHighlightLayerId = LayerId;
		const int32 BaseTileLayerId = BaseHighlightLayerId + 1;

		int32 MaxLayerId = BaseTileLayerId;
		const int32 NumLines = Lines.Num();
		const int32 FirstLineIndex = FindLineAtOffset(Lines, -SnippetOrigin_WidgetSpace.Y);
		if (const bool bShouldPaintLines = (FirstLineIndex != INDEX_NONE))
		{
			bool bDrewPastScreen = false;

			for (int32 i = FirstLineIndex; i < NumLines && (!bDrewPastScreen || bRenderMiniMap); i += 1)
			{
				const TSharedRef<FTileLine> CurrentLine = Lines[i];
				FVector2D RootTileUpperLeft(SnippetOrigin_WidgetSpace + CurrentLine->ComputeRootTileOffset_SnippetSpace() + FVector2D(LeftPadding, 0.0f));
				const FTile* FirstHilited = (Hilite.GetFirst().Line.IsValid() && Hilite.GetFirst().Line->GetLineIndex() == i) ? Hilite.GetFirst().Tile.Get() : nullptr;
				const FTile* LastHilited = (Hilite.GetLast().Line.IsValid() && Hilite.GetLast().Line->GetLineIndex() == i) ? Hilite.GetLast().Tile.Get() : nullptr;
				FLinearColor SelectedLineColor = FVplThemeManager::Get()->GetCursorColor().Primary;

				if (!bIsTileMenu && CurrentLine->GetTiles().Num() > 0 && !CurrentLine->GetTiles()[0]->IsInterline() && !CurrentLine->GetTiles()[0]->IsScopeClose())
				{
					if (ErrorWidget.IsValid() && !SourceText.IsEmpty())
					{
						uLang::STextPosition LineStart = CurrentLine->GetTiles()[0]->GetVstNode()->Whence().GetBegin();
						uLang::STextPosition LineEnd;

						if (CurrentLine->GetTiles().Last()->GetVstNode()->Whence().IsRowMulti())
						{
							const CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(SourceText, CurrentLine->GetTiles().Last()->GetVstNode()->Whence());
							const int32_t FirstNewlineIndex = CurrentVstNodeStringView.Find('\n');
							LineEnd._Row = LineStart._Row;
							LineEnd._Column = FirstNewlineIndex;	// STextRange::IsInRange is non-inclusive for the end point, so include '\n' as the end point
						}
						else
						{
							LineEnd = CurrentLine->GetTiles().Last()->GetVstNode()->Whence().GetEnd();
						}

						const uLang::STextRange CurrentLineTextRange(LineStart, LineEnd);

						const TSharedPtr<FErrorItem>* FoundError = ErrorWidget->AccessErrorItems().FindByPredicate(
							[&CurrentLineTextRange](TSharedPtr<FErrorItem> ErrorItem) -> bool
							{
								if (ErrorItem->Type == FErrorType::VstNodeError && ErrorItem->VstNodeError.Node.IsValid())
								{
									return CurrentLineTextRange.IsInRange(ErrorItem->VstNodeError.Node->Whence().GetBegin());
								}
								else if (ErrorItem->Type == FErrorType::Glitch && ErrorItem->Glitch.IsValid())
								{
									return CurrentLineTextRange.IsInRange(ErrorItem->Glitch->_Locus._Range.GetBegin());
								}
								return false;
							});

						if (FoundError && FoundError->IsValid())
						{
							if (CursorLoc.InterlineSelection != FVplCursorLocation::EInterlineSelection::Interline)
							{
								SelectedLineColor = FoundError->Get()->Category == FErrorCategory::Warning ? FLinearColor(FColor::Orange).CopyWithNewOpacity(.5f) : FLinearColor(FColor::Red).CopyWithNewOpacity(.5f);
							}
							FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
								AllottedGeometry.ToPaintGeometry(VplStyle().png_AlertSolid_ErrorAndWarningSymbol->GetImageSize(), FSlateLayoutTransform(FVector2f(RootTileUpperLeft * FVector2D(0.0f, 1.0f) + FVector2D(LeftGutterSymbolsLeftPadding, 0)))),
								VplStyle().png_AlertSolid_ErrorAndWarningSymbol, ESlateDrawEffect::None, FoundError->Get()->Category == FErrorCategory::Warning ? FLinearColor(FColor::Orange) : FLinearColor(FColor::Red));
						}
					}

					if (bShowLineNumbers)
					{
						if (i != 0)
						{
							const FVector2D LineNumberLoc = RootTileUpperLeft * FVector2D(0.0f, 1.0f) + FVector2D(LeftGutterSymbolsWidth, 0.0f);	// set .X = 5, keep .Y

							FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(LeftPadding, 16.0f), FSlateLayoutTransform(FVector2f(LineNumberLoc))), VplStyle().CodeBlock_Background_Return, ESlateDrawEffect::None,
								FLinearColor(.1f, 0.2f, .5f, .0f));

							FString LineNumberStr = FString::FromInt(CurrentLine->GetTiles()[0]->GetVstNode()->Whence().BeginRow() + 1);

							FSlateDrawElement::MakeText(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(10.0f, 10.0f), FSlateLayoutTransform(FVector2f(LineNumberLoc))), LineNumberStr, VplStyle().CodeFontBold, DrawEffect,
								(CursorLoc.Line && i == CursorLoc.Line->GetLineIndex()) ? FLinearColor(1.2f, 1.3f, 1.0f, .7f) : FLinearColor(1.2f, 1.3f, 1.0f, .9f));
						}
					}

					// Paint dot indicating this line has been edited
					const float EditMarkScale = 10.0f;
					const bool Idx0IsScopeClose = CurrentLine->GetTiles()[0]->IsScopeClose();
					const bool bRenderLineEditDots = false;
					if (bRenderLineEditDots && LinesEdited.Contains(i) && !Idx0IsScopeClose)
					{
						FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(EditMarkScale, EditMarkScale), FSlateLayoutTransform(FVector2f(RootTileUpperLeft - FVector2D(0.0f, EditMarkScale * .5f)))),
							VplStyle().Tile_Highlight, ESlateDrawEffect::None, FLinearColor::Green);
					}

					if (LinesBookmarked.Contains(i))
					{
						FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(EditMarkScale, EditMarkScale), FSlateLayoutTransform(FVector2f(RootTileUpperLeft - FVector2D(0.0f, EditMarkScale * .5f)))),
							VplStyle().Tile_Highlight, ESlateDrawEffect::None, FLinearColor::White);
					}
				}

				if (const bool bDrawCursorLineHighlight = CursorLoc.Line == CurrentLine)
				{
					FSlateDrawElement::MakeBox(OutDrawElements, BackgroundLayer + 1,
						AllottedGeometry.ToPaintGeometry(FVector2f(AllottedGeometry.GetLocalSize().X, Interline_RenderScale.Y), FSlateLayoutTransform(FVector2f(FVector2D(0.0f, 1.0f) * (Interline_RenderPosition - DerivedScrollOffset)))), VplStyle().SolidWhite,
						DrawEffect, SelectedLineColor);

					if (bRenderMiniMap)
					{
						FSlateDrawElement::MakeBox(OutDrawElements, BackgroundLayer + 1,
							AllottedGeometry.ToPaintGeometry(FVector2f(Interline_RenderScale * .1f), FSlateLayoutTransform(FVector2f((Interline_RenderPosition - DerivedScrollOffset) * .1f + FVector2D(AllottedGeometry.GetLocalSize().X - 100.0f, 0.0f)))),
							VplStyle().ulang_selectionbar_0, DrawEffect, SelectedLineColor);
					}
				}

				if (const bool bWholeLineHilited = (LastHilited && Hilite.GetFirst().Line->GetLineIndex() < i && i <= Hilite.GetLast().Line->GetLineIndex()))
				{
					PaintHilite(RootTileUpperLeft, CurrentLine->GetTiles(), AllottedGeometry, OutDrawElements, BaseHighlightLayerId, LastHilited);
				}

				MaxLayerId = FMath::Max(MaxLayerId, PaintTiles(RootTileUpperLeft, CurrentLine->GetTiles(), Hovered, FirstHilited, LastHilited, AllottedGeometry, OutDrawElements, BaseTileLayerId, DrawEffect,
														FVplThemeManager::Get()->GetDefaultColor().Foreground, ErrorWidget, SearchQuery, bDrewPastScreen, CachedTiles, CursorLoc, CursorLocAtTimeOfDragging, DerivedScrollOffset, LeftPadding));
				//                                                                                                                                                                ------^--------
				//                                                                                                                                                                      |
				//                                                                                                                                                                      |
				// Each line starts with the same LayerId; Lines cannot overlap, and we get better
				// batching-----------------------------------------------------------------------------'

				bDrewPastScreen = Lines[i]->GetBaseline() + SnippetOrigin_WidgetSpace.Y > AllottedGeometry.GetLocalSize().Y;
			}
		}
		return MaxLayerId;
	}

	/** @return true if we should continue highlighting, false otherwise. */
	static bool PaintHilite(const FVector2D& RootTileUpperLeft, const TArrayView<const TSharedRef<FTile>>& Tiles, const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FTile* LastTileToHilite)
	{
		const int32 NumTiles = Tiles.Num();
		for (int32 i = 0; i < NumTiles; i += 1)
		{
			const TSharedRef<FTile>& Tile = Tiles[i];

			if (Tile->IsGroup())
			{
				const FTileGroup& TileGroup = Tile->AsGroup();
				const FVector2D TileUpperLeft = RootTileUpperLeft + Tile->GetLocalPosition();
				const float SelectionInflate = VplStyle().TileHighlight_Inflate;
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
					AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredLayoutSize() + FVector2D(2 * SelectionInflate, 2 * SelectionInflate)), FSlateLayoutTransform(FVector2f(TileUpperLeft - FVector2D(SelectionInflate, SelectionInflate)))),
					VplStyle().Tile_Highlight, ESlateDrawEffect::None, FLinearColor::White);

				const bool bKeepGoing = PaintHilite(RootTileUpperLeft, MakeArrayView(TileGroup.Tiles.GetData(), TileGroup.Tiles.Num()), AllottedGeometry, OutDrawElements, LayerId, LastTileToHilite);
				if (!bKeepGoing)
				{
					return false;
				}
			}

			if (const bool bHilitedLastTile = &Tile.Get() == LastTileToHilite)
			{
				// Stop drawing the highlight
				return false;
			}
		}

		// Continue drawing the highlight
		return true;
	}

	static int32 PaintTiles(const FVector2D& InRootTileUpperLeft, const TArray<TSharedRef<FTile>>& Tiles, const FTileTraceResult& Hovered, const FTile* FirstHilited, const FTile* LastHilited, const FGeometry& AllottedGeometry,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffect, FLinearColor ForegroundColor, const TSharedPtr<IErrorListWidget>& ErrorWidget, const FText& SearchQuery, const bool bOnlyRenderMiniMap,
		TArray<TPair<const TSharedRef<FTile>, FVector2D>>& CachedTiles, const FVplCursorLocation& CursorLoc, const FVplCursorLocation& CursorLocAtTimeOfDragging, const FVector2D& DerivedScrollOffset, float LeftPadding)
	{
		FVector2D RootTileUpperLeft = InRootTileUpperLeft;
		const int32 NumTiles = Tiles.Num();
		for (int32 i = 0; i < NumTiles; i += 1)
		{
			const TSharedRef<FTile>& Tile = Tiles[i];
#if 1
			// Mini map rendering
			{
				const FVector2D TileUpperLeft = RootTileUpperLeft + Tile->GetLocalPosition();
				const FVector2D TileLocalPosition_WithScaleOffset = -1.0f * Tile->RenderPivot * (Tile->GetDesiredRenderSize() * Tile->RenderScale2D - Tile->GetDesiredRenderSize());

				if (Tile->IsText() && Tile->GetTileData().TileBrush_B)
				{
					const FTextTile& ChildText = Tile->AsText();
					bool bShouldHighlight = CursorLoc.Tile.IsValid() && CursorLoc.Tile->IsText() && ChildText.Text.ToLower().ToString().Contains(SearchQuery.ToLower().ToString());
					if (bRenderMiniMap && bShouldHighlight)
					{
						FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
							AllottedGeometry.ToPaintGeometry(
								FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D * .15f), FSlateLayoutTransform(FVector2f(TileUpperLeft * .1f + TileLocalPosition_WithScaleOffset + FVector2D(AllottedGeometry.GetLocalSize().X - 100.0f, 0.0f)))),
							Tile->GetTileData().TileBrush_B, ESlateDrawEffect::None, FLinearColor(1.0f, 0.0f, 0.0f, 1.0f));
					}
				}

				if ((Tile->IsGroup()))
				{
					const FTileGroup& TileGroup = Tile->AsGroup();
					const FLinearColor GradColor = /*false ? FVplThemeManager::HueShift(TileGroup.ColorTripple->Background, TileUpperLeft.Y / 5.0f) :*/ TileGroup.ColorTripple->Background;

					if (bRenderMiniMap && Tile->GetTileData().TileBrush_B)
					{
						FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
							AllottedGeometry.ToPaintGeometry(
								FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D * .1f), FSlateLayoutTransform(FVector2f(TileUpperLeft * .1f + TileLocalPosition_WithScaleOffset + FVector2D(AllottedGeometry.GetLocalSize().X - 100.0f, 0.0f)))),
							Tile->GetTileData().TileBrush_B, ESlateDrawEffect::None, FLinearColor::LerpUsingHSV(GradColor, FLinearColor(0.3f, 0.3f, 0.3f, 0.0f) + GradColor, Tile->Heat));
					}

					// To do this with perf in mind, we need to use a different call pattern
					if (bOnlyRenderMiniMap)
					{
						LayerId = PaintTiles(RootTileUpperLeft, Tile->AsGroup().Tiles, Hovered, FirstHilited, LastHilited, AllottedGeometry, OutDrawElements, LayerId++, DrawEffect, FLinearColor(), ErrorWidget, SearchQuery, bOnlyRenderMiniMap,
							CachedTiles, CursorLoc, CursorLocAtTimeOfDragging, DerivedScrollOffset, LeftPadding);
					}

					if (const bool bOnlyRenderMinimapDetailForTilesInView = false)
					{
						continue;
					}
				}
			}
			if (bOnlyRenderMiniMap)
				continue;
#endif
			// Tile highlighting.
			if (const bool bStartHiliting = &Tile.Get() == FirstHilited)
			{
				PaintHilite(RootTileUpperLeft, MakeArrayView(&Tiles[i], Tiles.Num() - i), AllottedGeometry, OutDrawElements, LayerId, LastHilited);
				LayerId += 1;
			}

			// Paint Hover Highlight
			if (Tile->IsGroup() && !Tile->GetVstNode()->IsElementType(EVstNodeType::Clause))
			{
				const FTileGroup& TileGroup = Tile->AsGroup();
				const FVector2D TileUpperLeft = RootTileUpperLeft + Tile->GetLocalPosition();
				const float SelectionInflate = VplStyle().TileHighlight_Inflate * .60f;
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
					AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredLayoutSize() + FVector2D(2 * SelectionInflate, 2 * SelectionInflate)), FSlateLayoutTransform(FVector2f(TileUpperLeft - FVector2D(SelectionInflate, SelectionInflate)))),
					VplStyle().Tile_Highlight, ESlateDrawEffect::None, TileGroup.ColorTripple->Background.CopyWithNewOpacity(TileGroup.Heat));
			}

			// temp heuristic... for WIP SOL-2314
			bool bTileIsBeingDraggedByMouse = false;
#ifdef Enable_WIP_TileDragging
			bTileIsBeingDraggedByMouse =
				CursorLocAtTimeOfDragging.Tile.IsValid() &&
				(Tile->GetVstNode() == CursorLocAtTimeOfDragging.Tile->GetVstNode() || Tile->GetVstNode()->AccessParent() && Tile->GetVstNode()->AccessParent() == CursorLocAtTimeOfDragging.Tile->GetVstNode() ||
					Tile->GetVstNode()->AccessParent()->AccessParent() && Tile->GetVstNode()->AccessParent()->AccessParent() == CursorLocAtTimeOfDragging.Tile->GetVstNode() ||
					Tile->GetVstNode()->AccessParent()->AccessParent()->AccessParent() && Tile->GetVstNode()->AccessParent()->AccessParent()->AccessParent() == CursorLocAtTimeOfDragging.Tile->GetVstNode() ||
					Tile->GetVstNode()->AccessParent()->AccessParent()->AccessParent()->AccessParent() && Tile->GetVstNode()->AccessParent()->AccessParent()->AccessParent()->AccessParent() == CursorLocAtTimeOfDragging.Tile->GetVstNode());
#endif
			FVector2D TileMouseLoc = (bTileIsBeingDraggedByMouse ? CursorLoc.MouseLocation - RootTileUpperLeft - DerivedScrollOffset : FVector2D(0.0f, 0.0f));
			FVector2D TileOffsetOverride = FVector2D(0.0f, 0.0f);

			// temp method of offseting an insetion location when dragging a tile
			// TileOffsetOverride.Y -= DerivedScrollOffset.Y;
			// if (Tile->GetLocalPosition().Y + RootTileUpperLeft.Y > CursorLoc.MouseLocation.Y)
			//	TileOffsetOverride.Y = 40.0f;

			TileOffsetOverride += TileMouseLoc;

			RootTileUpperLeft += TileOffsetOverride;

			if (Tile->IsText())
			{
				const FVplThemeManager::FTileTripple TileTripple = FVplThemeManager::Get()->GetColorTripple(Tile->GetVstNode());
				FLinearColor TileBrush = TileTripple.Text;
				bool bIsBracket = false;
				const FTextTile& ChildText = Tile->AsText();

				const FLinearColor TextColor = TileTripple.Text * Tile->TextAlpha;
				bool bIsMatch = ChildText.Text.ToLower().ToString().Contains(SearchQuery.ToLower().ToString());
				bool bShouldHighlight = CursorLoc.Tile.IsValid() && CursorLoc.Tile->IsText() && ChildText.Text.ToLower().ToString().Compare(CursorLoc.Tile->AsText().Text.ToLower().ToString()) == 0;
				// Additional Check if we alter the selection effect and do not want it to affect the current selection
				// && Tile != CursorLoc.Tile;
				int32 SemanticId = (int32) Tile->KindViaSemanticPass;

				if (bIsMatch || bShouldHighlight)
				{
					FVector2D Offset = FVector2D(2.0f, 0.0f);
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
						AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() + Offset * 2.0f), FSlateLayoutTransform(FVector2f(RootTileUpperLeft + Tile->GetLocalPosition() - FVector2D(0.0f, 0.0f) - Offset))),
						bIsMatch ? VplStyle().SolidWhite : VplStyle().Underline, ESlateDrawEffect::None, bIsMatch ? FLinearColor(.15f, 0.05f, .3f, 1.0f) : TextColor);
				}

				FSlateDrawElement::MakeText(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize()), FSlateLayoutTransform(FVector2f(RootTileUpperLeft + Tile->GetLocalPosition() - FVector2D(0.0f, 0.0f)))), ChildText.Text,
					(ChildText.bBold ? VplStyle().CodeFontBold : VplStyle().CodeFont), DrawEffect, bIsMatch ? FLinearColor::Black : TextColor);
			}
			else if (Tile->IsImage())
			{
				const FImageTile& ImageTile = Tile->AsImage();
				FVector2D TileUpperLeft = RootTileUpperLeft + Tile->GetLocalPosition();
				const FVector2D TileLocalPosition_WithScaleOffset = -1.0f * Tile->RenderPivot * (Tile->GetDesiredLayoutSize() * Tile->RenderScale2D - Tile->GetDesiredRenderSize());
				FSlateBrush* TileBrush = Tile->GetTileData().TileBrush;

				if (Tile->TileSkin == ETileSkin::Dot || Tile->TileSkin == ETileSkin::PrePointer || Tile->TileSkin == ETileSkin::PreOption)
				{
					CachedTiles.Add(TPair<const TSharedRef<FTile>, FVector2D>(Tile, TileUpperLeft + TileLocalPosition_WithScaleOffset));
				}
				else if (Tile->bRender)
				{
					constexpr float MinimumLuminanceRatio = 0.5f;
					const FLinearColor FinalTint = FLinearColor::LerpUsingHSV(ImageTile.ColorTripple->Background, FLinearColor::Gray + ImageTile.ColorTripple->Background, Tile->Heat + MinimumLuminanceRatio);
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(TileUpperLeft + TileLocalPosition_WithScaleOffset))), TileBrush,
						ESlateDrawEffect::None, FinalTint);
				}
			}
			else if (Tile->IsInterline())
			{
				// draw nothing
			}
			else if (Tile->IsScopeClose() && !Tile->IsInterline())
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
					AllottedGeometry.ToPaintGeometry(
						FVector2f(Tile->GetDesiredRenderSize()), FSlateLayoutTransform(FVector2f(FVector2D(bShowLineNumbers ? LeftPadding : 0.0f, 0.0f) + RootTileUpperLeft + Tile->GetLocalPosition() + FVector2D(CSnippetView::ScopeWireWidth * 0.25f + 0.8f, -5.0f)))),
					VplStyle().SolidWhite, DrawEffect, Tile->AsScopeClose().ColorTripple->Border * FLinearColor(ScopeBrightness, ScopeBrightness, ScopeBrightness, 1.0f));
			}
			else if (ensureAlways(Tile->IsGroup()))
			{
				const FTileGroup& TileGroup = Tile->AsGroup();
				const FVector2D TileUpperLeft = RootTileUpperLeft + Tile->GetLocalPosition();
				const FVector2D TileLocalPosition_WithScaleOffset = -1.0f * Tile->RenderPivot * (Tile->GetDesiredRenderSize() * Tile->RenderScale2D - Tile->GetDesiredRenderSize());

				// Render outline

				const Vst::TNodeRef<const FVstNode>& TileVst = TileGroup.GetVstNode();

				// Error outlining
				if (ErrorWidget.IsValid())
				{
					int32_t ErrorItemIndex = ErrorWidget->FindErrorItemIndexByVstNode(Tile->GetVstNode());
					const TSharedPtr<FErrorItem> ErrorItem = ErrorItemIndex != INDEX_NONE ? ErrorWidget->AccessErrorItems()[ErrorItemIndex] : nullptr;
					if (ErrorItem.IsValid() && ErrorItem->Category != FErrorCategory::EditError)
					{
						const float SelectionInflate = VplStyle().CodeBlock_BorderGlow_Inflate;
						FVector2D DesiredSize = FVector2D(Tile->GetDesiredRenderSize().X, 2 * SelectionInflate);
						FVector2D DesiredPosition = TileUpperLeft + FVector2D(0, Tile->GetDesiredRenderSize().Y - SelectionInflate);
						if (DesiredSize.X < 25.0f)
						{
							DesiredPosition.X += DesiredSize.X * 0.10;
							DesiredSize.X *= 0.80;
						}
						else
						{
							DesiredPosition.X += (DesiredSize.X / 2) - (ErrorHighlightWidth / 2);
							DesiredSize.X = ErrorHighlightWidth;
						}

						FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(DesiredSize), FSlateLayoutTransform(FVector2f(DesiredPosition))), VplStyle().SolidWhite, ESlateDrawEffect::None,
							FLinearColor::LerpUsingHSV(ErrorItem->Category == FErrorCategory::Warning ? FLinearColor(FColor::Orange) : FLinearColor(FColor::Red), Tile->HeatColor, Tile->Heat));
					}
				}

				if (TileGroup.ColorTripple->Border.A != 0.0f)
				{
					if (const bool bRenderHoverState = false)
					{
						if (const bool bTileIsHovered = Hovered.Tile == Tile)
						{
							const float SelectionInflate = VplStyle().CodeBlock_BorderGlow_Inflate;
							FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
								AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() + FVector2D(2 * SelectionInflate, 2 * SelectionInflate)), FSlateLayoutTransform(FVector2f(TileUpperLeft - FVector2D(SelectionInflate, SelectionInflate)))),
								Tile->GetVstNode()->GetElementType() == EVstNodeType::FlowIf ? VplStyle().CodeBlock_Background_Rounded : VplStyle().CodeBlock_Background, ESlateDrawEffect::None,
								FLinearColor::LerpUsingHSV(TileGroup.ColorTripple->Border, Tile->HeatColor, Tile->Heat));
						}
					}
				}

				// Render Tile
				const FSlateBrush* TileBrush = Tile->GetTileData().TileBrush;
				const bool bRenderMultiLayerTiles = true;	 // Tile->GetTileData().TileBrush == VplStyle().CodeBlock_Background;
				bool bRenderWithGradient = true;
				int32 SemaID = (int32) Tile->KindViaSemanticPass;

				FLinearColor GradColor = bRenderWithGradient ? FVplThemeManager::HueShift(TileGroup.ColorTripple->Background, (float) SemaID / .10f) : TileGroup.ColorTripple->Background;

				FString NameAsString = FULangConversionUtils::ULangStrToFString(Tile->NameViaSemanticPass);

				// comment out to see semantic info colors
				GradColor = bRenderWithGradient ? FVplThemeManager::HueShift(TileGroup.ColorTripple->Background, (float) SemaID / .10f) : TileGroup.ColorTripple->Background;

				FVector2D OffsetOverride = CursorLoc.MouseLocation;

				if (!bRenderMultiLayerTiles)
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(TileUpperLeft + TileLocalPosition_WithScaleOffset))),
						Tile->GetTileData().TileBrush, ESlateDrawEffect::None, FLinearColor::LerpUsingHSV(GradColor, FLinearColor(0.3f, 0.3f, 0.3f, 0.0f) + GradColor, Tile->Heat));

				if (Tile->HasDot())
				{
					CachedTiles.Add(TPair<const TSharedRef<FTile>, FVector2D>(Tile, TileUpperLeft + TileLocalPosition_WithScaleOffset + Tile->GetDesiredRenderSize() - FVector2D(6.0, 8.0)));
				}

				constexpr float T_fBrightness = 1.0f;
				constexpr float M_fBrightness = 1.0f;
				constexpr float B_fBrightness = 1.0f;
				const FLinearColor T_Brightness = FLinearColor(T_fBrightness, T_fBrightness, T_fBrightness, 1.0f);
				const FLinearColor M_Brightness = FLinearColor(M_fBrightness, M_fBrightness, M_fBrightness, 1.0f);
				const FLinearColor B_Brightness = FLinearColor(B_fBrightness, B_fBrightness, B_fBrightness, 1.0f);
				const float HeatScalar = .3f;
				FLinearColor HeatColor = FLinearColor(HeatScalar, HeatScalar, HeatScalar, 0.0f);

				static float PassiveBrightness = .05f;
				const FVplThemeManager::FTileTripple* GroupTripple = (FVplThemeManager::FTileTripple*) TileGroup.ColorTripple;

				if (bRenderMultiLayerTiles && Tile->GetTileData().TileBrush_B)
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(TileUpperLeft + TileLocalPosition_WithScaleOffset))),
						Tile->GetTileData().TileBrush_B, ESlateDrawEffect::None, Contrast(GroupTripple->Foreground * B_Brightness, .5f - Tile->Heat * .15f + PassiveBrightness));

				if (bRenderMultiLayerTiles)
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(TileUpperLeft + TileLocalPosition_WithScaleOffset))),
						Tile->GetTileData().TileBrush, ESlateDrawEffect::None, Contrast(GroupTripple->Background * B_Brightness, .5f - Tile->Heat * .15f + PassiveBrightness - .1f));

				// render extra gradient for box tiles
				static bool bRenderExtraTileLayer = false;
				if (bRenderMultiLayerTiles && bRenderExtraTileLayer && VplStyle().CodeBlock_Background_T == Tile->GetTileData().TileBrush_T)
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(TileUpperLeft + TileLocalPosition_WithScaleOffset))),
						// Tile->GetTileData().TileBrush,
						VplStyle().CodeBlock_Dotted_Background_LR, ESlateDrawEffect::None,
						// Contrast(GroupTripple->Background * M_Brightness, .5f - Tile->Heat * .15f + PassiveBrightness + .5f)
						Contrast(FVplThemeManager::HueShift(GroupTripple->Background * M_Brightness, -10.3f).CopyWithNewOpacity(.4f), .5f - Tile->Heat * .15f + PassiveBrightness - .06f));

				if (bRenderMultiLayerTiles && Tile->GetTileData().TileBrush_T)
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(TileUpperLeft + TileLocalPosition_WithScaleOffset))),
						Tile->GetTileData().TileBrush_T, ESlateDrawEffect::None, Contrast(GroupTripple->Border * B_Brightness, .5f - Tile->Heat * .15f + PassiveBrightness).CopyWithNewOpacity(.6f));

				LayerId = PaintTiles(RootTileUpperLeft, Tile->AsGroup().Tiles, Hovered, FirstHilited, LastHilited, AllottedGeometry, OutDrawElements, LayerId++, DrawEffect, TileGroup.ColorTripple->Foreground, ErrorWidget, SearchQuery, false,
					CachedTiles, CursorLoc, CursorLocAtTimeOfDragging, DerivedScrollOffset, LeftPadding);
			}
		}

		return LayerId;
	}

	// TODO: (YiLiangSiew) Deprecate this. This is calling expensive math operations.
	static float AdjustContrastCurve(float ColorValue, float Contrast)
	{
		return FMath::Pow(FMath::Abs(ColorValue * 2.0f - 1.0f), 1.0f / FMath::Max(Contrast, 0.0001f)) * FMath::Sign(ColorValue - 0.5f) + 0.5f;
	}

	// TODO: (YiLiangSiew) Deprecate this.
	static FLinearColor Contrast(const FLinearColor& InColor, const float Contrast)
	{
		return InColor;

		// TODO:: fix AdjustContrastCurve to not have an impact when set to .5f
		// FVector4 Vec4 = InColor;
		// const float ContrastStrength = 0.0f;
		// Vec4.X = AdjustContrastCurve(Vec4.X, Contrast);
		// Vec4.Y = AdjustContrastCurve(Vec4.Y, Contrast);
		// Vec4.Z = AdjustContrastCurve(Vec4.Z, Contrast);
		// const FLinearColor Result = FLinearColor(FMath::Lerp(InColor, FLinearColor(Vec4), ContrastStrength));
		// return InColor;
	}

	static float BounceCurve(float t, EInterpFunction InterpFunction)
	{
		switch (InterpFunction)
		{
			case v_0_2_4_3:	   // Bounce
			{
				const float ts = t * t;
				const float tc = ts * t;
				return 17.495 * tc * ts + -34.94 * ts * ts + 17.495 * tc + 0.6 * ts + 0.35 * t;
			}
			case BasicLinear:
			case v_0_1_2_3:
				return t;
			case v_3_1_2_3:	   // Bounce 1-1 // Todo
			case v_0_1_3_0:	   // Bounce 0-0 // Todo
			case BasicCubic:
			{
				const float ts = t * t;
				const float tc = ts * t;
				return tc - 3 * ts + 3 * t;
			}
			default:
				return -0.1f;
		}
	}

	void UpdateInterpVals(float t, TSharedRef<FVplAnimation> payload)
	{
		if (payload->AccessInterpData().Num() == 0)
		{
			payload->AccessInterpData().SetNum(EInterpFunction::Default);
		}

		for (int32 CurveID = 0; CurveID < (int32) EInterpFunction::Default; CurveID++)
		{
			payload->AccessInterpData()[CurveID] = BounceCurve(t, (EInterpFunction) CurveID);
		}
	}

	float GetInterpVal(EInterpFunction InterpFunction, TSharedRef<FVplAnimation> payload)
	{
		return InterpFunction == EInterpFunction::Default ? payload->GetInterpData()[payload->InterpFunction()] : payload->GetInterpData()[InterpFunction];
	}

	TSharedRef<FTile> ActOnSelfAndChildren(TSharedRef<FTile> Root, FTileRange Range, bool& bFoundStart, TFunctionRef<void(TSharedRef<FTile>)> TileModification)
	{
		if (Root == Range.GetFirst().Tile)
		{
			bFoundStart = true;
		}

		if (bFoundStart)
		{
			TileModification(Root);
		}

		if (Root->IsGroup())
		{
			for (int32 ChildIdx = 0; ChildIdx < Root->AsGroup().Tiles.Num(); ChildIdx++)
			{
				auto CurrTile = Root->AsGroup().Tiles[ChildIdx];
				ActOnSelfAndChildren(CurrTile, Range, bFoundStart, TileModification);
			}
		}

		if (Root == Range.GetLast().Tile)
		{
			bFoundStart = false;
		}

		return Root;
	}

	void ForEachTile(const FTileRange& Range, const CSnippetView& Snippet, TFunctionRef<void(TSharedRef<FTile>)> TileModification)
	{
		bool bFoundStart = false;
		if (!Range.GetFirst().IsValid() || !Range.GetLast().IsValid())
		{
			return;
		}
		for (int32 LineIdx = Range.GetFirst().Line->GetLineIndex(); LineIdx <= Range.GetLast().Line->GetLineIndex(); ++LineIdx)
		{
			if (LineIdx < Snippet.Lines.Num())
			{
				auto CurrLine = Snippet.Lines[LineIdx];
				for (int32 TileIdx = 0; TileIdx < CurrLine->GetTiles().Num(); ++TileIdx)
				{
					auto CurrTile = CurrLine->AccessTiles()[TileIdx];

					if (ActOnSelfAndChildren(CurrTile, Range, bFoundStart, TileModification) == Range.GetLast().Tile)
					{
						return;
					}
				}
			}
		}
	}

	TSharedPtr<FTile> SearchForTileParent(TSharedPtr<FTile> CurrTile, TSharedPtr<FTile> TileInQuestion)
	{
		if (CurrTile.IsValid() && CurrTile->IsGroup())
		{
			auto TileChilds = CurrTile->AsGroup().Tiles;
			for (auto CurrTileChild : TileChilds)
			{
				if (CurrTileChild->IsGroup())
				{
					if (CurrTileChild == TileInQuestion)
					{
						return CurrTile;
					}
					else
					{
						auto FoundTile = SearchForTileParent(CurrTileChild, TileInQuestion);
						if (FoundTile.IsValid())
						{
							return FoundTile;
						}
					}
				}
			}
		}

		return TSharedPtr<FTile>(nullptr);
	}

	EActiveTimerReturnType BasicTileAnimation(double InCurrentTime, float InDeltaTime, TSharedRef<FVplAnimation> payload)
	{
		if (payload->TimeAtStart() > InCurrentTime)
		{
			return EActiveTimerReturnType::Continue;
		}

		Invalidate(EInvalidateWidgetReason::Paint);

		// Have the cursor follow moving tiles
		UpdateCursorLoc(ECursorMoveDirection::Refresh, false, false);

		const float CurrentTime = InCurrentTime - payload->TimeAtStart();
		float t = FMath::Clamp(payload->bReverse() ? 1.0f - CurrentTime / payload->AnimTime() : CurrentTime / payload->AnimTime(), 0.0f, 1.0f);

		// animation bias hack, to help debug popping at end/beginning of anims
		// t = (1.0f - t)*1.5f;
		// t = 1.0f - FMath::Clamp(t, 0.0f, 1.0f);
		// if (CurrentTime >= payload->AnimTime()) t = 1.0f;

		// const float Anim = BounceCurve(t, payload->InterpFunction());

		const bool bAnimationComplete = !(CurrentTime < payload->AnimTime());
		if (bAnimationComplete)
			t = payload->bReverse() ? 0.0f : 1.0f;

		UpdateInterpVals(t, payload);
		ForEachTile(payload->TileRange(), *payload->Snippet(),
			[&](TSharedRef<FTile> TileToAnimate)
			{
				//@sree This is inefficient, this lambda should be hoisted and only called once in this case
				if (!payload->AnimateRecursively() && TileToAnimate->GetVstNode() != payload->TileRange().GetFirst().Tile->GetVstNode())
				{
					return;
				}

				TileToAnimate->Heat = payload->bHeatUp() ? 1.0f - t : 0.0f;
				TileToAnimate->HeatColor = payload->OverrideColor();
				TileToAnimate->TextAlpha = payload->bFadeText() ? FMath::Pow(t, 10.0f) : 1.0f;
				TileToAnimate->RenderScale2D = FVector2D::Max(FMath::Lerp(payload->RenderScaleStart(), payload->RenderScaleEnd(), GetInterpVal(payload->RenderInterpOverride(), payload)), FVector2D(0.0f, 0.0f));
				TileToAnimate->LayoutScale2D = FVector2D::Max(FMath::Lerp(payload->LayoutScaleStart(), payload->LayoutScaleEnd(), GetInterpVal(payload->LayoutInterpOverride(), payload)), FVector2D(0.0f, 0.0f));
				const FVector2D AnimOffset = FMath::Lerp(payload->OffsetStart(), payload->OffsetEnd(), GetInterpVal(payload->OffsetInterpOverride(), payload));
				TileToAnimate->TextRenderOffset2D = AnimOffset;
				TileToAnimate->RenderOffset2D = AnimOffset;
			});

		// Update layout
		(*payload->Snippet()).RecomputeLayout(LastDPIScale);

		if (!bAnimationComplete)
		{
			return EActiveTimerReturnType::Continue;
		}
		else
		{
			// if we are refreshing autocomplete we will be loading up a new datasource and do not need to refresh tiles at this point
			if (payload->bRebuildViewOnComplete())
			{
				LastAnimatedTileHover.Reset();
				HoveredLoc.Tile.Reset();

				TArray<TSharedRef<FTileLine>>& Lines = (*payload->Snippet()).Lines;

				// Find Tile Parent, remove from parent
				const TSharedPtr<FTileLine> FirstLine = payload->TileRange().GetFirst().Line;
				if (!FirstLine.IsValid())
				{
					return EActiveTimerReturnType::Stop;
				}
				const int32_t FirstLineIndex = FirstLine->GetLineIndex();
				if (FirstLineIndex > Lines.Num() - 1)
				{
					return EActiveTimerReturnType::Stop;
				}
				const TArray<TSharedRef<Verse::FTile>>& TileArray = Lines[payload->TileRange().GetFirst().Line->GetLineIndex()]->GetTiles();
				const TSharedPtr<Verse::FTile> TileInQuestion = payload->TileRange().GetFirst().Tile;
				bool bRemoved = false;
				for (const TSharedRef<Verse::FTile>& CurrTile : TileArray)
				{
					TSharedPtr<FTile> ParentTile = SearchForTileParent(CurrTile, TileInQuestion);
					if (ParentTile.IsValid())
					{
						for (int32 idx = 0; idx < ParentTile->AsGroup().Tiles.Num(); ++idx)
						{
							if (ParentTile->AsGroup().Tiles[idx] == TileInQuestion)
							{
								ParentTile->AsGroup().Tiles.RemoveAt(idx);
								payload->Snippet()->RebuildView(LastDPIScale);
								bRemoved = true;
								break;
							}
						}
					}
					if (bRemoved)
					{
						break;
					}
				}

				// cache selected tile
				const auto& SelectedTile = CursorLoc.Tile->GetVstNode();

				bool bFixCursorLoc = false;
				int32 OldIndex = INDEX_NONE;
				if (payload->Line()->GetLineIndex() == CursorLoc.GetLineIndex())
				{
					bFixCursorLoc = true;
					OldIndex = payload->Line()->GetLineIndex();
				}

				// We have no parent, remove the line (by kicking off a rebuild)
				if (!bRemoved)
				{
					payload->Snippet()->RebuildView(LastDPIScale);
				}

				// restore cursor loc
				if (SelectedTile.IsValid())
				{
					if (const bool bSuccess = MoveCursor(SelectedTile, true))
					{
					}
					else if (OldIndex != INDEX_NONE && payload->Snippet()->Lines.IsValidIndex(OldIndex))
					{
						CursorLoc.Line = payload->Snippet()->Lines[OldIndex];
						auto TileToSelect = ISkipCosmeticNavPolicy::FindTileStopForLine(CursorLoc.Line, XOffsetOfLastMovement, CursorControlPolicy);
						CursorLoc.Tile = TileToSelect;
						UpdateCursorLoc(ECursorMoveDirection::Refresh, false, false);
					}
				}
			}

			if (payload->bRequestAutocompleteRefreshOnComplete())
			{
				Model->OnRequestRefresh().Broadcast();
			}

			return EActiveTimerReturnType::Stop;
		}
	}

	EActiveTimerReturnType BasicSpriteAnimation(double InCurrentTime, float InDeltaTime, TSharedRef<FVplSpriteAnimation> payload)
	{
		Invalidate(EInvalidateWidgetReason::Paint);

		const float CurrentTime = InCurrentTime - payload->TimeAtStart();
		const float t = FMath::Clamp(payload->bReverse() ? 1.0f - CurrentTime / payload->AnimTime() : CurrentTime / payload->AnimTime(), 0.0f, 1.0f);
		const float Anim = BounceCurve(t, payload->InterpFunction());

		if (payload->Sprite())
		{
			payload->AccessSprite()->Color = FMath::Lerp(payload->ColorStart(), payload->ColorEnd(), FMath::Pow(Anim, 3.0f));
			payload->AccessSprite()->Position = FMath::Lerp(payload->OffsetStart(), payload->OffsetEnd(), Anim) - payload->AccessSprite()->RenderScale * .5f;
			payload->AccessSprite()->RenderScale = FMath::Lerp(payload->RenderScaleStart(), payload->RenderScaleEnd(), Anim);
			payload->AccessSprite()->LayoutScale = FMath::Lerp(payload->LayoutScaleStart(), payload->LayoutScaleEnd(), Anim);
		}

		if (CurrentTime < payload->AnimTime())
		{
			return EActiveTimerReturnType::Continue;
		}

		if (payload->bDestroyOnComplete())
		{
			payload->AccessSnippet()->Sprites.Remove(payload->Sprite());
		}

		return EActiveTimerReturnType::Stop;
	}

	float GetLeftGutterPadding() const
	{
		return bShowLineNumbers ? LeftGutterSymbolsWidth + Program.GetLineNumbersPadding() : LeftGutterSymbolsWidth;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SVplWidget::OnPaint);

		// `nicka Cache verts and add offset in a single fast path?
		const bool bEnabled = ShouldBeEnabled(bParentEnabled);
		ESlateDrawEffect DrawEffects = !bEnabled ? ESlateDrawEffect::DisabledEffect : ESlateDrawEffect::None;
		{
			// Draw Background
			BackgroundLayer = LayerId;
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f::UnitVector * 10000.0f, FSlateLayoutTransform(FVector2f::ZeroVector)), VplStyle().SolidWhite, DrawEffects,
				CursorControlPolicy->IsInterLineNavable() ? FVplThemeManager::Get()->GetColor(FVplThemeManager::EIdeElement::GenericWindow).Background : FLinearColor(0, 0, 0, 0));
		}

		TSharedPtr<IErrorListWidget> ErrorWidget = GetErrorWidget();
		CUTF8String CurrentSourceText;
		if (GetErrorWidget().IsValid() && Model.IsValid() && Model->GetTextBuffer().IsValid())
		{
			CurrentSourceText = GenerateTextBufferFullText(Model->GetTextBuffer());
		}

		const CSnippetView* HoveredSnippet = HoveredLoc.TraceSnippet;
		if (HoveredSnippet && HoveredSnippet->Lines.IsValidIndex(HoveredLoc.Line->GetLineIndex()))
		{
			const TSharedRef<FTileLine> HoveredLine = HoveredSnippet->Lines[HoveredLoc.Line->GetLineIndex()];
			const float PreviousLineBaseline = HoveredLoc.Line->GetLineIndex() == 0 ? CSnippetView::InterLinePadding : HoveredSnippet->Lines[HoveredLoc.Line->GetLineIndex() - 1]->GetBaseline() + CSnippetView::InterLinePadding;
			const float HoveredBottom = HoveredLine->GetBaseline() + CSnippetView::InterLinePadding;
			const FLinearColor HoveredLineColor = FVplThemeManager::Get()->GetCursorColor().Primary.CopyWithNewOpacity(0.1f);

			const FVector2D LineUpperLeft = HoveredSnippet->GetBoardSpacePosition() + FVector2D(0.0f, PreviousLineBaseline) - DerivedScrollOffset;
			const FVector2D LineSize = FVector2D(HoveredSnippet->DesiredSizeSu.X, HoveredBottom - PreviousLineBaseline);

			FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(LineSize), FSlateLayoutTransform(FVector2f(LineUpperLeft))), VplStyle().SolidWhite, DrawEffects, HoveredLineColor);
		}

		PaintScopes(Program.GetBoardSpacePosition() - DerivedScrollOffset, Program.Lines, AllottedGeometry, OutDrawElements, LayerId, DrawEffects, CursorLoc, GetLeftGutterPadding());
		LayerId += 1;

		// Storage for Dots which are done AFTER tiles are rendered to ensure they are on top layer of Slate
		TArray<TPair<const TSharedRef<FTile>, FVector2D>> CachedTiles;

		if (TextToTile_Preview.Lines.Num() > 0)
		{
			PaintScopes(TextToTile_Preview.GetBoardSpacePosition() - DerivedScrollOffset, TextToTile_Preview.Lines, AllottedGeometry, OutDrawElements, LayerId, DrawEffects, CursorLoc, GetLeftGutterPadding());
			LayerId += 1;

			LayerId = PaintLines(TextToTile_Preview.GetBoardSpacePosition() - DerivedScrollOffset, TextToTile_Preview.Lines, HoveredLoc, TextToTile_Preview.TilesToHighlight, AllottedGeometry, OutDrawElements, LayerId, DrawEffects, bEnableMutations,
				ErrorWidget, SearchQuery, CursorLoc, CachedTiles, LinesEdited, LinesBookmarked, CursorLocAtTimeOfDragging, DerivedScrollOffset, bIsTileMenu, GetLeftGutterPadding(), CurrentSourceText, Interline_RenderScale, Interline_RenderPosition);
			LayerId += 1;
		}

		// Paint Tiles
		LayerId = PaintLines(Program.GetBoardSpacePosition() - DerivedScrollOffset, Program.Lines, HoveredLoc, Program.TilesToHighlight, AllottedGeometry, OutDrawElements, LayerId, DrawEffects, bEnableMutations, ErrorWidget, SearchQuery, CursorLoc,
			CachedTiles, LinesEdited, LinesBookmarked, CursorLocAtTimeOfDragging, DerivedScrollOffset, bIsTileMenu, GetLeftGutterPadding(), CurrentSourceText, Interline_RenderScale, Interline_RenderPosition);

		if (bRenderMiniMap)
		{
			auto SnippetOrigin_WidgetSpace = Program.GetBoardSpacePosition() - DerivedScrollOffset;
			// paint dots for all lines edited
			for (auto idx : LinesEdited)
			{
				static float Hue = 120.0f;
				const FLinearColor HoveredLineColor = FVplThemeManager::HueShift(FLinearColor::Red, Hue);
				const TSharedRef<FTileLine> CurrentLine = Program.Lines[idx];
				FVector2D RootTileUpperLeft(SnippetOrigin_WidgetSpace + CurrentLine->ComputeRootTileOffset_SnippetSpace());

				FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
					AllottedGeometry.ToPaintGeometry(FVector2f(50.0f, InterLineMinWidth * .1f), FSlateLayoutTransform(FVector2f((RootTileUpperLeft) *.1f + FVector2D(AllottedGeometry.GetLocalSize().X - 100.0f, 0.0f)))), VplStyle().ulang_selectionbar_0,
					DrawEffects, HoveredLineColor);
			}

			// paint dots for all lines bookmarked
			for (auto idx : LinesBookmarked)
			{
				static float Hue = 10.0f;
				const FLinearColor HoveredLineColor = FVplThemeManager::HueShift(FLinearColor::Red, Hue);
				const TSharedRef<FTileLine> CurrentLine = Program.Lines[idx];
				FVector2D RootTileUpperLeft(SnippetOrigin_WidgetSpace + CurrentLine->ComputeRootTileOffset_SnippetSpace());

				FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
					AllottedGeometry.ToPaintGeometry(FVector2f(50.0f, InterLineMinWidth * .1f), FSlateLayoutTransform(FVector2f((RootTileUpperLeft) *.1f + FVector2D(AllottedGeometry.GetLocalSize().X - 100.0f, 0.0f)))), VplStyle().ulang_selectionbar_0,
					DrawEffects, HoveredLineColor);
			}
		}

		// Current we cache dots, prehats, and preoptionals to ensure they render on top of tiles
		for (TPair<const TSharedRef<FTile>, FVector2D> CachedTile : CachedTiles)
		{
			const TSharedRef<FTile> Tile = CachedTile.Key;

			if (Tile->bRender)
			{
				FVplThemeManager::FTileTripple Color = FVplThemeManager::Get()->GetColorTripple(Tile->GetVstNode());
				if (Tile->TileSkin == ETileSkin::Dot)
				{
					if (!Tile->GetVstNode()->GetChildren().IsEmpty())
					{
						Color = FVplThemeManager::Get()->GetColorTripple(Tile->GetVstNode()->AccessChildren()[0]);
					}

					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(CachedTile.Value))), Tile->GetTileData().TileBrush,
						ESlateDrawEffect::None, FLinearColor::LerpUsingHSV(Color.Border, FLinearColor(0.3f, 0.3f, 0.3f, 0.0f) + Color.Border, Tile->Heat + 0.0f));
				}
				else if (Tile->HasDot())
				{
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(9.0f, 9.0f), FSlateLayoutTransform(FVector2f(CachedTile.Value + FVector2D(.50f, 3.0f)))), VplStyle().MemberAccessDot, ESlateDrawEffect::None,
						FLinearColor::LerpUsingHSV(Color.Border, FLinearColor(0.3f, 0.3f, 0.3f, 0.0f) + Color.Border, Tile->Heat + 0.0f));
				}
				else if (Tile->TileSkin == ETileSkin::PrePointer || Tile->TileSkin == ETileSkin::PreOption)
				{
					FSlateDrawElement::MakeBox(
						OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(FVector2f(Tile->GetDesiredRenderSize() * Tile->RenderScale2D), FSlateLayoutTransform(FVector2f(CachedTile.Value))), Tile->GetTileData().TileBrush, ESlateDrawEffect::None,
						Color.Foreground	// TODO: (jcotton) Make these color just liek normal tiles rather than using colored assets...
					);
				}
				else
				{
					ensure("This tile should not have been cached or cannot be identified.");
				}
			}
		}

		// LayerId += 1;
		// LayerId = PaintSprites(Program.GetBoardSpacePosition() - DerivedScrollOffset, Program.Sprites, AllottedGeometry, OutDrawElements, LayerId, DrawEffects);

		LayerId = SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bEnabled);

		if (const bool bRenderHoverState = false)
		{
			if (HoveredSnippet && HoveredLoc.Line->GetLineIndex() < HoveredSnippet->Lines.Num())
			{
				if (HoveredLoc.TileFragIndex != INDEX_NONE && HoveredLoc.Tile && HoveredLoc.Tile->IsGroup())
				{
					const FVector2D RootTileUpperLeft_WidgetSpace = HoveredSnippet->Lines[HoveredLoc.Line->GetLineIndex()]->ComputeRootTileOffset_SnippetSpace() - DerivedScrollOffset + HoveredSnippet->GetBoardSpacePosition();

					const FTileGroup& HoveredTile = HoveredLoc.Tile->AsGroup();
					if (HoveredTile.Tiles.Num() > HoveredLoc.TileFragIndex)
					{
						const TSharedRef<FTile>& HoveredFrag = HoveredTile.Tiles[HoveredLoc.TileFragIndex];
						if (HoveredFrag->IsText())
						{
							FSlateDrawElement::MakeBox(OutDrawElements, LayerId++,
								AllottedGeometry.ToPaintGeometry(
									FVector2f(HoveredFrag->GetDesiredRenderSize()), FSlateLayoutTransform(FVector2f(RootTileUpperLeft_WidgetSpace + HoveredFrag->GetLocalPosition() + FVector2D(0.0f, -HoveredTile.GetTileData().IsometricOffset + 0.0f)))),
								VplStyle().Underline, DrawEffects, FVplThemeManager::Get()->GetColorTripple(HoveredFrag->GetVstNode()).Foreground * FLinearColor(1.0f, 1.0f, 1.0f, HoveredFrag->TextAlpha));
						}
					}
				}
			}
		}

		// `nicka [ ] Off-screen indicator for cursor.
		// Paint pin
		if (CursorLoc.GetLineIndex() != INDEX_NONE)
		{
			// const FVector2D PinDrawLocation = DerivePinPosition_SnippetSpace(Program, CursorLoc) - DerivedScrollOffset - VplStyle().PinPoint;
			const FVector2D PinDrawLocation = CursorRenderLoc - DerivedScrollOffset - VplStyle().PinPoint;

			float ClampedHeat = FMath::Clamp(Heat, 0.0f, 1.0f);
			float ClampedErrorHeat = FMath::Clamp(ErrorHeat, 0.0f, 1.0f);

			const FLinearColor Glow_HeatColor = FVplThemeManager::Get()->GetCursorColor().Highlight.CopyWithNewOpacity(FMath::Max(ClampedHeat, ClampedErrorHeat));
			const FLinearColor Glow_ErrorHeatColor = FLinearColor::LerpUsingHSV(FLinearColor(FLinearColor::White), FLinearColor(1.0f, 0.0f, 0.0f, 1.0f), ClampedErrorHeat);

			FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(VplStyle().Pin_Glow->GetImageSize(), FSlateLayoutTransform(FVector2f(PinDrawLocation))), VplStyle().Pin_Glow, DrawEffects, Glow_HeatColor * Glow_ErrorHeatColor);

			// TODO: (jcotton) get pin icon that is colorless and color via theme system
			const bool bUseThemeColorForPin = false;
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(VplStyle().Pin->GetImageSize(), FSlateLayoutTransform(FVector2f(PinDrawLocation))), VplStyle().Pin, DrawEffects,
				!bUseThemeColorForPin ? FLinearColor::White : FMath::Lerp(FVplThemeManager::Get()->GetCursorColor().Primary, FLinearColor::White, ClampedHeat));

			if (const bool bRenderMultiLayerCursor = false)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(VplStyle().Pin_Highlight->GetImageSize(), FSlateLayoutTransform(FVector2f(PinDrawLocation))), VplStyle().Pin_Highlight, DrawEffects,
					FMath::Lerp(FVplThemeManager::Get()->GetCursorColor().Highlight, FLinearColor::White, ClampedHeat));

				FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(VplStyle().Pin_Shadow->GetImageSize(), FSlateLayoutTransform(FVector2f(PinDrawLocation))), VplStyle().Pin_Shadow, DrawEffects,
					FMath::Lerp(FVplThemeManager::Get()->GetCursorColor().Shadow, FLinearColor::White, ClampedHeat));
			}
		}

		// Test a render location
#if 0
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId++,
				AllottedGeometry.ToPaintGeometry(VplStyle().SolidWhite->GetImageSize() * 100.0f, FSlateLayoutTransform(TEST_LOC)),
				VplStyle().SolidWhite,
				DrawEffects,
				FLinearColor::White
			);
#endif

		FArrangedChildren ArrangedChildren(EVisibility::Visible);
		{
			// The box panel has no visualization of its own; it just visualizes its children.
			ArrangeChildren(AllottedGeometry, ArrangedChildren);
		}
		PaintArrangedChildren(Args, ArrangedChildren, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

		return LayerId;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(128.0f, 128.0f);
	}

	void OnUserScrolledHorizontal(float InScrollOffsetFraction)
	{
		const float DesiredWidth = FMath::Max(Program.DesiredSizeSu.X, TextToTile_Preview.DesiredSizeSu.X);
		SetTargetScrollOffset(FVector2D(InScrollOffsetFraction * (DesiredWidth + BetterScrollFeelPadding), TargetScrollOffset.Y));
	}

	void OnUserScrolledVertical(float InScrollOffsetFraction)
	{
		const float DesiredHeight = Program.DesiredSizeSu.Y + TextToTile_Preview.DesiredSizeSu.Y;
		SetTargetScrollOffset(FVector2D(TargetScrollOffset.X, InScrollOffsetFraction * (DesiredHeight + BetterScrollFeelPadding)));
	}

	void UpdateScrollBars()
	{
		if (VerticalScrollBar)
		{
			const float DesiredHeight = Program.DesiredSizeSu.Y + TextToTile_Preview.DesiredSizeSu.Y;
			VerticalScrollBar->SetState(TargetScrollOffset.Y / (DesiredHeight + BetterScrollFeelPadding), LastLocalWidgetSize.Y / (DesiredHeight + BetterScrollFeelPadding));
		}

		if (HorizontalScrollBar)
		{
			const float DesiredWidth = FMath::Max(Program.DesiredSizeSu.X, TextToTile_Preview.DesiredSizeSu.X);
			HorizontalScrollBar->SetState(TargetScrollOffset.X / (DesiredWidth + BetterScrollFeelPadding), LastLocalWidgetSize.X / (DesiredWidth + BetterScrollFeelPadding));
		}
	}

	void SetTargetScrollOffset(const FVector2D InScrollOffset, float LerpSpeed = 30)
	{
		const FVector2D ScrollableArea(FMath::Max(0.0f, Program.DesiredSizeSu.X - LastLocalWidgetSize.X + BetterScrollFeelPadding), FMath::Max(0.0f, Program.DesiredSizeSu.Y - LastLocalWidgetSize.Y + BetterScrollFeelPadding));

		TargetScrollOffset = FVector2D(FMath::Clamp(InScrollOffset.X, 0.0f, ScrollableArea.X), FMath::Clamp(InScrollOffset.Y, 0.0f, ScrollableArea.Y));

		UpdateScrollBars();

		if (!ScrollBlendHandle.IsValid())
		{
			ScrollBlendHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
															  [&, LerpSpeed](double InCurrentTime, float InDeltaTime)
															  {
																  Invalidate(EInvalidateWidgetReason::Paint);

																  DerivedScrollOffset = FMath::Lerp(DerivedScrollOffset, TargetScrollOffset, FMath::Clamp(LerpSpeed * InDeltaTime, 0.0f, 1.0f));

																  if (const bool DoneScrolling = ((DerivedScrollOffset - TargetScrollOffset).SizeSquared() < 2.0f))
																  {
																	  DerivedScrollOffset = TargetScrollOffset;
																	  return EActiveTimerReturnType::Stop;
																  }
																  else
																  {
																	  return EActiveTimerReturnType::Continue;
																  }
															  }));
		}
	}

	/**
	 * We rely on an invisible tile to make this schema sane.
	 * The invisible tile is small, but can be cursor-selected
	 * to support inserting at the beginning of a tile group.
	 *     |                                   |
	 *     |  .-----.     .-----.     .-----.  |
	 *   .-v--| Aye |-----| Bee |-----| See |--v-.
	 *   |    '-----'  +  '-----'  +  '-----'    |
	 *   '---------------------------------------'
	 *    [0]   [1]   [2]   [3]   [4]   [5]   [6]
	 *
	 * Only an FTextTile can be selected by the cursor.
	 */

	static FVector2D DerivePinPosition_SnippetSpace(const CSnippetView& Program, const FVplCursorLocation& CursorLoc)
	{
		FVector2D PinLocation = FVector2D::ZeroVector;

		if (Program.Lines.Num() > 0)
		{
			const int32 ValidLineIndex = FMath::Clamp(CursorLoc.GetLineIndex(), 0, Program.Lines.Num() - 1);
			const FVector2D RootTileUpperLeft_WidgetSpace = Program.Lines[ValidLineIndex]->ComputeRootTileOffset_SnippetSpace();

			if (CursorLoc.Tile.IsValid())
			{
				if (CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
				{
					const float XOffsetFromRootTile = 32.0f;
					PinLocation.Y = Program.Lines[ValidLineIndex]->GetBaseline();
					PinLocation.X = RootTileUpperLeft_WidgetSpace.X + CursorLoc.Tile->GetLocalPosition().X + XOffsetFromRootTile;
				}
				else
				{
					PinLocation =
						RootTileUpperLeft_WidgetSpace + CursorLoc.Tile->GetLocalPosition() + 0.0f * CursorLoc.Tile->RenderScale2D * 1.0f + 1.0f * FVector2D(0.5f * CursorLoc.Tile->GetDesiredLayoutSize().X + 0. * CursorLoc.Tile->RenderScale2D.X, 0.0f);
				}
			}
			else
			{
				PinLocation = RootTileUpperLeft_WidgetSpace + FVector2D(0.5f * CSnippetView::EmptyLineWidth, 0.0f);
			}
		}

		return PinLocation;
	}

	void ScrollToEnsureCursorVisible(const FVector2D& TargetCursorLoc_FieldSpace, ECursorMoveDirection MoveDirection)
	{
		//
		//             x    <--------- Any cursor movement brings it into view.
		//       +----------------+
		//       | |___margin___| |
		//       | |            | |
		//   x   |m|            |m|   <--- Any movement outside of the margin will bring cursor into view
		//       | |____________| |
		//       | |   margin   | |
		//       +----------------+
		//             x    <---------- Any cursor movement brings it into view.

		if (LastLocalWidgetSize.SizeSquared() == 0.0f)
		{
			SetTargetScrollOffset(TargetCursorLoc_FieldSpace * FVector2D(0.0f, 1.0f) + FVector2D(0.0f, -400.0f));
		}
		else
		{
			FVector2D CorrectedOffset = TargetScrollOffset;
			if (const bool bScrollingUpAboveMargin = TargetCursorLoc_FieldSpace.Y - TargetScrollOffset.Y < CursorScrollMargin)
			{
				CorrectedOffset.Y = TargetCursorLoc_FieldSpace.Y - CursorScrollMargin;
			}
			if (const bool bScrollingDownBelowMargin = TargetScrollOffset.Y + LastLocalWidgetSize.Y - TargetCursorLoc_FieldSpace.Y < CursorScrollMargin)
			{
				CorrectedOffset.Y = TargetCursorLoc_FieldSpace.Y + CursorScrollMargin - LastLocalWidgetSize.Y;
			}
			if (const bool bScrollingRightOfMargin = TargetScrollOffset.X + LastLocalWidgetSize.X - TargetCursorLoc_FieldSpace.X < CursorScrollMargin)
			{
				CorrectedOffset.X = TargetCursorLoc_FieldSpace.X + CursorScrollMargin - LastLocalWidgetSize.X;
			}
			if (const bool bScrollingLeftOfMargin = TargetCursorLoc_FieldSpace.X - TargetScrollOffset.X < CursorScrollMargin)
			{
				CorrectedOffset.X = TargetCursorLoc_FieldSpace.X - CursorScrollMargin;
			}

			if (!CorrectedOffset.Equals(TargetScrollOffset))
			{
				SetTargetScrollOffset(CorrectedOffset);
			}
		}
	}

	//
	// DELEGATE SETS AND CALLS
	//

	virtual void SetOnTileCursorChangedDelayed(FOnTileCursorChanged TileCursorChangedHandler) override
	{
		OnTileCursorChangedDelayed = TileCursorChangedHandler;
	}

	void SignalTileCursorChanged(ESelectInfo::Type SelectionInfo)
	{
		// Set up mechanism for delayed notification
		TileCursorChangedTimer.Reset();	   // If timer was already running then get rid of it so the timer can be restarted

		if (OnTileCursorChangedDelayed.IsBound())
		{
			// Timer is removed if view is destroyed so raw pointer should be okay
			SVplWidget* VPLView = this;
			TileCursorChangedTimer = RegisterActiveTimer(0.5f, FWidgetActiveTimerDelegate::CreateLambda(
																   [VPLView, SelectionInfo](double InCurrentTime, float InDeltaTime)
																   {
																	   if (VPLView->GetOnTileCursorChangedDelayed().IsBound())
																	   {
																		   VPLView->GetOnTileCursorChangedDelayed().Execute(VPLView->GetCursorLocation().Tile, SelectionInfo);
																	   }

																	   return EActiveTimerReturnType::Stop;
																   }));
		}
	}

	virtual void SetSave(FOnSave SaveHandler) override
	{
		OnSave = SaveHandler;
	}

	virtual void SetLoad(FOnLoad LoadHandler) override
	{
		OnLoad = LoadHandler;
	}

	virtual void SetGoToDef(FOnGoToDef GoToDefHandler) override
	{
		OnGoToDef = GoToDefHandler;
	}

	virtual void SetGetErrorWidget(FOnGetErrorWidget OnGetErrorWidgetHandler) override
	{
		OnGetErrorWidget = OnGetErrorWidgetHandler;
	}

	virtual void SaveFile() override
	{
		if (OnSave.IsBound())
		{
			OnSave.Execute();
		}
	}

	virtual void LoadFile() override
	{
		if (OnLoad.IsBound())
		{
			OnLoad.Execute();
		}
	}

	void GoToDef(const uLang::VerseAssist::SDefinition& Definition)
	{
		if (OnGoToDef.IsBound())
		{
			OnGoToDef.Execute(Definition);
		}
	}

	TSharedPtr<IErrorListWidget> GetErrorWidget() const
	{
		if (OnGetErrorWidget.IsBound())
		{
			return OnGetErrorWidget.Execute();
		}
		return TSharedPtr<IErrorListWidget>(nullptr);
	}

	void MoveCursor(const ECursorMoveDirection Direction) override
	{
		if (CursorLoc.Tile.IsValid() && (History.Num() == 0 || History.Last() != CursorLoc.Tile) && Direction != ECursorMoveDirection::Left && Direction != ECursorMoveDirection::Right)
		{
			const int32 idx = History.Num();
			History.RemoveAt(HistoryIdx + 1, idx - (HistoryIdx + 1));
			History.Add(CursorLoc.Tile);
			HistoryIdx = History.Num() - 1;
		}

		MoveCursor(Direction, false);
	}

	Verse::Vst::TNodePtr<Verse::Vst::Node> GetSelectedVstNode() final
	{
		if (CursorLoc.Tile.IsValid() && CursorLoc.Tile->GetVstNode().IsValid())
		{
			return CursorLoc.Tile->GetVstNode();
		}
		else
		{
			return nullptr;
		}
	}

	void MoveCursor(int32 HistoryIndex, bool bUpdateIndex)
	{
		if (bUpdateIndex)
		{
			HistoryIdx = HistoryIndex;
		}

		if (History.Num() > HistoryIndex && HistoryIndex >= 0)
		{
			MoveCursor(History[HistoryIndex]->GetVstNode()->GetSharedSelf(), false);
		}
	}

	TArray<TSharedPtr<Verse::FTile>> History;
	int32 HistoryIdx = -1;

	// TODO: (YiLiangSiew) Cursor movement needs to be based on locus. "Where am I?", then move that row/column as needed,
	// then find the VST node from there and select it. This entire method of having a tile -> line -> snippet map is not
	// accurate across several edge cases.
	void MoveCursor(ECursorMoveDirection Direction, bool bShift)
	{
		if (!CursorControlPolicy.IsValid())
		{
			return;
		}

		CSnippetView* CurrentSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;

		// Fade in animation
		if (CurrentSnippet && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
		{
			// fire off bounce when a tile is touched (on tile and all children)
			FTileLoc FirstTile{CursorLoc.Line, CursorLoc.Tile};
			Vst::TNodeRef<FVstNode> Node = CursorLoc.Tile->GetVstNode();
			FTileRange* Range = CurrentSnippet->VstToTile.Find(Node);

			if (ensureAlways(Range))
			{
				FVplAnimation Anim =
					FVplAnimation(0.2f, *Range, CurrentSnippet).InterpFunction(EInterpFunction::BasicCubic).AnimateRecursively(false).OverrideColor((FLinearColor::White * 10.12f).CopyWithNewOpacity(1.0f)).bHeatUp(true).bReverse(false);

				PlayAnim(MakeShared<FVplAnimation>(Anim));
			}
		}

		// in the case that the node we were looking at was deleted, lets find the snippet for another tile on that row, if that
		// fails just go to snippet 0
		if (!CurrentSnippet)
		{
			if (CursorLoc.Line.IsValid() && CursorLoc.Line->AccessTiles().Num() > 0)
			{
				CurrentSnippet = FindMutableSnippetViewForTile(CursorLoc.Line->AccessTiles()[0]);
			}
			else
			{
				// NOTE: (YiLiangSiew) If we haven't yet moved the cursor (i.e. just typed a string in the NTM search field),
				// decide which snippet to use.
				if ((CursorLoc.GetLineIndex() == INDEX_NONE && TextToTile_Preview.Lines.Num() > 0) || Program.Lines.Num() == 0)
				{
					CurrentSnippet = &TextToTile_Preview;
				}
				else
				{
					CurrentSnippet = &Program;
				}
			}
		}
		if (!CurrentSnippet || CursorLoc.GetLineIndex() == INDEX_NONE)
		{
			if (!CurrentSnippet)
			{
				CurrentSnippet = &Program;
			}

			CursorLoc.Line = TSharedPtr<FTileLine>();
			CursorLoc.Tile = TSharedPtr<FTile>();

			// Try for the first valid tile that we can put a cursor on
			if (CurrentSnippet->Lines.Num() > 0)
			{
				TArray<TSharedRef<FTile>> NavableTiles = GatherTextTiles_DepthFirst(CurrentSnippet->Lines[0]->GetTiles(), CursorControlPolicy);
				if (NavableTiles.Num() > 0)
				{
					CursorLoc.Tile = NavableTiles[0];
				}
			}
			else
			{
				return;
			}
		}

		const bool bXOffsetAdjustedByUser = !(LastMoveDirection == ECursorMoveDirection::Up || LastMoveDirection == ECursorMoveDirection::Down);
		LastMoveDirection = Direction;

		switch (Direction)
		{
			case ECursorMoveDirection::StartOfLine:
			case ECursorMoveDirection::EndOfLine:
			{
				if (CursorLoc.Tile.IsValid() && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
				{
					const TSharedRef<FTileLine> CurrentLine = CurrentSnippet->Lines[CursorLoc.GetLineIndex()];
					TArray<TSharedRef<FTile>> DepthFirstTiles = GatherTextTiles_DepthFirst(CurrentLine->GetTiles(), CursorControlPolicy);
					if (DepthFirstTiles.Num() > 0)
					{
						CursorLoc.Tile = (Direction == ECursorMoveDirection::StartOfLine) ? DepthFirstTiles[0] : DepthFirstTiles.Last();
					}
				}
			}
			break;

			case ECursorMoveDirection::Left:
			case ECursorMoveDirection::Right:
			{
				if (Direction == ECursorMoveDirection::Left && bShift)
				{
					bool bFoundOpenScope = false;
					for (int32 x = CursorLoc.GetLineIndex() - 1; x >= 0; x--)
					// while (!bFoundOpenScope)
					{
						if (Program.Lines[x]->GetScopesOpened().Num() > 0)
						{
							MoveCursor(Program.Lines[x]->GetScopesOpened()[0].Pin()->GetVstNode(), false);
							return;
						}
					}
				}
				else if (Direction == ECursorMoveDirection::Right && bShift)
				{
					bool bFoundOpenScope = false;
					for (int32 x = CursorLoc.GetLineIndex() + 1; Program.Lines.Num() > x; x++)
					// while (!bFoundOpenScope)
					{
						if (Program.Lines[x]->GetScopesOpened().Num() > 0)
						{
							MoveCursor(Program.Lines[x]->GetScopesOpened()[0].Pin()->GetVstNode(), false);
							return;
						}
					}
				}

				if (CursorLoc.InterlineSelection != FVplCursorLocation::EInterlineSelection::Interline)
				{
					int32 SelectedTileIndex = INDEX_NONE;
					TArray<TSharedRef<FTile>> DepthFirstTiles;

					const TSharedPtr<FTileLine> CurrentLine = CursorLoc.Line;
					if (/*const bool bLineNotEmpty = */ CurrentLine.IsValid() && CurrentLine->GetTiles().Num() > 0)
					{
						DepthFirstTiles = GatherTextTiles_DepthFirst(CurrentLine->GetTiles(), CursorControlPolicy);
						SelectedTileIndex = DepthFirstTiles.IndexOfByKey(CursorLoc.Tile);
						//@sree - The cursor should not be getting in this state due to mini new lines
						ensure(SelectedTileIndex != INDEX_NONE);
						if (SelectedTileIndex == INDEX_NONE)
						{
							UE_LOGF(LogVisualVerse, Warning, "Warning: Invalid Cursor Loc!");
						}
						else
						{
							if (ECursorMoveDirection::Left == Direction)
							{
								SelectedTileIndex -= 1;
							}
							else
							{
								SelectedTileIndex += 1;
							}
						}
					}

					if (DepthFirstTiles.IsValidIndex(SelectedTileIndex))
					{
						CursorLoc.Tile = DepthFirstTiles[SelectedTileIndex];
					}
					else	// Go to different line due to horizontal cursor movement
					{
						if (Direction == ECursorMoveDirection::Left)
						{
							if (CursorLoc.GetLineIndex() > 0)
							{
								const TSharedRef<FTileLine> PreviousLine = CurrentSnippet->Lines[CursorLoc.GetLineIndex() - 1];
								TArray<TSharedRef<FTile>> NewLine_DepthFirstTiles = GatherTextTiles_DepthFirst(PreviousLine->GetTiles(), CursorControlPolicy);
								if (NewLine_DepthFirstTiles.Num() > 0)
								{
									CursorLoc.Line = PreviousLine;
									CursorLoc.Tile = NewLine_DepthFirstTiles.Last();
								}
							}
						}
						else	// if (Direction == ECursorMoveDirection::Right)
						{
							if (CursorLoc.GetLineIndex() < CurrentSnippet->Lines.Num() - 1)
							{
								const TSharedRef<FTileLine> NextLine = CurrentSnippet->Lines[CursorLoc.GetLineIndex() + 1];
								TArray<TSharedRef<FTile>> NewLine_DepthFirstTiles = GatherTextTiles_DepthFirst(NextLine->GetTiles(), CursorControlPolicy);
								if (NewLine_DepthFirstTiles.Num() > 0)
								{
									CursorLoc.Line = NextLine;
									CursorLoc.Tile = NewLine_DepthFirstTiles[0];
								}
							}
						}
					}
					break;
				}
			}

			case ECursorMoveDirection::Up:
			case ECursorMoveDirection::Down:
			{
				if (bXOffsetAdjustedByUser)
				{
					XOffsetOfLastMovement = DerivePinPosition_SnippetSpace(*CurrentSnippet, CursorLoc).X;
				}

				if (ensureAlways(CursorControlPolicy.IsValid()) && ensureAlways(CurrentSnippet))
				{
					IVplCursorControlPolicy::EVerticalNavDir NavDir = (Direction == ECursorMoveDirection::Up) ? IVplCursorControlPolicy::EVerticalNavDir::CursorNav_Up : IVplCursorControlPolicy::EVerticalNavDir::CursorNave_Down;

					TArray<const CSnippetView*> Snippets = TArray<const CSnippetView*>{&TextToTile_Preview, &Program};

					CursorControlPolicy->HandleVerticalNav(NavDir, *CurrentSnippet, Snippets, XOffsetOfLastMovement, CursorLoc);
				}
			}
			break;
			case ECursorMoveDirection::Refresh:
			default:
				break;
		};

		UpdateCursorLoc(Direction, true, true);
		// The cursor may have changed snippets
		CurrentSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;

		// @TODO-uLang: May need to pass in different types of selection causes to MoveCursor() to get more detailed info.
		SignalTileCursorChanged(ESelectInfo::OnNavigation);

		// Bounce animation
		if (CurrentSnippet && CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::LeadingNode)
		{
			// fire off bounce when a tile is touched (on tile and all children)
			FTileLoc FirstTile{CursorLoc.Line, CursorLoc.Tile};
			Vst::TNodeRef<FVstNode> Node = CursorLoc.Tile->GetVstNode();
			FTileRange* Range = CurrentSnippet->VstToTile.Find(Node);

			if (ensureAlways(Range))
			{
				FVplAnimation Anim = FVplAnimation(.2f, *Range, CurrentSnippet)
										 //.RenderScaleStart(FVector2D(1.03f, 1.1f))
										 //.LayoutScaleStart(FVector2D(1.00f, 1.0f))
										 .InterpFunction(EInterpFunction::BasicCubic)
										 .AnimateRecursively(false)
										 .OverrideColor((FLinearColor::White * 10.12f).CopyWithNewOpacity(1.0f))
										 .bHeatUp(true)
										 .bReverse(true);

				PlayAnim(MakeShared<FVplAnimation>(Anim));
			}
		}

		// Retreive the last tile on the current line
		if (CursorLoc.Line.IsValid() && CurrentSnippet && bSaveLastTileOnLine)
		{
			const TSharedRef<FTileLine> CurrentLine = CurrentSnippet->Lines[CursorLoc.GetLineIndex()];
			TArray<TSharedRef<FTile>> DepthFirstTiles = GatherTextTiles_DepthFirst(CurrentLine->GetTiles(), CursorControlPolicy);
			LastTileOnCurrentLine = DepthFirstTiles.Last();
		}

		if (CursorLoc.Tile.IsValid())
		{
			Vst::TNodeRef<Vst::Node> CursorNode = CursorLoc.Tile->GetVstNode();
		}
		else
		{
			DebugStringSema = FString("Err - Null Tile");
		}

		// Populate editable text box with current text
		if (CursorLoc.Tile.IsValid() && EditableTextBox.IsValid() && CursorLoc.InterlineSelection != FVplCursorLocation::EInterlineSelection::Interline)
		{
			const Vst::TNodeRef<Vst::Node> CursorNode = CursorLoc.Tile->GetVstNode();
			if (const Vst::TNodeRef<Vst::CAtom>& NodeAsAtom = CursorNode.As<Vst::CAtom>())
			{
				if (CursorNode->IsA<Verse::Vst::Identifier>() || CursorNode->IsA<Verse::Vst::Comment>())
				{
					const uLang::CUTF8String& VstNodeSourceText = Verse::PrettyPrintVst(CursorNode);
					const FString& VstNodeSourceString = FULangConversionUtils::ULangStrToFString(*VstNodeSourceText);
					EditableTextBox->SetText(FText::FromString(VstNodeSourceString));
				}
			}
		}
	}

	bool SearchForMatchingTile(const Vst::TNodeRef<FVstNode> Node, bool bRecordMove)
	{
		if (CSnippetView* CurrentSnippet = FindMutableSnippetViewForVst(Node))
		{
			if (const FTileRange* Range = CurrentSnippet->VstToTile.Find(Node))
			{
				FTileTraceResult NewLoc;
				NewLoc.Line = Range->GetFirst().Line;
				NewLoc.Tile = Range->GetFirst().Tile;
				NewLoc.TraceSnippet = CurrentSnippet;
				if (!CursorControlPolicy->HandleLeftMouseDownNav(*CurrentSnippet, CursorLoc, NewLoc))
				{
					return false;
				}
				if (bRecordMove)
				{
					int32 idx = History.Num();
					History.RemoveAt(HistoryIdx + 1, idx - (HistoryIdx + 1));
					History.Add(Range->GetFirst().Tile);
					HistoryIdx = History.Num() - 1;
				}
				UpdateCursorLoc(ECursorMoveDirection::Refresh, true, true);
				SignalTileCursorChanged(ESelectInfo::Direct);
				return true;
			}
		}

		return false;
	}

	bool MoveCursor(Verse::Vst::TNodeRef<Verse::Vst::Node> Node, bool bRecordMove) override
	{
		if (SearchForMatchingTile(Node, bRecordMove))
		{
			return true;
		}

		// Crawl up parents looking for the first node that has a selectedable tile.
		Vst::TNodeRef<FVstNode> CurrNode = Node;
		while (CurrNode->AccessParent() != nullptr)
		{
			CurrNode = CurrNode->AccessParent()->GetSharedSelf();
			if (SearchForMatchingTile(CurrNode, bRecordMove))
			{
				return true;
			}
		}

		return false;
	}

	void UpdateCursorLoc(ECursorMoveDirection Direction, bool bScrollToEnsureCursorVisible, bool bAccumlateMovementForHeat)
	{
		if (!CursorLoc.Tile.IsValid())
		{
			return;
		}

		const CSnippetView* TargetSnippet = FindSnippetViewForTile(CursorLoc.Tile.ToSharedRef());
		if (TargetSnippet == nullptr)
		{
			return;
		}

		// Cursor position updated at this point;
		// Now, animate the cursor for better UX

		// Smooth cursor motion
		const FVector2D CursorStartRenderLoc_FieldSpace = CursorRenderLoc;
		const FVector2D CursorTargetRenderLoc_FieldSpace = DerivePinPosition_SnippetSpace(*TargetSnippet, CursorLoc) + TargetSnippet->GetBoardSpacePosition();
		const double CursorBlendStartSeconds = FSlateApplication::Get().GetCurrentTime();

		if (bScrollToEnsureCursorVisible)
		{
			// Scroll to keep the view on the cursor.
			ScrollToEnsureCursorVisible(CursorTargetRenderLoc_FieldSpace, Direction);
		}

		CursorBlendHandle.Reset();
		CursorBlendHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
														  [&, CursorStartRenderLoc_FieldSpace, CursorTargetRenderLoc_FieldSpace, CursorBlendStartSeconds](double InCurrentTime, float InDeltaTime)
														  {
															  Invalidate(EInvalidateWidgetReason::Paint);

															  static const float BLEND_TIME = 0.05f;
															  const float Progress = FMath::Clamp<float>((InCurrentTime - CursorBlendStartSeconds) / BLEND_TIME, 0.0f, 1.0f);

															  if (const bool bAnimComplete = Progress >= 1.0f)
															  {
																  CursorRenderLoc = CursorTargetRenderLoc_FieldSpace + FVector2D(GetLeftGutterPadding(), 0);
																  return EActiveTimerReturnType::Stop;
															  }
															  else
															  {
																  // Coefficients for easing functions generated using Timothee Groleau's
																  // Easing Function Generator (http://www.timotheegroleau.com/Flash/experiments/easing_function_generator.htm)
																  const float t = Progress;
																  const float ts = t * t;
																  const float tc = ts * t;
																  const float CubicEaseOut = tc - 3 * ts + 3 * t;

																  CursorRenderLoc = FMath::Lerp(CursorStartRenderLoc_FieldSpace, CursorTargetRenderLoc_FieldSpace + FVector2D(GetLeftGutterPadding(), 0), CubicEaseOut);
																  return EActiveTimerReturnType::Continue;
															  }
														  }));

		if (bAccumlateMovementForHeat)
		{
			// Heat and Glow feedback
			static const float HeatUpRate = 0.2f;
			static const float CoolDownCoeff = 3.0f;
			Heat += HeatUpRate;
			if (!CursorHeatCooldown.IsValid())
			{
				CursorHeatCooldown = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
																   [&](double InCurrentTime, float InDeltaTime)
																   {
																	   Invalidate(EInvalidateWidgetReason::Paint);

																	   Heat = FMath::Lerp(Heat, 0.0f, FMath::Clamp(CoolDownCoeff * InDeltaTime, 0.0f, 1.0f));

																	   if (const bool CooledOff = FMath::IsNearlyZero(Heat, 0.01f))
																	   {
																		   Heat = 0.0f;
																		   return EActiveTimerReturnType::Stop;
																	   }
																	   else
																	   {
																		   return EActiveTimerReturnType::Continue;
																	   }
																   }));
			}

			// animate line selection
			if (TargetSnippet && TargetSnippet->Lines.IsValidIndex(CursorLoc.GetLineIndex()))
			{
				const TSharedPtr<FTileLine> HoveredLine = CursorLoc.Line;
				const float PreviousLineBaseline = CursorLoc.GetLineIndex() == 0 ? CSnippetView::InterLinePadding : TargetSnippet->Lines[CursorLoc.GetLineIndex() - 1]->GetBaseline() + CSnippetView::InterLinePadding;
				const float HoveredBottom = HoveredLine->GetBaseline() + CSnippetView::InterLinePadding;
				const FLinearColor HoveredLineColor = FVplThemeManager::Get()->GetDefaultColor().Border.CopyWithNewOpacity(0.1f);

				FVector2D TargetUpperLeft = TargetSnippet->GetBoardSpacePosition() + FVector2D(0.0f, PreviousLineBaseline);
				FVector2D TargetLineSize = FVector2D(FMath::Max(TargetSnippet->DesiredSizeSu.X + InterlineRightPadding, InterLineMinWidth), HoveredBottom - PreviousLineBaseline);

				if (CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
				{
					TargetUpperLeft.Y = TargetUpperLeft.Y + TargetLineSize.Y - InterlineHeight - InterlinePaddingFromBaseline;
					TargetLineSize.Y = InterlineHeight;
				}
				else
				{
					const float FullLineShorter = 5.0f;
					const float FullLineOffset = -3.0f;
					TargetUpperLeft.Y += FullLineOffset;
					TargetLineSize.Y -= FullLineShorter;
				}

				const bool bIsScopeTile = CursorLoc.InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline && CursorLoc.Tile.IsValid() && (CursorLoc.Tile->GetVstNode()->GetElementType() == EVstNodeType::FlowIf);
				TargetUpperLeft.X = CursorLoc.Line->ComputeRootTileOffset_SnippetSpace().X - CSnippetView::LineIndent * 2.2f + (bIsScopeTile ? CSnippetView::LineIndent * 1.0f : 0.0f);

				FVector2D TargetActionMenuLoc = TargetUpperLeft * FVector2D(1.0f, 1.0f);	// +FVector2D(10.0f, 000.0f);

				const float AMLeftPadding = 30.0f;
				const CSnippetView* CurrentSnippet = CursorLoc.Tile.IsValid() ? FindSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
				if (CurrentSnippet && !CursorControlPolicy->IsInterLineNavable())
				{
					for (int iter = 0; iter < 3; iter++)
					{
						if (iter + CursorLoc.GetLineIndex() >= CurrentSnippet->Lines.Num())
							break;

						const TSharedRef<FTileLine> CurrentLine = CurrentSnippet->Lines[CursorLoc.GetLineIndex() + iter];
						TArray<TSharedRef<FTile>> DepthFirstTiles = GatherTextTiles_DepthFirst(CurrentLine->GetTiles(), CursorControlPolicy);
						if (DepthFirstTiles.Num() > 0)
						{
							TargetActionMenuLoc.X = FMath::Max(TargetActionMenuLoc.X, AMLeftPadding + DepthFirstTiles.Last()->GetLocalPosition().X + DepthFirstTiles.Last()->GetDesiredLayoutSize().X);
						}
					}
				}

				const FVector2D StartLineSize = Interline_RenderScale;
				const FVector2D StartUpperLeft = Interline_RenderPosition;
				const FVector2D StartActionMenu_RenderPosition = ActionMenu_RenderPosition;

				const double InterpStartTime = FSlateApplication::Get().GetCurrentTime();

				InterlineLerpHandle.Reset();
				InterlineLerpHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
																	[&, StartLineSize, TargetLineSize, StartUpperLeft, TargetUpperLeft, StartActionMenu_RenderPosition, TargetActionMenuLoc, InterpStartTime](double InCurrentTime, float InDeltaTime)
																	{
																		Invalidate(EInvalidateWidgetReason::Paint);

																		static const float BLEND_TIME = 0.15f;
																		const float t = FMath::Clamp<float>((InCurrentTime - InterpStartTime) / BLEND_TIME, 0.0f, 1.0f);
																		const float InterpValue = BounceCurve(t, BasicCubic);

																		if (const bool bAnimComplete = t >= 1.0f)
																		{
																			Interline_RenderScale = TargetLineSize;
																			Interline_RenderPosition = TargetUpperLeft;
																			ActionMenu_RenderPosition = TargetActionMenuLoc;

																			return EActiveTimerReturnType::Stop;
																		}

																		Interline_RenderScale = FMath::Lerp(StartLineSize, TargetLineSize, InterpValue);
																		Interline_RenderPosition = FMath::Lerp(StartUpperLeft, TargetUpperLeft, InterpValue);
																		ActionMenu_RenderPosition = FMath::Lerp(StartActionMenu_RenderPosition, TargetActionMenuLoc, FMath::Clamp(InterpValue * 1.2f, 0.0f, 1.0f));

																		return EActiveTimerReturnType::Continue;
																	}));
			}
		}
	}

public:
	// TODO: (YiLiangSiew) Re-organize this entire file.

	// !nicka : this should be private, and we should use Invalidation path to sync Vst&VplWidget
	void RebuildViewAndUpdateCursor() override
	{
		CSnippetView& CursorSnippet = TextToTile_Model.GetVst()->IsEmpty() ? Program : TextToTile_Preview;
		RebuildViewAndUpdateCursor(CursorSnippet);
	}

	void RebuildViewAndUpdateCursor(CSnippetView& Snippet)
	{
		const bool bHaveValidCursorLoc = CursorLoc.GetLineIndex() != INDEX_NONE && CursorLoc.InterlineSelection != FVplCursorLocation::EInterlineSelection::Interline;
		if (bHaveValidCursorLoc)
		{
			// Attempt to preserve mouse selection state.

			int32 SelectedTileIndex = INDEX_NONE;
			if (Snippet.Lines.Num() > 0)
			{
				int32 SafeLineIndex = CursorLoc.GetLineIndex() < Snippet.Lines.Num() ? CursorLoc.GetLineIndex() : Snippet.Lines.Num() - 1;
				const TArray<TSharedRef<FTile>>& DepthFirstTiles = GatherTextTiles_DepthFirst(Snippet.Lines[SafeLineIndex]->GetTiles(), CursorControlPolicy);
				const TSharedRef<FTileLine> Line = Snippet.Lines[SafeLineIndex];
				SelectedTileIndex = DepthFirstTiles.IndexOfByKey(CursorLoc.Tile);
			}

			Snippet.RebuildView(LastDPIScale);

			CSnippetView* CursorSnippet = CursorLoc.Tile->GetVstNode()->FindSnippet() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;
			if ((!CursorSnippet || CursorSnippet == &Snippet) && Snippet.Lines.Num() > 0)
			{
				// Get the new tiles from the rebuilt view, update the cursor to use this
				int32 SafeLineIndex = CursorLoc.GetLineIndex() < Snippet.Lines.Num() ? CursorLoc.GetLineIndex() : FMath::Max(Snippet.Lines.Num() - 1, 0);
				if (SafeLineIndex == INDEX_NONE)
				{
					CursorLoc.Tile.Reset();
					CursorLoc.InterlineSelection = FVplCursorLocation::EInterlineSelection::LeadingNode;
				}
				else
				{
					const TArray<TSharedRef<FTile>>& RebuiltDepthFirstTiles = GatherTextTiles_DepthFirst(Snippet.Lines[SafeLineIndex]->GetTiles(), CursorControlPolicy);
					if (RebuiltDepthFirstTiles.Num() > 0)
					{
						CursorLoc.Tile = RebuiltDepthFirstTiles.Num() > SelectedTileIndex && SelectedTileIndex != INDEX_NONE ? RebuiltDepthFirstTiles[SelectedTileIndex] : RebuiltDepthFirstTiles[0];
					}
				}

				if (CursorLoc.GetLineIndex() != SafeLineIndex)
				{
					CursorLoc.Line = Snippet.Lines[SafeLineIndex];
					if ((CursorControlPolicy && CursorControlPolicy->IsInterLineNavable()) || (CursorLoc.Tile && CursorLoc.Tile->IsScopeClose()))
					{
						CursorLoc.InterlineSelection = FVplCursorLocation::EInterlineSelection::Interline;
					}
					else
					{
						CursorLoc.InterlineSelection = FVplCursorLocation::EInterlineSelection::LeadingNode;
					}
				}

				UpdateCursorLoc(ECursorMoveDirection::Refresh, true, true);
			}
		}
		else
		{
			// TODO: (YiLiangSiew) Why don't we just expose `SVplHost`? Then I don't have to extend `IVplHost` with
			// yet another virtual function.
			if (bIsTileMenu)
			{
				// TODO: (YiLiangSiew) This is not ideal. Right now the flow is like so:
				// OnComplete --> SCompletionItem[] --> Refresh_Impl --> MenuSource --> Compiled into VstSnippet --> each
				// VstNode rendered as a box Better idea: OnComplete --> SCompletionItem[] --> render each item as a box
				// However, this is au stopgap intermediate as I'm not sure what other ramifications might happen if we stop
				// compiling it to Vst
				const uLang::TArray<uLang::VerseAssist::SCompletionItem>& Completions = static_cast<const FVplTileMenuSource&>(this->Model->GetDataSource().Get()).GetCompletions();
				Snippet.RebuildNTMView(LastDPIScale, Completions);
			}
			else
			{
				Snippet.RebuildView(LastDPIScale);
			}
		}
	}

	~SVplWidget()
	{
		VplUICommands::Unregister();
	}

private:
	CSnippetView Program;
	TSharedPtr<CVplModel> Model;

public:
	virtual TSharedRef<SWidget> AsWidget() override
	{
		return SharedThis(this);
	}

	virtual TSharedPtr<CVplModel> GetModel() override
	{
		return Model;
	}

	virtual uLang::TSPtr<VplTextBuffer::VplTextBufferDataOpaque> GetModelTextBuffer() const override
	{
		return this->Model->GetTextBuffer();
	}

private:
	void SearchTileArray(const FText& Text, TArray<TSharedRef<Verse::FTile>>& Tiles, TArray<Vst::TNodeRef<FVstNode>>& OutNodes)
	{
		for (auto Tile : Tiles)
		{
			if (Tile->IsGroup())
			{
				SearchTileArray(Text, Tile->AsGroup().Tiles, OutNodes);
			}
			if (Tile->IsText())
			{
				if (Tile->AsText().Text.ToLower().ToString().Contains(Text.ToLower().ToString()))
				{
					OutNodes.Add(Tile->GetVstNode());
				}
			}
		}
	}

	void SearchText(const FText& Text, TArray<Vst::TNodeRef<FVstNode>>& OutNodes)
	{
		CSnippetView* CurrentSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;

		if (CurrentSnippet)
		{
			for (auto Line : CurrentSnippet->Lines)
			{
				SearchTileArray(Text, Line->AccessTiles(), OutNodes);
			}
		}
	}

	virtual bool RequestSearchText(const FText& Text, bool bSelectNextResult) override
	{
		CSnippetView* CurrentSnippet = CursorLoc.Tile.IsValid() ? FindMutableSnippetViewForTile(CursorLoc.Tile.ToSharedRef()) : nullptr;

		// in the case that the node we were looking at was deleted, lets find the snippet for another tile on that row, if that fails just go to snippet 0
		if (!CurrentSnippet && CursorLoc.Line.IsValid() && CursorLoc.Line->AccessTiles().Num() > 0)
		{
			CurrentSnippet = FindMutableSnippetViewForTile(CursorLoc.Line->AccessTiles()[0]);
		}
		else
		{
			const auto& SnippetViews = TArray<CSnippetView*>{&Program, &TextToTile_Preview};
			if (SnippetViews.Num() > 0)
			{
				CurrentSnippet = SnippetViews[0];
			}
		}

		if (bSelectNextResult)
		{
			if (FoundTiles.Num() == 0)
			{
				FoundTiles.Empty();
				SearchText(Text, FoundTiles);
			}
			else
			{
				bool bNavSuccess = RequestNav(FoundTiles[SearchResultIndexOffset]);
				if (!bNavSuccess)
				{
					FoundTiles.Empty();
					SearchText(Text, FoundTiles);
					this->SearchResultIndexOffset = 0;
					return RequestSearchText(Text, bSelectNextResult);
				}
			}

			if (Text.EqualTo(LastSearch))
			{
				SearchResultIndexOffset = ((SearchResultIndexOffset + 1) >= FoundTiles.Num()) ? 0 : SearchResultIndexOffset + 1;
			}
			else
			{
				LastSearch = Text;
				{
					SearchResultIndexOffset = 0;
				}
			}

			if (FoundTiles.Num() > 0 && FoundTiles[SearchResultIndexOffset].IsValid())
			{
				RequestNav(FoundTiles[SearchResultIndexOffset]);
			}
		}

		SearchQuery = Text;

		return true;
	}

	virtual bool RequestHighlightText(const FText& Text) override
	{
		SearchQuery = Text;

		return true;
	}

	virtual bool RequestInsertText(const uLang::CUTF8String& Text) override
	{
		if (Text.IsEmpty())
		{
			return true;
		}
		const EPasteTextOptions PasteType = this->DeterminePasteTextType();
		return PasteText(Text, PasteType);
	}

	virtual bool RequestReplaceText(const uLang::CUTF8String& Text) override
	{
		return PasteText(Text, EPasteTextOptions::Replace);
	}

	/**
	 * This is called whenever text is typed in the New Tile Menu (NTM).
	 *
	 * @param Text 	The text typed.
	 *
	 * @return 		`true` if the function succeeded, `false` if an error occurred.
	 */
	virtual bool RequestPreviewText(const uLang::CUTF8String& Text) override
	{
		this->PreviewText = Text;
		// NOTE: (YiLiangSiew) This is no longer necessary because the filter text is now inserted in
		// the `MenuSource` member of the NTM's data source, and thus it gets parsed automatically into a
		// VST snippet; it will thus show up as a tile preview on its own.
		return true;
	}

	virtual bool RequestNav(const FNavigationEvent& InNavigationEvent) override
	{
		if (InNavigationEvent.GetNavigationType() == EUINavigation::Down)
		{
			MoveCursor(ECursorMoveDirection::Down);
			return true;
		}
		else if (InNavigationEvent.GetNavigationType() == EUINavigation::Up)
		{
			MoveCursor(ECursorMoveDirection::Up);
			return true;
		}
		else if (InNavigationEvent.GetNavigationType() == EUINavigation::Left)
		{
			MoveCursor(ECursorMoveDirection::Left);
			return true;
		}
		else if (InNavigationEvent.GetNavigationType() == EUINavigation::Right)
		{
			MoveCursor(ECursorMoveDirection::Right);
			return true;
		}

		return false;
	}

	virtual bool CanInsertText() override
	{
		return CanInsertTextAtCursor();
	}

	int32 GetLineNumber()
	{
		if (CursorLoc.Line)
		{
			return CursorLoc.Line->GetLineIndex();
		}
		return 1;
	}

	virtual FVplCursorLocation* GetCursorLoc() override
	{
		return &CursorLoc;
	}

	void OnInlineTextChanged(const FText& InText, ETextCommit::Type)
	{
		if (CursorLoc.Tile.IsValid())
		{
			const FString& InString = InText.ToString();
			uLang::CUTF8String InStringULang = FULangConversionUtils::FStringToULangStr(InString);
			PasteText(InStringULang, EPasteTextOptions::Replace);
		}
	}

	virtual bool RequestNav(const FKeyEvent& InKeyEvent) override
	{
		return OnKeyDown(GetCachedGeometry(), InKeyEvent).IsEventHandled();
	}

	virtual bool RequestNav(Vst::TNodeRef<FVstNode> VstNode) override
	{
		return MoveCursor(VstNode, true);
	}

	virtual bool RequestNav(Vst::TNodePtr<FVstNode> VstNode) override
	{
		if (VstNode.IsValid())
		{
			return MoveCursor(VstNode.Get()->GetSharedSelf(), true);
		}

		return false;
	}

	bool RequestNavToHoveredCursorLoc()
	{
		const CSnippetView* HoveredSnippet = HoveredLoc.TraceSnippet;
		CursorControlPolicy->HandleLeftMouseDownNav(*HoveredSnippet, CursorLoc, HoveredLoc);
		return true;
	}

	virtual bool RequestNav(int32 LineNumber) override
	{
		ensureMsgf(LineNumber >= 0, TEXT("If triggered, we are attempting to go to a line that was not initialized, was the line we wanted not cached?"));
		if (LineNumber >= 0 && Program.Lines.Num() > LineNumber && Program.Lines[LineNumber]->AccessTiles().Num() > 0)
		{
			TSharedRef<Verse::FTile> HeadTile = Program.Lines[LineNumber]->AccessTiles()[0];
			RequestNav(HeadTile->GetVstNode());
			CursorLoc.InterlineSelection = FVplCursorLocation::EInterlineSelection::LeadingNode;
			MoveCursor(ECursorMoveDirection::StartOfLine);
			return true;
		}
		else
		{
			return false;
		}
	}

	TSharedRef<SWidget> RetrieveVplWidget() override
	{
		return this->AsWidget();
	}
	// ~IVplWidget

	/// This callback is executed whenever an item in the IDE's tree widget is selected.
	/// It is responsible for highlighting the corresponding nodes in the current VV tab that match the tree items selected.
	void SetNodeToHighlight(const Vst::TNodePtr<FVstNode>& InFirst, const Vst::TNodePtr<FVstNode>& InLast)
	{
		if (InFirst.IsValid() && InLast.IsValid())
		{
			if (const FTileRange* FirstRangePtr = Program.VstToTile.Find(InFirst.AsRef()))
			{
				if (const FTileRange* LastRangePtr = Program.VstToTile.Find(InLast.AsRef()))
				{
					Program.TilesToHighlight = FTileRange(FirstRangePtr->GetFirst(), LastRangePtr->GetLast());
					return;
				}
			}
		}

		// Clear highlight
		Program.TilesToHighlight = FTileRange();
	}

	// External widgets (optional)
	TSharedPtr<SScrollBar> VerticalScrollBar;
	TSharedPtr<SScrollBar> HorizontalScrollBar;
	TWeakPtr<IVplHost> Host;

	// Schema config
	TSharedPtr<IVplCursorControlPolicy> CursorControlPolicy;
	FOnTilePicked OnTilePicked;
	FOnTileCursorChanged OnTileCursorChangedDelayed;	// Called after delay from last tile cursor change (resetting delay interval if changes occur during an existing delay)
	FOnSave OnSave;
	FOnLoad OnLoad;
	FOnGoToDef OnGoToDef;
	FOnGetErrorWidget OnGetErrorWidget;
	TWeakPtr<FActiveTimerHandle> TileCursorChangedTimer;
	bool bIsTileMenu;

	//
	// VplWidget State
	//

	CUTF8String PreviewText;

	// Mouse Input
	float WheelScrollMultiplier;
	FTileTraceResult HoveredLoc;

	// Application scale
	float ScaleRate;
	float MinScale;
	float MaxScale;

	// Cursor
	FVplCursorLocation CursorLoc;
	TSharedPtr<Verse::FTile> LastTileOnCurrentLine;
	bool bSaveLastTileOnLine;
	ECursorMoveDirection LastMoveDirection;
	float XOffsetOfLastMovement;
	FVector2D CursorRenderLoc;
	TWeakPtr<FActiveTimerHandle> CursorBlendHandle;
	float Heat;
	float ErrorHeat;
	TWeakPtr<FActiveTimerHandle> CursorHeatCooldown;
	TWeakPtr<FActiveTimerHandle> CursorErrorHeatCooldown;

	// Interline Anim / Action Menu
	FVector2D Interline_RenderScale;
	FVector2D Interline_RenderPosition;
	FVector2D ActionMenu_RenderPosition;
	TWeakPtr<FActiveTimerHandle> InterlineLerpHandle;
	bool ToggleExpandedMenu;
	FVplSlot ChildSlot;
	TSharedPtr<SWidget> ActionMenu;

	TSharedPtr<SEditableTextBox> EditableTextBox;

	// Mouse Hover Anim
	TWeakPtr<Verse::FTile> LastAnimatedTileHover;

	// Output
	float LastDPIScale;
	FVector2D LastLocalWidgetSize;

	// Text to Tile Preview
	// TODO: (YiLiangSiew) Are these really needed as separate caches?
	CSnippetView TextToTile_Preview;
	CSnippetModel TextToTile_Model;

	// SearchBox
	FText SearchQuery;
	TArray<Vst::TNodeRef<FVstNode>> FoundTiles;
	FText LastSearch;
	int32 SearchResultIndexOffset;

	// custom thumbstick nav
	float CachedThumbstickValue_X;
	float CachedThumbstickValue_Y;
	ECursorMoveDirection LastMove;
	bool bInputAllowed;
	TSharedPtr<FActiveTimerHandle> ThumbstickRepeaterTimer;
	float DelayAfterFirstInteraction;
	float MaxRepeatTime;
	float MinRepeatTime;
	int32 RepeatsBeforeTimeChange;
	uint32 RepeatsForMinTime;
	int32 RepeatCount;

	// Tracking idx of edited lines
	TArray<int32> LinesEdited;
	TArray<int32> LinesBookmarked;
	int32 CurrentBookmark;
	FVplCursorLocation CursorLocAtTimeOfDragging;
	float LeftPadding;

	TSharedPtr<FActiveTimerHandle> HoldControlTimer;
	float HoldToExpandActionMenuAnimPercent;

	// Scrolling
	FVector2D DerivedScrollOffset;
	// @nicka : TargetScrollOffset will become derived from an TOptional<FTileGroup> when we have a tile focused through selection, search, etc.
	FVector2D TargetScrollOffset;
	TWeakPtr<FActiveTimerHandle> ScrollBlendHandle;

	bool bEnableMutations;

	// NavHelpers
	static bool OnInteractUseParent(const Vst::TNodeRef<FVstNode>& Node)
	{
		return Node->GetElementType() == EVstNodeType::Operator && Node->GetParent() && (Node->GetParent()->GetElementType() == EVstNodeType::BinaryOpMulDivInfix || Node->GetParent()->GetElementType() == EVstNodeType::BinaryOpAddSub);
	}

	static bool PointingAtFunctionParamInsertionPoint(const Vst::TNodeRef<FVstNode>& CurrentSelectedNode)
	{
		const Vst::Node* SelectedNodesParent = CurrentSelectedNode->AccessParent();
		return CurrentSelectedNode->IsElementType(EVstNodeType::PrePostCall) && SelectedNodesParent != nullptr && SelectedNodesParent->IsElementType(EVstNodeType::TypeSpec) && SelectedNodesParent->GetParent() != nullptr &&
			   SelectedNodesParent->GetParent()->IsElementType(EVstNodeType::Assignment) && SelectedNodesParent->GetParent()->GetChildCount() > 1 && SelectedNodesParent->GetParent()->GetChild(1)->IsElementType(EVstNodeType::Clause) &&
			   CurrentSelectedNode->GetChildCount() > 0;
	}

	FString DebugString;
	FString DebugStringSema;
	FString DebugSemanticTooltipString;
};	  // SVplWidget
}	 // namespace Verse

TSharedRef<IVplWidget> CreateNewVplWidget(TSharedRef<Verse::CVplModel> VplModel, const FVplHostInfo& HostInfo, const FVplWidgetSchemaConfig& SchemaConfig)
{
	return SNew(Verse::SVplWidget, VplModel)
		.Host(HostInfo.VplHost.Pin())
		.VerticalScrollBar(HostInfo.HostVerticalScrollBar)
		.HorizontalScrollBar(HostInfo.HostHorizontalScrollBar)
		.CursorControlPolicy(SchemaConfig.CursorControlPolicy)
		.OnTilePicked(SchemaConfig.TilePickedHandler)
		.bEnableMutations(SchemaConfig.bEnableMutations)
		.bIsTileMenu(SchemaConfig.bIsTileMenu);
}

namespace Verse
{

enum class ETestFlags : uint8_t
{
	None = 0x0,
	PrintSource = 0x1 << 0,
	PrettyPrint = 0x1 << 2,
	Evaluate = 0x1 << 3,
};

ETestFlags operator|(ETestFlags A, ETestFlags B)
{
	return static_cast<ETestFlags>(static_cast<uint8_t>(A) | static_cast<uint8_t>(B));
}

}	 // namespace Verse

#undef LOCTEXT_NAMESPACE
