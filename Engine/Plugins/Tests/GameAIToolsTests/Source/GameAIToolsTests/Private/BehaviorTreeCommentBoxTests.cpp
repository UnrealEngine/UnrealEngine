// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIGraphUtils.h"
#include "AssetSandbox.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTree/Decorators/BTDecorator_Cooldown.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode_Composite.h"
#include "Containers/Array.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphNode_Comment.h"
#include "GameAIToolsTestHelpers.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Misc/AutomationTest.h"
#include "ScopedFolderDeny.h"
#include "Scripting/BehaviorTreeEditingSubsystem.h"
#include "Scripting/BehaviorTreeGraphScriptingUtils.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FBehaviorTreeCommentBoxSpec, "System.AI.Editor.BehaviorTree.CommentBoxes"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority)

	using FSubsystem = UBehaviorTreeEditingSubsystem;

	static constexpr int32 Padding = 50;
	static const FIntPoint SelectorPosition;

	TArray<TStrongObjectPtr<UObject>> Kept;
	TUniquePtr<UE::GameAIToolsTests::FAssetSandbox> Sandbox;

	// A transient tree with the graph the editor makes on first open: a root node and nothing else. Reads do not create one.
	UBehaviorTree* CreateTree()
	{
		UBehaviorTree* Tree = NewObject<UBehaviorTree>(GetTransientPackage(), NAME_None, RF_Transactional);
		Kept.Emplace(Tree);
		UBehaviorTreeGraph* Graph = CastChecked<UBehaviorTreeGraph>(FBlueprintEditorUtils::CreateNewGraph(
			Tree, TEXT("Behavior Tree"), UBehaviorTreeGraph::StaticClass(), GetDefault<UBehaviorTreeGraph>()->Schema));
		Tree->BTGraph = Graph;
		Graph->GetSchema()->CreateDefaultNodesForGraph(*Graph);
		Graph->OnCreated();
		Graph->Initialize();
		return Tree;
	}

	// An unconnected Selector at Position; it carries no size because no widget has measured it.
	UEdGraphNode* AddSelector(UBehaviorTreeGraph* Graph, const FIntPoint& Position)
	{
		return UE::GameAIToolsTests::PlaceGraphNode<UBehaviorTreeGraphNode_Composite>(*Graph, UBTComposite_Selector::StaticClass(), Position);
	}

END_DEFINE_SPEC(FBehaviorTreeCommentBoxSpec)

const FIntPoint FBehaviorTreeCommentBoxSpec::SelectorPosition(300, 400);

void FBehaviorTreeCommentBoxSpec::Define()
{
	using UE::GameAIToolsTests::CaptureRaise;

	BeforeEach([this]()
	{
		Sandbox = MakeUnique<UE::GameAIToolsTests::FAssetSandbox>(TEXT("GameAIToolsTests"));
	});

	AfterEach([this]()
	{
		Kept.Reset();
		Sandbox.Reset();
	});

	Describe(TEXT("Comment boxes on a Behavior Tree graph"), [this]()
	{
		It(TEXT("wraps two nodes with padding, lists it, survives a rebuild and is removed"), [this]()
		{
			UBehaviorTree* Tree = CreateTree();
			UBehaviorTreeGraph* Graph = FSubsystem::GetGraph(Tree);
			UEdGraphNode* Root = FSubsystem::GetRootGraphNode(Tree);
			if (!TestNotNull(TEXT("Graph"), Graph) || !TestNotNull(TEXT("Root"), Root))
			{
				return;
			}
			UEdGraphNode* Selector = AddSelector(Graph, SelectorPosition);
			const int32 ModCounterBefore = Graph->ModCounter;
			UEdGraphNode_Comment* Comment = FSubsystem::AddCommentBox(Tree, TEXT("Group"), { Root, Selector }, Padding);
			if (!TestNotNull(TEXT("Created"), Comment))
			{
				return;
			}
			TestEqual(TEXT("Text"), Comment->NodeComment, FString(TEXT("Group")));
			TestTrue(TEXT("Guid valid"), Comment->NodeGuid.IsValid());
			TestEqual(TEXT("Left edge"), Comment->NodePosX, FMath::Min(Root->NodePosX, SelectorPosition.X) - Padding);
			TestEqual(TEXT("Top edge"), Comment->NodePosY, FMath::Min(Root->NodePosY, SelectorPosition.Y) - Padding);
			const FVector2D RootSize = UE::BehaviorTreeScripting::EstimateNodeSize(*CastChecked<UBehaviorTreeGraphNode>(Root));
			const FVector2D SelectorSize = UE::BehaviorTreeScripting::EstimateNodeSize(*CastChecked<UBehaviorTreeGraphNode>(Selector));
			TestEqual(TEXT("Right edge"), Comment->NodePosX + Comment->NodeWidth
				, FMath::Max(Root->NodePosX + FMath::CeilToInt32(RootSize.X), SelectorPosition.X + FMath::CeilToInt32(SelectorSize.X)) + Padding);
			TestEqual(TEXT("Bottom edge"), Comment->NodePosY + Comment->NodeHeight
				, FMath::Max(Root->NodePosY + FMath::CeilToInt32(RootSize.Y), SelectorPosition.Y + FMath::CeilToInt32(SelectorSize.Y)) + Padding);
			TestTrue(TEXT("Adding bumps ModCounter"), Graph->ModCounter > ModCounterBefore);

			const TArray<UEdGraphNode_Comment*> Boxes = FSubsystem::GetCommentBoxes(Tree);
			TestEqual(TEXT("Listed once"), Boxes.Num(), 1);
			TestTrue(TEXT("Listed"), Boxes.Contains(Comment));
			const TArray<UEdGraphNode*> Members = FSubsystem::GetCommentBoxNodes(Comment);
			TestEqual(TEXT("Two members"), Members.Num(), 2);
			TestTrue(TEXT("Holds the root"), Members.Contains(Root));
			TestTrue(TEXT("Holds the selector"), Members.Contains(Selector));

			Graph->UpdateAsset(UBehaviorTreeGraph::ClearDebuggerFlags);
			TestTrue(TEXT("Survives a rebuild"), FSubsystem::GetCommentBoxes(Tree).Contains(Comment));
			TestEqual(TEXT("Members survive a rebuild"), FSubsystem::GetCommentBoxNodes(Comment).Num(), 2);

			const int32 ModCounterBeforeRemove = Graph->ModCounter;
			FSubsystem::RemoveCommentBox(Comment);
			TestEqual(TEXT("Removed"), FSubsystem::GetCommentBoxes(Tree).Num(), 0);
			TestFalse(TEXT("Gone from the graph"), Graph->Nodes.Contains(Comment));
			TestTrue(TEXT("Held nodes stay"), Graph->Nodes.Contains(Selector) && Graph->Nodes.Contains(Root));
			TestTrue(TEXT("Removing bumps ModCounter"), Graph->ModCounter > ModCounterBeforeRemove);
		});

		It(TEXT("measures a node with decorators by its estimated height and falls back to geometry once its members are gone"), [this]()
		{
			UBehaviorTree* Tree = CreateTree();
			UBehaviorTreeGraph* Graph = FSubsystem::GetGraph(Tree);
			if (!TestNotNull(TEXT("Graph"), Graph))
			{
				return;
			}
			UBehaviorTreeGraphNode* Tall = CastChecked<UBehaviorTreeGraphNode>(AddSelector(Graph, SelectorPosition));
			FSubsystem::AddDecorator(Tall, UBTDecorator_Cooldown::StaticClass());
			FSubsystem::AddDecorator(Tall, UBTDecorator_Cooldown::StaticClass());
			const FVector2D TallSize = UE::BehaviorTreeScripting::EstimateNodeSize(*Tall);
			TestTrue(TEXT("Decorators make the node taller than a bare one"), TallSize.Y > UE::AIGraph::UnmeasuredNodeHeight);
			UEdGraphNode_Comment* Comment = FSubsystem::AddCommentBox(Tree, TEXT("Tall"), { Tall }, 0);
			if (!TestNotNull(TEXT("Created"), Comment))
			{
				return;
			}
			TestEqual(TEXT("Box height follows the measured node"), Comment->NodeHeight, FMath::CeilToInt32(TallSize.Y));
			TestEqual(TEXT("Registered member"), FSubsystem::GetCommentBoxNodes(Comment).Num(), 1);

			// with the registered member removed, a node that lies inside the box by geometry is reported instead
			UEdGraphNode* Replacement = AddSelector(Graph, SelectorPosition);
			FSubsystem::RemoveGraphNode(Tall);
			const TArray<UEdGraphNode*> Members = FSubsystem::GetCommentBoxNodes(Comment);
			TestEqual(TEXT("One node by geometry"), Members.Num(), 1);
			TestTrue(TEXT("The replacement"), Members.Contains(Replacement));
		});

		It(TEXT("places a box at a rectangle, finds the nodes inside it by geometry and keeps its text editable"), [this]()
		{
			UBehaviorTree* Tree = CreateTree();
			UBehaviorTreeGraph* Graph = FSubsystem::GetGraph(Tree);
			if (!TestNotNull(TEXT("Graph"), Graph))
			{
				return;
			}
			UEdGraphNode* Inside = AddSelector(Graph, FIntPoint(150, 250));
			UEdGraphNode* Outside = AddSelector(Graph, FIntPoint(2000, 2000));
			// Flush lies exactly on the box's far edges, which the geometric lookup must count as inside
			UEdGraphNode* Flush = AddSelector(Graph, FIntPoint(300, 500));
			UEdGraphNode_Comment* Comment = FSubsystem::AddCommentBoxAt(Tree, TEXT("Here"), FBox2D(FVector2D(100, 200), FVector2D(500, 600)));
			if (!TestNotNull(TEXT("Created"), Comment))
			{
				return;
			}
			TestEqual(TEXT("Text"), Comment->NodeComment, FString(TEXT("Here")));
			TestEqual(TEXT("X"), Comment->NodePosX, 100);
			TestEqual(TEXT("Y"), Comment->NodePosY, 200);
			TestEqual(TEXT("Width"), Comment->NodeWidth, 400);
			TestEqual(TEXT("Height"), Comment->NodeHeight, 400);

			const TArray<UEdGraphNode*> Members = FSubsystem::GetCommentBoxNodes(Comment);
			TestEqual(TEXT("Two nodes inside"), Members.Num(), 2);
			TestTrue(TEXT("The inside one"), Members.Contains(Inside));
			TestTrue(TEXT("The flush one"), Members.Contains(Flush));
			TestFalse(TEXT("Not the outside one"), Members.Contains(Outside));

			// the editor edits a box's text by an inline rename inside a transaction
			TestTrue(TEXT("The box records its edits for undo"), Comment->HasAnyFlags(RF_Transactional));
			TestTrue(TEXT("The box takes the graph's inline rename"), Comment->GetCanRenameNode());
		});

		It(TEXT("refuses a null tree, a foreign or null node, a negative padding, no nodes and an empty rectangle"), [this]()
		{
			FString Error = CaptureRaise([]()
			{
				FSubsystem::AddCommentBox(nullptr, TEXT("Nowhere"), {}, Padding);
			});
			TestTrue(TEXT("Null tree raises on add"), Error.Contains(TEXT("null")));
			Error = CaptureRaise([]()
			{
				FSubsystem::GetCommentBoxes(nullptr);
			});
			TestTrue(TEXT("Null tree raises on list"), Error.Contains(TEXT("null")));

			UBehaviorTree* Tree = CreateTree();
			UBehaviorTreeGraph* Graph = FSubsystem::GetGraph(Tree);
			UBehaviorTree* OtherTree = CreateTree();
			UBehaviorTreeGraph* OtherGraph = FSubsystem::GetGraph(OtherTree);
			if (!TestNotNull(TEXT("Graph"), Graph) || !TestNotNull(TEXT("Other graph"), OtherGraph))
			{
				return;
			}
			UEdGraphNode* Remote = AddSelector(Graph, FIntPoint(UE::AIGraph::MaxCommentBoxCoordinate - 10, 0));
			UEdGraphNode* Foreign = AddSelector(OtherGraph, FIntPoint(0, 0));
			Error = CaptureRaise([Tree, Foreign]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Foreign"), { Foreign }, Padding);
			});
			TestTrue(TEXT("Foreign node raises, naming it"), Error.Contains(Foreign->GetName()));

			UEdGraphNode* Root = FSubsystem::GetRootGraphNode(Tree);
			Error = CaptureRaise([Tree, Root]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Hole"), { Root, nullptr }, Padding);
			});
			TestTrue(TEXT("Null node raises"), Error.Contains(TEXT("null")));
			Error = CaptureRaise([Tree, Root]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Tight"), { Root }, -1);
			});
			TestTrue(TEXT("Negative padding raises"), Error.Contains(TEXT("Padding")));
			Error = CaptureRaise([Tree, Root]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Vast"), { Root }, MAX_int32);
			});
			TestTrue(TEXT("Huge padding raises"), Error.Contains(TEXT("Padding")));
			Error = CaptureRaise([Tree]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Nothing"), {}, Padding);
			});
			TestTrue(TEXT("No nodes raises"), Error.Contains(TEXT("empty")));
			Error = CaptureRaise([Tree]()
			{
				FSubsystem::AddCommentBoxAt(Tree, TEXT("Flat"), FBox2D(FVector2D(10, 10), FVector2D(10, 90)));
			});
			TestTrue(TEXT("Empty rectangle raises"), Error.Contains(TEXT("no area")));
			const FBox2D Endless(FVector2D(0, 0), FVector2D(std::numeric_limits<double>::infinity(), 100));
			Error = CaptureRaise([Tree, Endless]()
			{
				FSubsystem::AddCommentBoxAt(Tree, TEXT("Endless"), Endless);
			});
			TestTrue(TEXT("Non-finite rectangle raises"), Error.Contains(TEXT("not finite")));
			const FBox2D Far(FVector2D(0, 0), FVector2D(1 << 30, 100));
			Error = CaptureRaise([Tree, Far]()
			{
				FSubsystem::AddCommentBoxAt(Tree, TEXT("Far"), Far);
			});
			TestTrue(TEXT("Out-of-range rectangle raises"), Error.Contains(TEXT("coordinate range")));
			Error = CaptureRaise([Tree, Remote]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Remote"), { Remote }, Padding);
			});
			TestTrue(TEXT("A box around a node beyond the range raises"), Error.Contains(TEXT("coordinate range")));
			TestEqual(TEXT("Nothing created"), FSubsystem::GetCommentBoxes(Tree).Num(), 0);
			TestEqual(TEXT("Graph holds the root and the remote node only"), Graph->Nodes.Num(), 2);
		});

		It(TEXT("refuses every edit on a tree in a read-only folder and leaves a never-opened tree without a graph"), [this]()
		{
			UBehaviorTree* Tree = Sandbox->CreateTree();
			if (!TestNotNull(TEXT("Sandbox tree"), Tree))
			{
				return;
			}
			UEdGraphNode_Comment* Existing = FSubsystem::AddCommentBoxAt(Tree, TEXT("Before"), FBox2D(FVector2D(0, 0), FVector2D(400, 200)));
			UBehaviorTree* Fresh = Sandbox->CreateTree();
			if (!TestNotNull(TEXT("Box on the writable tree"), Existing) || !TestNotNull(TEXT("Fresh tree"), Fresh))
			{
				return;
			}
			const UE::GameAIToolsTests::FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();

			UEdGraphNode* Root = FSubsystem::GetRootGraphNode(Tree);
			FString Error = CaptureRaise([Tree, Root]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Denied"), { Root }, Padding);
			});
			TestTrue(TEXT("AddCommentBox refuses"), Error.Contains(TEXT("read-only")));
			Error = CaptureRaise([Fresh]()
			{
				FSubsystem::AddCommentBoxAt(Fresh, TEXT("Denied"), FBox2D(FVector2D(0, 0), FVector2D(400, 200)));
			});
			TestTrue(TEXT("AddCommentBoxAt refuses"), Error.Contains(TEXT("read-only")));
			TestNull(TEXT("A refused add leaves the never-opened tree without a graph"), Fresh->BTGraph.Get());
			Error = CaptureRaise([Existing]()
			{
				FSubsystem::RemoveCommentBox(Existing);
			});
			TestTrue(TEXT("RemoveCommentBox refuses"), Error.Contains(TEXT("read-only")));
			TestEqual(TEXT("The box stays"), FSubsystem::GetCommentBoxes(Tree).Num(), 1);
			TestEqual(TEXT("Reading still works: the root lies inside the box"), FSubsystem::GetCommentBoxNodes(Existing).Num(), 1);
		});

		It(TEXT("raises for a null box, a box outside any Behavior Tree graph and a box removed twice"), [this]()
		{
			FString Error = CaptureRaise([]()
			{
				FSubsystem::RemoveCommentBox(nullptr);
			});
			TestTrue(TEXT("Remove null raises"), Error.Contains(TEXT("null")));
			Error = CaptureRaise([]()
			{
				FSubsystem::GetCommentBoxNodes(nullptr);
			});
			TestTrue(TEXT("Nodes of null raises"), Error.Contains(TEXT("null")));

			UBehaviorTree* Odd = CreateTree();
			Odd->BTGraph = NewObject<UEdGraph>(Odd, NAME_None, RF_Transactional);
			Error = CaptureRaise([Odd]()
			{
				FSubsystem::GetCommentBoxes(Odd);
			});
			TestTrue(TEXT("A tree holding a non-Behavior-Tree graph raises"), Error.Contains(TEXT("not a Behavior Tree graph")));

			UEdGraphNode_Comment* Detached = NewObject<UEdGraphNode_Comment>(GetTransientPackage());
			Kept.Emplace(Detached);
			Error = CaptureRaise([Detached]()
			{
				FSubsystem::RemoveCommentBox(Detached);
			});
			TestTrue(TEXT("Detached box raises, naming it"), Error.Contains(Detached->GetName()));

			UEdGraph* Plain = NewObject<UEdGraph>(GetTransientPackage(), NAME_None, RF_Transient);
			Kept.Emplace(Plain);
			UEdGraphNode_Comment* Elsewhere = NewObject<UEdGraphNode_Comment>(Plain);
			Plain->AddNode(Elsewhere, /*bUserAction*/false, /*bSelectNewNode*/false);
			Error = CaptureRaise([Elsewhere]()
			{
				FSubsystem::GetCommentBoxNodes(Elsewhere);
			});
			TestTrue(TEXT("A box of another graph kind raises on read"), Error.Contains(TEXT("not in a Behavior Tree graph")));
			Error = CaptureRaise([Elsewhere]()
			{
				FSubsystem::RemoveCommentBox(Elsewhere);
			});
			TestTrue(TEXT("A box of another graph kind raises on remove")
				, Error.Contains(TEXT("not a comment box of a Behavior Tree graph")));
			TestTrue(TEXT("It stays where it was"), Plain->Nodes.Contains(Elsewhere));

			UBehaviorTree* Tree = CreateTree();
			UEdGraphNode_Comment* Removed = FSubsystem::AddCommentBoxAt(Tree, TEXT("Once"), FBox2D(FVector2D(0, 0), FVector2D(400, 200)));
			if (!TestNotNull(TEXT("Box to remove"), Removed))
			{
				return;
			}
			FSubsystem::RemoveCommentBox(Removed);
			Error = CaptureRaise([Removed]()
			{
				FSubsystem::RemoveCommentBox(Removed);
			});
			TestTrue(TEXT("Removing twice raises as a box no longer in its graph")
				, Error.Contains(TEXT("not a comment box of a Behavior Tree graph")));
			TestFalse(TEXT("The removed box stays out of the graph"), Tree->BTGraph->Nodes.Contains(Removed));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
