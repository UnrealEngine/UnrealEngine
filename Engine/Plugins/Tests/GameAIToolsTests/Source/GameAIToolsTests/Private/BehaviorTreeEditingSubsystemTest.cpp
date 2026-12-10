// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AIGraphSchema.h"
#include "AssetSandbox.h"
#include "AssetToolsModule.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/BTCompositeNode.h"
#include "BehaviorTree/BTDecorator.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTree/BTService.h"
#include "BehaviorTree/BTTaskNode.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTree/Composites/BTComposite_Sequence.h"
#include "BehaviorTree/Composites/BTComposite_SimpleParallel.h"
#include "BehaviorTree/Decorators/BTDecorator_Blackboard.h"
#include "BehaviorTree/Decorators/BTDecorator_CheckGameplayTagsOnActor.h"
#include "BehaviorTree/Decorators/BTDecorator_Cooldown.h"
#include "BehaviorTree/Decorators/BTDecorator_TimeLimit.h"
#include "BehaviorTree/Services/BTService_DefaultFocus.h"
#include "BehaviorTree/Tasks/BTTask_BlueprintBase.h"
#include "BehaviorTree/Tasks/BTTask_RunBehavior.h"
#include "BehaviorTree/Tasks/BTTask_RunBehaviorDynamic.h"
#include "BehaviorTree/Tasks/BTTask_Wait.h"
#include "BehaviorTreeDecoratorGraphNode.h"
#include "BehaviorTreeDecoratorGraphNode_Decorator.h"
#include "BehaviorTreeDecoratorGraphNode_Logic.h"
#include "BehaviorTreeEditorModule.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "BehaviorTreeGraphNode_Composite.h"
#include "BehaviorTreeGraphNode_CompositeDecorator.h"
#include "BehaviorTreeGraphNode_Decorator.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "BehaviorTreeGraphNode_SimpleParallel.h"
#include "BehaviorTreeGraphNode_SubtreeTask.h"
#include "BehaviorTreeGraphNode_Task.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphNode_Comment.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/Blueprint.h"
#include "Factories/BlueprintFactory.h"
#include "GameAIToolsTestHelpers.h"
#include "GameAIToolsTestNodes.h"
#include "GameplayTagContainer.h"
#include "IAssetTools.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PackageTools.h"
#include "Preferences/UnrealEdOptions.h"
#include "ScopedAssetEditor.h"
#include "ScopedFolderDeny.h"
#include "Scripting/BehaviorTreeEditingSubsystem.h"
#include "Scripting/BehaviorTreeGraphScriptingUtils.h"
#include "SourceCodeNavigation.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/TestAssetSandbox.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UnrealEdGlobals.h"

namespace UE::GameAIToolsTests::Private
{
	/** Inserts into one gap until the midpoints would collide without respacing. */
	constexpr int32 InsertsIntoOneGap = 12;
}

BEGIN_DEFINE_SPEC(FBehaviorTreeEditingSubsystemSpec, "System.AI.Scripting.BehaviorTree.Editing"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	TUniquePtr<UE::GameAIToolsTests::FAssetSandbox> Sandbox;

	UBehaviorTree* Tree = nullptr;
	UBehaviorTreeGraphNode* Root = nullptr;
	UBehaviorTreeGraphNode* RootComposite = nullptr;

	/** A fresh tree with a Selector root composite; most cases start here. False when the fixture could not be built. */
	bool MakeTreeWithRootComposite()
	{
		Tree = Sandbox->CreateTree();
		RootComposite = UBehaviorTreeEditingSubsystem::AddRootComposite(Tree, UBTComposite_Selector::StaticClass());
		Root = UBehaviorTreeEditingSubsystem::GetRootGraphNode(Tree);
		return TestNotNull(TEXT("Fixture root"), Root) && TestNotNull(TEXT("Fixture root composite"), RootComposite);
	}

	TArray<int32> ChildXPositions(UBehaviorTreeGraphNode* Parent) const
	{
		TArray<int32> Result;
		for (const UBehaviorTreeGraphNode* Child : UBehaviorTreeEditingSubsystem::GetChildGraphNodes(Parent))
		{
			Result.Add(Child->NodePosX);
		}
		return Result;
	}

	/** Children of the compiled root composite; -1 when the asset has none. */
	int32 CompiledRootChildren() const
	{
		return Tree && Tree->RootNode ? Tree->RootNode->GetChildrenNum() : -1;
	}

	UBTNode* CompiledRootChild(int32 Index) const
	{
		return Index < CompiledRootChildren() ? Tree->RootNode->GetChildNode(Index) : nullptr;
	}

	/** Points a Run Behavior task at Subtree the way a details-panel edit would, then refreshes the injected copies. */
	void SetSubtreeRaw(UBehaviorTreeGraphNode* RunNode, UBehaviorTree* Subtree)
	{
		UBTNode* Run = UBehaviorTreeEditingSubsystem::GetNodeInstance(RunNode);
		FObjectProperty* Property = Run ? FindFProperty<FObjectProperty>(Run->GetClass(), TEXT("BehaviorAsset")) : nullptr;
		if (!TestNotNull(TEXT("BehaviorAsset property"), Property))
		{
			return;
		}
		Property->SetObjectPropertyValue_InContainer(Run, Subtree);
		UBehaviorTreeGraph* Graph = UBehaviorTreeEditingSubsystem::GetGraph(Tree);
		Graph->UpdateInjectedNodes();
		Graph->UpdateAsset(UBehaviorTreeGraph::ClearDebuggerFlags);
	}

	/** Edits the struct property Name of Instance in place; fails the test when there is none of type T. */
	template <typename T>
	void SetStructProperty(UObject* Instance, const TCHAR* Name, TFunctionRef<void(T&)> Edit)
	{
		FStructProperty* Property = Instance ? FindFProperty<FStructProperty>(Instance->GetClass(), Name) : nullptr;
		if (Property == nullptr)
		{
			AddError(FString::Printf(TEXT("%s property not found"), Name));
			return;
		}
		if (TestTrue(FString::Printf(TEXT("%s property"), Name), Property->Struct->IsChildOf(T::StaticStruct())))
		{
			Edit(*Property->ContainerPtrToValuePtr<T>(Instance));
		}
	}

	/** A tag holding Name without registering it: the search reads only the name, and native tags cannot be defined in an editor module. */
	static FGameplayTag MakeUnregisteredTag(FName Name)
	{
		FGameplayTag Tag;
		const FNameProperty* TagName = CastFieldChecked<FNameProperty>(FGameplayTag::StaticStruct()->FindPropertyByName(TEXT("TagName")));
		TagName->SetPropertyValue_InContainer(&Tag, Name);
		return Tag;
	}

	/** Points a blackboard-based node's BlackboardKey at KeyName; the sandbox trees have no blackboard to resolve it against. */
	void SetKeyName(UObject* Instance, FName KeyName)
	{
		SetStructProperty<FBlackboardKeySelector>(Instance, TEXT("BlackboardKey"), [KeyName](FBlackboardKeySelector& Key)
		{
			Key.SelectedKeyName = KeyName;
		});
	}

	/** Runs Call under a script frame and asserts the raised message contains Expected. */
	void ExpectRaise(const TCHAR* What, const TCHAR* Expected, TFunction<void()>&& Call)
	{
		UE::GameAIToolsTests::TestRaises(*this, What, Expected, MoveTemp(Call));
	}
END_DEFINE_SPEC(FBehaviorTreeEditingSubsystemSpec)

void FBehaviorTreeEditingSubsystemSpec::Define()
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::Private;
	using FSubsystem = UBehaviorTreeEditingSubsystem;
	using FNodes = TArray<UBehaviorTreeGraphNode*>;

	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FAssetSandbox>(TEXT("BTEditingTest"));
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	AfterEach([this]()
	{
		Tree = nullptr;
		Root = nullptr;
		RootComposite = nullptr;
	});

	Describe(TEXT("Read"), [this]()
	{
		It(TEXT("Reads raise for a tree never opened in the editor and the first write creates its graph"), [this]()
		{
			Tree = Sandbox->CreateTree();
			if (!TestNotNull(TEXT("Tree created"), Tree))
			{
				return;
			}
			TestNull(TEXT("Factory-created tree has no graph"), Tree->BTGraph.Get());
			const TCHAR* NoGraph = TEXT("has no editor graph");
			ExpectRaise(TEXT("GetGraph"), NoGraph, [this]()
			{
				FSubsystem::GetGraph(Tree);
			});
			ExpectRaise(TEXT("GetRootGraphNode"), NoGraph, [this]()
			{
				FSubsystem::GetRootGraphNode(Tree);
			});
			ExpectRaise(TEXT("GetSelectedGraphNodes"), NoGraph, [this]()
			{
				FSubsystem::GetSelectedGraphNodes(Tree);
			});
			ExpectRaise(TEXT("FindGraphNodeByExecutionIndex"), NoGraph, [this]()
			{
				FSubsystem::FindGraphNodeByExecutionIndex(Tree, 0);
			});
			ExpectRaise(TEXT("GetRootDecoratorGraphNodes"), NoGraph, [this]()
			{
				FSubsystem::GetRootDecoratorGraphNodes(Tree);
			});
			ExpectRaise(TEXT("GetCommentBoxes"), NoGraph, [this]()
			{
				FSubsystem::GetCommentBoxes(Tree);
			});
			TestNull(TEXT("No read created the graph"), Tree->BTGraph.Get());

			UBehaviorTreeGraphNode* Composite = FSubsystem::AddRootComposite(Tree, UBTComposite_Selector::StaticClass());
			UBehaviorTreeGraph* Graph = FSubsystem::GetGraph(Tree);
			TestNotNull(TEXT("The first write created the graph"), Graph);
			TestTrue(TEXT("Graph is the tree's"), Tree->BTGraph == Graph);
			TestNotNull(TEXT("Root graph node exists"), FSubsystem::GetRootGraphNode(Tree));
			TestTrue(TEXT("The composite hangs under the root")
				, Composite && FSubsystem::GetChildGraphNodes(FSubsystem::GetRootGraphNode(Tree)).Contains(Composite));
			TestTrue(TEXT("Second call returns the same graph"), FSubsystem::GetGraph(Tree) == Graph);
		});

		It(TEXT("A write that creates the graph records it for undo and dirties the asset; a refused write creates none"), [this]()
		{
			const TCHAR* NoRootComposite = TEXT("add one with AddRootComposite first");
			auto FreshTree = [this]() -> UBehaviorTree*
			{
				UBehaviorTree* Fresh = Sandbox->CreateTree();
				if (Fresh)
				{
					Fresh->GetOutermost()->SetDirtyFlag(false);
				}
				return Fresh;
			};

			UBehaviorTree* ByComposite = FreshTree();
			UBehaviorTree* ByBox = FreshTree();
			UBehaviorTree* ByArrange = FreshTree();
			UBehaviorTree* Refused = FreshTree();
			if (!TestNotNull(TEXT("Tree for AddRootComposite"), ByComposite) || !TestNotNull(TEXT("Tree for AddCommentBoxAt"), ByBox)
				|| !TestNotNull(TEXT("Tree for AutoArrange"), ByArrange) || !TestNotNull(TEXT("Tree for the refused writes"), Refused))
			{
				return;
			}
			FSubsystem::AddRootComposite(ByComposite, UBTComposite_Selector::StaticClass());
			TestNotNull(TEXT("AddRootComposite created the graph"), ByComposite->BTGraph.Get());
			TestTrue(TEXT("AddRootComposite dirtied the asset"), ByComposite->GetOutermost()->IsDirty());
			TestTrue(TEXT("Undo AddRootComposite"), GEditor->UndoTransaction());
			TestNull(TEXT("Undo removed the graph AddRootComposite created"), ByComposite->BTGraph.Get());

			UEdGraphNode_Comment* Box = FSubsystem::AddCommentBoxAt(ByBox, TEXT("Note"), FBox2D(FVector2D(0, 0), FVector2D(200, 100)));
			TestNotNull(TEXT("AddCommentBoxAt created the box"), Box);
			TestNotNull(TEXT("AddCommentBoxAt created the graph"), ByBox->BTGraph.Get());
			TestTrue(TEXT("The box lives in the new graph"), Box && Box->GetGraph() == ByBox->BTGraph);
			TestTrue(TEXT("AddCommentBoxAt dirtied the asset"), ByBox->GetOutermost()->IsDirty());
			TestTrue(TEXT("Undo AddCommentBoxAt"), GEditor->UndoTransaction());
			TestNull(TEXT("Undo removed the graph AddCommentBoxAt created"), ByBox->BTGraph.Get());

			FSubsystem::AutoArrange(ByArrange);
			TestNotNull(TEXT("AutoArrange created the graph"), ByArrange->BTGraph.Get());
			TestTrue(TEXT("AutoArrange dirtied the asset"), ByArrange->GetOutermost()->IsDirty());
			ExpectRaise(TEXT("No root composite on a graph with a root node only"), NoRootComposite, [ByArrange]()
			{
				FSubsystem::GetRootDecoratorGraphNodes(ByArrange);
			});
			TestTrue(TEXT("Undo AutoArrange"), GEditor->UndoTransaction());
			TestNull(TEXT("Undo removed the graph AutoArrange created"), ByArrange->BTGraph.Get());

			ExpectRaise(TEXT("AddRootDecorator without a graph"), NoRootComposite, [Refused]()
			{
				FSubsystem::AddRootDecorator(Refused, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("AddCommentBox without a graph"), TEXT("has no editor graph"), [Refused]()
			{
				FSubsystem::AddCommentBox(Refused, TEXT("Nothing"), {}, 50);
			});
			ExpectRaise(TEXT("AddRootComposite with an abstract class"), TEXT("not a placeable"), [Refused]()
			{
				FSubsystem::AddRootComposite(Refused, UBTCompositeNode::StaticClass());
			});
			ExpectRaise(TEXT("AddCommentBoxAt with an empty rect"), TEXT("area"), [Refused]()
			{
				FSubsystem::AddCommentBoxAt(Refused, TEXT("Flat"), FBox2D(FVector2D(10, 10), FVector2D(10, 90)));
			});
			FSubsystem::RefreshInjectedNodes(Refused);
			TestNull(TEXT("Refused and no-op writes created no graph"), Refused->BTGraph.Get());
			TestFalse(TEXT("Refused and no-op writes did not dirty the asset"), Refused->GetOutermost()->IsDirty());
		});

		It(TEXT("Raises for a null tree, a graph of another class and a graph without a root node"), [this]()
		{
			ExpectRaise(TEXT("GetGraph(null)"), TEXT("null"), []()
			{
				FSubsystem::GetGraph(nullptr);
			});
			ExpectRaise(TEXT("GetRootGraphNode(null)"), TEXT("null"), []()
			{
				FSubsystem::GetRootGraphNode(nullptr);
			});

			UBehaviorTree* Foreign = Sandbox->CreateTree();
			if (!TestNotNull(TEXT("Foreign tree created"), Foreign))
			{
				return;
			}
			Foreign->BTGraph = NewObject<UEdGraph>(Foreign);
			ExpectRaise(TEXT("Foreign graph class"), TEXT("not a Behavior Tree graph"), [Foreign]()
			{
				FSubsystem::GetGraph(Foreign);
			});

			Tree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Tree, UBTComposite_Selector::StaticClass());
			UBehaviorTreeGraph* Graph = FSubsystem::GetGraph(Tree);
			if (!TestNotNull(TEXT("Graph created by the write"), Graph))
			{
				return;
			}
			Graph->Nodes.Remove(FSubsystem::GetRootGraphNode(Tree));
			ExpectRaise(TEXT("Rootless graph"), TEXT("no root node"), [this]()
			{
				FSubsystem::GetRootGraphNode(Tree);
			});
		});

		It(TEXT("Round-trips graph node to instance and back, including subnode owners"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("Task added"), Task))
			{
				return;
			}
			UBehaviorTreeGraphNode* Decorator = AttachSubnode<UBehaviorTreeGraphNode_Decorator>(*Task, UBTDecorator_Cooldown::StaticClass());

			for (UBehaviorTreeGraphNode* Node : { RootComposite, Task, Decorator })
			{
				UBTNode* Instance = FSubsystem::GetNodeInstance(Node);
				if (!TestNotNull(TEXT("Instance exists"), Instance))
				{
					continue;
				}
				TestTrue(TEXT("GetGraphNode(GetNodeInstance(n)) == n"), FSubsystem::GetGraphNode(Instance) == Node);
			}
			TestNotNull(TEXT("Task instance is a Wait"), Cast<UBTTask_Wait>(FSubsystem::GetNodeInstance(Task)));
			TestEqual(TEXT("Decorator listed on its owner"), FSubsystem::GetDecoratorGraphNodes(Task), FNodes({ Decorator }));
		});

		It(TEXT("Raises on the root node's instance, a missing instance, a null instance and instances no graph node wraps"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			ExpectRaise(TEXT("Root has no instance"), TEXT("root graph node"), [this]()
			{
				FSubsystem::GetNodeInstance(Root);
			});
			UBehaviorTreeGraphNode* CompositeDecorator = FSubsystem::AddCompositeDecorator(RootComposite);
			ExpectRaise(TEXT("A composite decorator has no instance of its own"), TEXT("composite decorator"), [CompositeDecorator]()
			{
				FSubsystem::GetNodeInstance(CompositeDecorator);
			});
			ExpectRaise(TEXT("Null graph node"), TEXT("null"), []()
			{
				FSubsystem::GetNodeInstance(nullptr);
			});
			ExpectRaise(TEXT("Null instance"), TEXT("null"), []()
			{
				FSubsystem::GetGraphNode(nullptr);
			});

			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("Task added"), Task))
			{
				return;
			}
			Task->NodeInstance = nullptr;
			ExpectRaise(TEXT("Graph node without an instance"), TEXT("no node instance"), [Task]()
			{
				FSubsystem::GetNodeInstance(Task);
			});

			UBTNode* Stray = NewObject<UBTTask_Wait>(GetTransientPackage());
			ExpectRaise(TEXT("Instance outside a tree"), TEXT("not owned"), [Stray]()
			{
				FSubsystem::GetGraphNode(Stray);
			});
			UBTNode* Stale = NewObject<UBTTask_Wait>(Tree);
			ExpectRaise(TEXT("Instance no graph node wraps"), TEXT("not wrapped"), [Stale]()
			{
				FSubsystem::GetGraphNode(Stale);
			});
		});

		It(TEXT("GetSubtree answers for a Run Behavior task and raises for anything else"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			UBTNode* Run = FSubsystem::GetNodeInstance(RunNode);
			TestNull(TEXT("Unassigned subtree is null"), FSubsystem::GetSubtree(Run));

			UBTNode* Selector = FSubsystem::GetNodeInstance(RootComposite);
			ExpectRaise(TEXT("Non-RunBehavior"), TEXT("not a Run Behavior task"), [Selector]()
			{
				FSubsystem::GetSubtree(Selector);
			});
			ExpectRaise(TEXT("Null"), TEXT("null"), []()
			{
				FSubsystem::GetSubtree(nullptr);
			});
		});

		It(TEXT("Lists children per output pin and subnodes, and raises for a null owner"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			TestEqual(TEXT("Root pin 0 holds the root composite"), FSubsystem::GetChildGraphNodes(Root), FNodes({ RootComposite }));
			TestEqual(TEXT("Root composite holds the task"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Task }));
			ExpectRaise(TEXT("A task has no output pins, even pin 0"), TEXT("no output pins"), [Task]()
			{
				FSubsystem::GetChildGraphNodes(Task);
			});
			TestEqual(TEXT("No decorators yet"), FSubsystem::GetDecoratorGraphNodes(Task).Num(), 0);
			TestEqual(TEXT("No services yet"), FSubsystem::GetServiceGraphNodes(RootComposite).Num(), 0);

			ExpectRaise(TEXT("Pin 1 of a composite"), TEXT("out of range"), [this]()
			{
				FSubsystem::GetChildGraphNodes(RootComposite, 1);
			});
			ExpectRaise(TEXT("Pin 1 of a task"), TEXT("no output pins"), [Task]()
			{
				FSubsystem::GetChildGraphNodes(Task, 1);
			});
			ExpectRaise(TEXT("Null parent"), TEXT("null"), []()
			{
				FSubsystem::GetChildGraphNodes(nullptr);
			});
			ExpectRaise(TEXT("Null owner for decorators"), TEXT("null"), []()
			{
				FSubsystem::GetDecoratorGraphNodes(nullptr);
			});
			ExpectRaise(TEXT("Null owner for services"), TEXT("null"), []()
			{
				FSubsystem::GetServiceGraphNodes(nullptr);
			});
		});

		It(TEXT("IsPlaceableNodeClass matches the editor's add menu"), [this]()
		{
			TestTrue(TEXT("Wait is placeable"), FSubsystem::IsPlaceableNodeClass(UBTTask_Wait::StaticClass()));
			TestTrue(TEXT("Simple Parallel is placeable"), FSubsystem::IsPlaceableNodeClass(UBTComposite_SimpleParallel::StaticClass()));
			TestFalse(TEXT("Abstract base is not"), FSubsystem::IsPlaceableNodeClass(UBTTaskNode::StaticClass()));
			TestFalse(TEXT("Null is not"), FSubsystem::IsPlaceableNodeClass(nullptr));
		});

		It(TEXT("Resolves subnode owners on a tree whose transient parent links were never set, as a load leaves them"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RootDecorator = FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			if (!TestNotNull(TEXT("Root decorator"), RootDecorator) || !TestNotNull(TEXT("Task"), Task) || !TestNotNull(TEXT("Run node"), RunNode))
			{
				return;
			}
			UBehaviorTreeGraphNode* Service = FSubsystem::AddService(Task, UBTService_DefaultFocus::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Task);
			if (!TestNotNull(TEXT("Service"), Service) || !TestNotNull(TEXT("Composite decorator"), Composite))
			{
				return;
			}
			UBehaviorTreeDecoratorGraphNode* Condition = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			SetSubtreeRaw(RunNode, Subtree);
			const FNodes Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			if (!TestNotNull(TEXT("Condition"), Condition) || !TestEqual(TEXT("One injected decorator"), Injected.Num(), 1))
			{
				return;
			}
			// the editor is opened first: opening compiles the tree, which would set the links again
			const FScopedAssetEditor OpenEditor(*Tree);
			if (!TestNotNull(TEXT("Editor open"), OpenEditor.GetInstance()))
			{
				return;
			}
			// the state a load leaves: ParentNode is transient and nothing but a compile or an add sets it
			for (UEdGraphNode* Node : FSubsystem::GetGraph(Tree)->Nodes)
			{
				if (const UBehaviorTreeGraphNode* Owner = Cast<UBehaviorTreeGraphNode>(Node))
				{
					for (UAIGraphNode* SubNode : Owner->SubNodes)
					{
						SubNode->ParentNode = nullptr;
					}
				}
			}
			TestTrue(TEXT("Root decorator is root level"), FSubsystem::IsRootLevelNode(RootDecorator));
			TestFalse(TEXT("A service is not"), FSubsystem::IsRootLevelNode(Service));
			TestTrue(TEXT("The injected decorator reads as injected"), FSubsystem::IsInjectedNode(Injected[0]));
			TestTrue(TEXT("Injecting subtree resolved"), FSubsystem::GetInjectingSubtree(Injected[0]) == Subtree);
			ExpectRaise(TEXT("Root decorator has no execution index"), TEXT("root-level decorator"), [RootDecorator]()
			{
				FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(RootDecorator));
			});
			TestTrue(TEXT("A logic-graph node passes the selection check"), UE::GameAIToolsTests::CaptureRaise([this, Condition]()
			{
				FSubsystem::SelectGraphNodes(Tree, { Condition });
			}).IsEmpty());
			FSubsystem::RemoveSubnode(Service);
			TestEqual(TEXT("Service removed through the scanned owner"), FSubsystem::GetServiceGraphNodes(Task).Num(), 0);
		});

		It(TEXT("Reads a node's compile error and its injected and root-level flags"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("Task"), Task))
			{
				return;
			}
			TestTrue(TEXT("The root composite is root level"), FSubsystem::IsRootLevelNode(RootComposite));
			TestFalse(TEXT("A task under it is not"), FSubsystem::IsRootLevelNode(Task));
			TestFalse(TEXT("A task of this tree is not injected"), FSubsystem::IsInjectedNode(Task));
			TestEqual(TEXT("A clean compile records no error"), FSubsystem::GetNodeErrorMessage(Task), FString());
			// the sandbox tree has no blackboard asset, which a Blackboard decorator reports as its compile error
			UBehaviorTreeGraphNode* Gate = FSubsystem::AddDecorator(Task, UBTDecorator_Blackboard::StaticClass());
			TestTrue(TEXT("A Blackboard decorator without a blackboard records an error"), Gate && !FSubsystem::GetNodeErrorMessage(Gate).IsEmpty());
			FSubsystem::RemoveSubnode(Gate);
			ExpectRaise(TEXT("Stale handle for the error"), TEXT("stale"), [Gate]()
			{
				FSubsystem::GetNodeErrorMessage(Gate);
			});
			ExpectRaise(TEXT("Stale handle for injected"), TEXT("stale"), [Gate]()
			{
				FSubsystem::IsInjectedNode(Gate);
			});
			ExpectRaise(TEXT("Stale handle for root level"), TEXT("stale"), [Gate]()
			{
				FSubsystem::IsRootLevelNode(Gate);
			});
			ExpectRaise(TEXT("Null for the error"), TEXT("null"), []()
			{
				FSubsystem::GetNodeErrorMessage(nullptr);
			});
			ExpectRaise(TEXT("Null for injected"), TEXT("null"), []()
			{
				FSubsystem::IsInjectedNode(nullptr);
			});
			ExpectRaise(TEXT("Null for root level"), TEXT("null"), []()
			{
				FSubsystem::IsRootLevelNode(nullptr);
			});
		});
	});

	Describe(TEXT("Node classes"), [this]()
	{
		using FInfos = TArray<FBehaviorTreeNodeClassInfo>;

		auto FindInfo = [](const FInfos& Infos, const FString& ClassName) -> const FBehaviorTreeNodeClassInfo*
		{
			return Infos.FindByPredicate([&ClassName](const FBehaviorTreeNodeClassInfo& Info) { return Info.ClassName == ClassName; });
		};

		It(TEXT("Lists the add menu's native classes, agreeing with IsPlaceableNodeClass, and raises for a null base"), [this, FindInfo]()
		{
			const FInfos All = FSubsystem::GetPlaceableNodeClasses(UBTNode::StaticClass());
			TestTrue(TEXT("Wait task listed"), FindInfo(All, UBTTask_Wait::StaticClass()->GetName()) != nullptr);
			TestTrue(TEXT("Selector listed"), FindInfo(All, UBTComposite_Selector::StaticClass()->GetName()) != nullptr);
			TestNull(TEXT("Abstract BTNode not listed"), FindInfo(All, UBTNode::StaticClass()->GetName()));
			TestNull(TEXT("Abstract decorator base not listed"), FindInfo(All, UBTDecorator::StaticClass()->GetName()));
			TestNull(TEXT("Abstract Blueprint task base not listed"), FindInfo(All, UBTTask_BlueprintBase::StaticClass()->GetName()));
			for (const FBehaviorTreeNodeClassInfo& Info : All)
			{
				if (!Info.bIsBlueprint)
				{
					TestNotNull(FString::Printf(TEXT("%s is loaded"), *Info.ClassName), Info.LoadedClass.Get());
					TestTrue(FString::Printf(TEXT("%s is placeable"), *Info.ClassName), FSubsystem::IsPlaceableNodeClass(Info.LoadedClass));
					TestEqual(FString::Printf(TEXT("%s loads to itself"), *Info.ClassName), FSubsystem::LoadNodeClass(Info), Info.LoadedClass.Get());
					TestTrue(FString::Printf(TEXT("%s has no package path"), *Info.ClassName), Info.GeneratedClassPackage.IsEmpty());
					TestFalse(FString::Printf(TEXT("%s has a display name"), *Info.ClassName), Info.DisplayName.IsEmpty());
				}
			}
			const FInfos Decorators = FSubsystem::GetPlaceableNodeClasses(UBTDecorator::StaticClass());
			TestTrue(TEXT("Decorator listing is non-empty"), Decorators.Num() > 0);
			for (const FBehaviorTreeNodeClassInfo& Info : Decorators)
			{
				TestTrue(FString::Printf(TEXT("%s derives from BTDecorator"), *Info.ClassName)
					, !Info.LoadedClass || Info.LoadedClass->IsChildOf(UBTDecorator::StaticClass()));
			}
			TestTrue(TEXT("Subset of the full listing"), Decorators.Num() < All.Num());
			ExpectRaise(TEXT("Null base"), TEXT("null"), []()
			{
				FSubsystem::GetPlaceableNodeClasses(nullptr);
			});
			ExpectRaise(TEXT("Unknown native class"), TEXT("No native class"), []()
			{
				FBehaviorTreeNodeClassInfo Forged;
				Forged.ClassName = TEXT("BTTask_NoSuchNodeForThisTest");
				FSubsystem::LoadNodeClass(Forged);
			});
			ExpectRaise(TEXT("Native class outside the node hierarchy"), TEXT("not a Behavior Tree node class"), []()
			{
				FBehaviorTreeNodeClassInfo Forged;
				Forged.ClassName = UBehaviorTree::StaticClass()->GetName();
				FSubsystem::LoadNodeClass(Forged);
			});
			ExpectRaise(TEXT("Blueprint with a path the content browser does not know"), TEXT("not a content path"), []()
			{
				FBehaviorTreeNodeClassInfo Forged;
				Forged.bIsBlueprint = true;
				Forged.ClassName = TEXT("BP_Nowhere_C");
				Forged.GeneratedClassPackage = TEXT("/NoSuchRoot/Folder/BP_Nowhere");
				FSubsystem::LoadNodeClass(Forged);
			});
		});

		It(TEXT("Lists a Blueprint task with a virtual path, loads it, and drops it when its folder is hidden"), [this, FindInfo]()
		{
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
			UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
			Factory->ParentClass = UBTTask_BlueprintBase::StaticClass();
			UBlueprint* Blueprint = Cast<UBlueprint>(AssetTools.CreateAsset(
				FTestAssetSandbox::UniqueName(TEXT("BP_BTTask")), Sandbox->Folder(), UBlueprint::StaticClass(), Factory));
			if (!TestNotNull(TEXT("Blueprint task created"), Blueprint)
				|| !TestNotNull(TEXT("Generated class"), Blueprint->GeneratedClass.Get()))
			{
				return;
			}
			TestTrue(TEXT("Saved so the class cache treats the package as known"), Sandbox->SaveDirtyPackages());
			FModuleManager::LoadModuleChecked<FBehaviorTreeEditorModule>(TEXT("BehaviorTreeEditor")).GetOrCreateClassCache()->InvalidateCache();

			const FString ClassName = Blueprint->GeneratedClass->GetName();
			const FInfos Tasks = FSubsystem::GetPlaceableNodeClasses(UBTTaskNode::StaticClass());
			const FBehaviorTreeNodeClassInfo* Info = FindInfo(Tasks, ClassName);
			if (!TestNotNull(TEXT("Blueprint task listed"), Info))
			{
				return;
			}
			TestTrue(TEXT("Marked as Blueprint"), Info->bIsBlueprint);
			TestTrue(TEXT("Package reported as a virtual path"), Info->GeneratedClassPackage.StartsWith(TEXT("/All/")));
			TestFalse(TEXT("Virtual path is not the internal one"), Info->GeneratedClassPackage == Blueprint->GetOutermost()->GetName());
			TestFalse(TEXT("Display name present"), Info->DisplayName.IsEmpty());
			TestEqual(TEXT("Loaded class matches"), FSubsystem::LoadNodeClass(*Info), Blueprint->GeneratedClass.Get());
			TestTrue(TEXT("Placeable as the editor sees it"), FSubsystem::IsPlaceableNodeClass(Blueprint->GeneratedClass.Get()));
			TestNull(TEXT("Not listed under decorators"), FindInfo(FSubsystem::GetPlaceableNodeClasses(UBTDecorator::StaticClass()), ClassName));

			FBehaviorTreeNodeClassInfo Saved = *Info;
			{
				// the package-load branch, with the package already resident: the path a listing taken before the load would follow
				FBehaviorTreeNodeClassInfo Unloaded = Saved;
				Unloaded.LoadedClass = nullptr;
				TestEqual(TEXT("Loading through the package path finds the class")
					, FSubsystem::LoadNodeClass(Unloaded), Blueprint->GeneratedClass.Get());
			}

			// the listing of a Blueprint that is not loaded: null class, no category or tooltip, and LoadNodeClass brings it back
			const FString PackageName = Blueprint->GetOutermost()->GetName();
			UPackageTools::FUnloadPackageParams UnloadParams({ Blueprint->GetOutermost() });
			UnloadParams.bResetTransBuffer = false;
			if (UPackageTools::UnloadPackages(UnloadParams))
			{
				Blueprint = nullptr;
				FModuleManager::LoadModuleChecked<FBehaviorTreeEditorModule>(TEXT("BehaviorTreeEditor")).GetOrCreateClassCache()->InvalidateCache();
				const FInfos AfterUnload = FSubsystem::GetPlaceableNodeClasses(UBTTaskNode::StaticClass());
				const FBehaviorTreeNodeClassInfo* UnloadedInfo = FindInfo(AfterUnload, ClassName);
				if (TestNotNull(TEXT("Unloaded Blueprint still listed"), UnloadedInfo))
				{
					TestNull(TEXT("Unloaded Blueprint has no loaded class"), UnloadedInfo->LoadedClass.Get());
					TestTrue(TEXT("Unloaded Blueprint has no category"), UnloadedInfo->Category.IsEmpty());
					TestTrue(TEXT("Unloaded Blueprint has no tooltip"), UnloadedInfo->Tooltip.IsEmpty());
					TestEqual(TEXT("Virtual path survives the unload"), UnloadedInfo->GeneratedClassPackage, Saved.GeneratedClassPackage);
					UClass* Reloaded = FSubsystem::LoadNodeClass(*UnloadedInfo);
					TestTrue(TEXT("LoadNodeClass loads the package and finds the class"), Reloaded && Reloaded->GetName() == ClassName
						&& Reloaded->GetOutermost()->GetName() == PackageName);
					// the hidden-folder checks below need a live loaded class, not the one the unload collected
					Saved.LoadedClass = Reloaded;
				}
			}
			else
			{
				AddInfo(FString::Printf(TEXT("Package could not be unloaded in this session (%s); the unloaded-listing checks did not run.")
					, *UnloadParams.OutErrorMessage.ToString()));
			}
			ExpectRaise(TEXT("Missing package under a known folder"), TEXT("failed to load"), [Saved]()
			{
				FBehaviorTreeNodeClassInfo Missing = Saved;
				Missing.LoadedClass = nullptr;
				Missing.ClassName = TEXT("BP_Missing_C");
				Missing.GeneratedClassPackage = Saved.GeneratedClassPackage + TEXT("_Missing");
				FSubsystem::LoadNodeClass(Missing);
			});
			ExpectRaise(TEXT("Class absent from its package"), TEXT("holds no class"), [Saved]()
			{
				FBehaviorTreeNodeClassInfo WrongName = Saved;
				WrongName.LoadedClass = nullptr;
				WrongName.ClassName = TEXT("BP_NotInThisPackage_C");
				FSubsystem::LoadNodeClass(WrongName);
			});
			const FScopedFolderDeny Hidden = Sandbox->Hide();
			TestNull(TEXT("Hidden folder drops the Blueprint"), FindInfo(FSubsystem::GetPlaceableNodeClasses(UBTTaskNode::StaticClass()), ClassName));
			ExpectRaise(TEXT("Loading a hidden Blueprint"), TEXT("hidden"), [Saved]()
			{
				FBehaviorTreeNodeClassInfo Unloaded = Saved;
				Unloaded.LoadedClass = nullptr;
				FSubsystem::LoadNodeClass(Unloaded);
			});
			ExpectRaise(TEXT("A listed entry is refused once its folder is hidden"), TEXT("hidden"), [Saved]()
			{
				FSubsystem::LoadNodeClass(Saved);
			});
		});
	});

	Describe(TEXT("Editor selection"), [this]()
	{
		It(TEXT("Selects and reads back nodes in the open editor, across graph tabs, and raises without one or across graphs"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Other = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Other);
			UBehaviorTreeDecoratorGraphNode* Condition = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());

			ExpectRaise(TEXT("Read with no editor"), TEXT("no open Behavior Tree editor"), [this]()
			{
				FSubsystem::GetSelectedGraphNodes(Tree);
			});
			ExpectRaise(TEXT("Select with no editor"), TEXT("no open Behavior Tree editor"), [this, Task]()
			{
				FSubsystem::SelectGraphNodes(Tree, { Task });
			});

			const FScopedAssetEditor OpenEditor(*Tree);
			if (!TestNotNull(TEXT("Editor open"), OpenEditor.GetInstance()))
			{
				return;
			}
			FSubsystem::SelectGraphNodes(Tree, { Task });
			TestEqual(TEXT("Task selected"), FSubsystem::GetSelectedGraphNodes(Tree), TArray<UEdGraphNode*>({ Task }));
			FSubsystem::SelectGraphNodes(Tree, { Other, RootComposite });
			TestEqual(TEXT("Two nodes selected"), FSubsystem::GetSelectedGraphNodes(Tree).Num(), 2);
			// decorators and services live on their owner, not in the graph's node list; they select like any node
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Service = FSubsystem::AddService(Task, UBTService_DefaultFocus::StaticClass());
			FSubsystem::SelectGraphNodes(Tree, { Decorator, Service });
			TestEqual(TEXT("Subnodes selected"), FSubsystem::GetSelectedGraphNodes(Tree), TArray<UEdGraphNode*>({ Decorator, Service }));
			FSubsystem::RemoveSubnode(Service);
			ExpectRaise(TEXT("Removed subnode"), TEXT("not a node of a graph of"), [this, Service]()
			{
				FSubsystem::SelectGraphNodes(Tree, { Service });
			});
			ExpectRaise(TEXT("Null tree on select"), TEXT("null"), [Task]()
			{
				FSubsystem::SelectGraphNodes(nullptr, { Task });
			});

			// a condition inside a composite decorator's graph: its tab opens and becomes the focused one
			FSubsystem::SelectGraphNodes(Tree, { Condition });
			TestEqual(TEXT("Condition selected in its own graph tab"), FSubsystem::GetSelectedGraphNodes(Tree)
				, TArray<UEdGraphNode*>({ Condition }));

			FSubsystem::SelectGraphNodes(Tree, { Task });
			ExpectRaise(TEXT("Nodes from two graphs"), TEXT("different graphs"), [this, Task, Condition]()
			{
				FSubsystem::SelectGraphNodes(Tree, { Task, Condition });
			});
			TestEqual(TEXT("Selection unchanged by the refusal"), FSubsystem::GetSelectedGraphNodes(Tree), TArray<UEdGraphNode*>({ Task }));
			ExpectRaise(TEXT("Empty list"), TEXT("empty"), [this]()
			{
				FSubsystem::SelectGraphNodes(Tree, {});
			});
			ExpectRaise(TEXT("Null element"), TEXT("null"), [this, Task]()
			{
				FSubsystem::SelectGraphNodes(Tree, { Task, nullptr });
			});
			UBehaviorTree* OtherTree = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* Foreign = FSubsystem::AddRootComposite(OtherTree, UBTComposite_Selector::StaticClass());
			ExpectRaise(TEXT("Node of another tree"), TEXT("not a node of a graph of"), [this, Foreign]()
			{
				FSubsystem::SelectGraphNodes(Tree, { Foreign });
			});
			FSubsystem::RemoveGraphNode(Other);
			ExpectRaise(TEXT("Removed node"), TEXT("not a node of a graph of"), [this, Other]()
			{
				FSubsystem::SelectGraphNodes(Tree, { Other });
			});
			ExpectRaise(TEXT("Null tree"), TEXT("null"), []()
			{
				FSubsystem::GetSelectedGraphNodes(nullptr);
			});
		});
	});

	Describe(TEXT("Node implementation"), [this]()
	{
		// creates a Blueprint task class under RootComposite, saved and the class cache invalidated so AddTask's placeable-class check sees it
		const auto AddBlueprintTask = [this](UBlueprint*& OutBlueprint) -> UBehaviorTreeGraphNode*
		{
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
			UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
			Factory->ParentClass = UBTTask_BlueprintBase::StaticClass();
			OutBlueprint = Cast<UBlueprint>(AssetTools.CreateAsset(
				FTestAssetSandbox::UniqueName(TEXT("BP_BTTask")), Sandbox->Folder(), UBlueprint::StaticClass(), Factory));
			if (!TestNotNull(TEXT("Blueprint task created"), OutBlueprint)
				|| !TestNotNull(TEXT("Generated class"), OutBlueprint->GeneratedClass.Get())
				|| !TestTrue(TEXT("Blueprint saved"), Sandbox->SaveDirtyPackages()))
			{
				return nullptr;
			}
			FModuleManager::LoadModuleChecked<FBehaviorTreeEditorModule>(TEXT("BehaviorTreeEditor")).GetOrCreateClassCache()->InvalidateCache();
			return FSubsystem::AddTask(RootComposite, OutBlueprint->GeneratedClass.Get());
		};

		It(TEXT("Finds the header and source of a native node class"), [this]()
		{
			// an editor without C++ or without engine source raises instead, as its context menu has no entry
			FString ExpectedHeader;
			if (!GUnrealEd || !GUnrealEd->GetUnrealEdOptions()->IsCPPAllowed()
				|| !FSourceCodeNavigation::FindClassHeaderPath(UBTTask_Wait::StaticClass(), ExpectedHeader) || !FPaths::FileExists(ExpectedHeader))
			{
				AddInfo(TEXT("Skipped: this editor has no C++ source navigation."));
				return;
			}
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("Wait task added"), Task))
			{
				return;
			}

			const FBehaviorTreeNodeImplementation Implementation = FSubsystem::GetNodeImplementation(Task);
			TestTrue(FString::Printf(TEXT("HeaderPath '%s' is BTTask_Wait.h"), *Implementation.HeaderPath)
				, Implementation.HeaderPath.EndsWith(TEXT("/BTTask_Wait.h")));
			TestTrue(TEXT("HeaderPath exists"), FPaths::FileExists(Implementation.HeaderPath));
			TestTrue(FString::Printf(TEXT("SourcePath '%s' is BTTask_Wait.cpp"), *Implementation.SourcePath)
				, Implementation.SourcePath.EndsWith(TEXT("/BTTask_Wait.cpp")));
			TestTrue(TEXT("BlueprintPath is empty"), Implementation.BlueprintPath.IsEmpty());
		});

		It(TEXT("Finds and opens the Blueprint of a Blueprint node class, and raises when it is hidden"), [this, AddBlueprintTask]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBlueprint* Blueprint = nullptr;
			UBehaviorTreeGraphNode* Task = AddBlueprintTask(Blueprint);
			if (!TestNotNull(TEXT("Blueprint task added"), Task))
			{
				return;
			}

			const FBehaviorTreeNodeImplementation Implementation = FSubsystem::GetNodeImplementation(Task);
			TestTrue(FString::Printf(TEXT("BlueprintPath '%s' names the Blueprint"), *Implementation.BlueprintPath)
				, Implementation.BlueprintPath.EndsWith(FString::Printf(TEXT("/%s.%s"), *Blueprint->GetName(), *Blueprint->GetName())));
			TestTrue(TEXT("BlueprintPath is a virtual path"), Implementation.BlueprintPath.StartsWith(TEXT("/All/")));
			TestTrue(TEXT("HeaderPath is empty"), Implementation.HeaderPath.IsEmpty());
			TestTrue(TEXT("SourcePath is empty"), Implementation.SourcePath.IsEmpty());

			// @todo remove once EngineTest's Composure test library compiles in this project: opening a Blueprint editor can load it,
			// and it logs errors while the Composure plugin's structs are unknown
			AddExpectedMessage(TEXT("BP_ComposureTestCasesLibrary"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, false);
			UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
			ON_SCOPE_EXIT
			{
				AssetEditors->CloseAllEditorsForAsset(Blueprint);
			};
			FSubsystem::OpenNodeImplementation(Task);
			TestNotNull(TEXT("Blueprint editor opened"), AssetEditors->FindEditorForAsset(Blueprint, /*bFocusIfOpen*/false));

			const FScopedFolderDeny Hidden = Sandbox->Hide();
			ExpectRaise(TEXT("Get on a hidden Blueprint"), TEXT("not visible"), [Task]()
			{
				FSubsystem::GetNodeImplementation(Task);
			});
			ExpectRaise(TEXT("Open on a hidden Blueprint"), TEXT("not visible"), [Task]()
			{
				FSubsystem::OpenNodeImplementation(Task);
			});
		});

		It(TEXT("Raises for a native class where this editor does not allow C++"), [this]()
		{
			if (!TestNotNull(TEXT("GUnrealEd"), GUnrealEd) || !MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("Wait task added"), Task))
			{
				return;
			}

			UUnrealEdOptions* Options = GUnrealEd->GetUnrealEdOptions();
			const UUnrealEdOptions::FIsCPPAllowed Saved = Options->OnIsCPPAllowed();
			ON_SCOPE_EXIT
			{
				Options->OnIsCPPAllowed() = Saved;
			};
			Options->OnIsCPPAllowed().BindLambda([]() { return false; });

			ExpectRaise(TEXT("Get without C++"), TEXT("does not allow C++"), [Task]()
			{
				FSubsystem::GetNodeImplementation(Task);
			});
			ExpectRaise(TEXT("Open without C++"), TEXT("does not allow C++"), [Task]()
			{
				FSubsystem::OpenNodeImplementation(Task);
			});
		});

		It(TEXT("Without the full editor, finds a Blueprint, raises for a native class and does not open either"), [this, AddBlueprintTask]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* NativeTask = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBlueprint* Blueprint = nullptr;
			UBehaviorTreeGraphNode* BlueprintTask = AddBlueprintTask(Blueprint);
			if (!TestNotNull(TEXT("Wait task added"), NativeTask) || !TestNotNull(TEXT("Blueprint task added"), BlueprintTask))
			{
				return;
			}

			// a commandlet runs a UEditorEngine without GUnrealEd; the calls below are synchronous and do not tick
			TGuardValue<UUnrealEdEngine*> NoUnrealEd(GUnrealEd, nullptr);
			const FBehaviorTreeNodeImplementation Implementation = FSubsystem::GetNodeImplementation(BlueprintTask);
			TestTrue(FString::Printf(TEXT("BlueprintPath '%s' names the Blueprint"), *Implementation.BlueprintPath)
				, Implementation.BlueprintPath.EndsWith(FString::Printf(TEXT("/%s.%s"), *Blueprint->GetName(), *Blueprint->GetName())));
			ExpectRaise(TEXT("Get on a native class"), TEXT("C++ policy cannot be read"), [NativeTask]()
			{
				FSubsystem::GetNodeImplementation(NativeTask);
			});
			ExpectRaise(TEXT("Open on a Blueprint"), TEXT("no editor user interface"), [BlueprintTask]()
			{
				FSubsystem::OpenNodeImplementation(BlueprintTask);
			});
			ExpectRaise(TEXT("Open on a native class"), TEXT("no editor user interface"), [NativeTask]()
			{
				FSubsystem::OpenNodeImplementation(NativeTask);
			});
		});

		It(TEXT("Raises for the root graph node and for null"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			ExpectRaise(TEXT("Get on the root"), TEXT("no node instance"), [this]()
			{
				FSubsystem::GetNodeImplementation(Root);
			});
			ExpectRaise(TEXT("Open on the root"), TEXT("no node instance"), [this]()
			{
				FSubsystem::OpenNodeImplementation(Root);
			});
			ExpectRaise(TEXT("Get on null"), TEXT("null"), []()
			{
				FSubsystem::GetNodeImplementation(nullptr);
			});
			ExpectRaise(TEXT("Open on null"), TEXT("null"), []()
			{
				FSubsystem::OpenNodeImplementation(nullptr);
			});
		});
	});

	Describe(TEXT("Search"), [this]()
	{
		using FFound = TArray<UEdGraphNode*>;

		It(TEXT("Finds nodes by title, comment and subnode class, all words ignoring case, and comment boxes by text"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Other = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Service = Other ? FSubsystem::AddService(Other, UBTService_DefaultFocus::StaticClass()) : nullptr;
			if (!TestNotNull(TEXT("Task"), Task) || !TestNotNull(TEXT("Service"), Service))
			{
				return;
			}
			Task->NodeComment = TEXT("Guard the gate");
			UEdGraphNode_Comment* Box = FSubsystem::AddCommentBox(Tree, TEXT("Patrol branch"), { Other });

			TestEqual(TEXT("Comment words in any order and case")
				, FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("gate  GUARD")), FFound({ Task }));
			TestEqual(TEXT("Title"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("wait")), FFound({ Task, Other }));
			TestEqual(TEXT("A subnode by its instance class")
				, FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("BTService_DefaultFocus")), FFound({ Service }));
			TestEqual(TEXT("A main node not by its instance class, as in the panel"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node
				, TEXT("BTTask_Wait")).Num(), 0);
			TestEqual(TEXT("Comment box by its text"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("patrol"))
				, FFound({ Box }));
			TestEqual(TEXT("Every word must match"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("guard patrol")).Num(), 0);
		});

		It(TEXT("Finds blackboard keys on decorators and inside composite decorator conditions, and selects the hits"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Other = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Gate = Task ? FSubsystem::AddDecorator(Task, UBTDecorator_Blackboard::StaticClass()) : nullptr;
			UBehaviorTreeGraphNode* Composite = Other ? FSubsystem::AddCompositeDecorator(Other) : nullptr;
			UBehaviorTreeDecoratorGraphNode* Condition = Composite
				? FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Blackboard::StaticClass()) : nullptr;
			if (!TestNotNull(TEXT("Gate"), Gate) || !TestNotNull(TEXT("Condition"), Condition))
			{
				return;
			}
			SetKeyName(FSubsystem::GetNodeInstance(Gate), TEXT("TargetActorKey"));
			SetKeyName(FSubsystem::GetCompositeDecoratorCondition(Condition), TEXT("HomeLocationKey"));

			TestEqual(TEXT("Decorator key"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::BlackboardKey, TEXT("targetactor"))
				, FFound({ Gate }));
			TestEqual(TEXT("A decorator's key property is not searched by Node")
				, FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("TargetActor")).Num(), 0);
			TestEqual(TEXT("Keys are not searched by GameplayTag"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::GameplayTag
				, TEXT("TargetActor")).Num(), 0);
			const FFound InComposite = FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::BlackboardKey, TEXT("HomeLocation"));
			TestEqual(TEXT("A condition's key returns its composite decorator"), InComposite, FFound({ Composite }));

			const FScopedAssetEditor OpenEditor(*Tree);
			if (!TestNotNull(TEXT("Editor open"), OpenEditor.GetInstance()))
			{
				return;
			}
			const FFound Both = FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::BlackboardKey, TEXT("key"));
			TestEqual(TEXT("Both keys, in graph order"), Both, FFound({ Gate, Composite }));
			FSubsystem::SelectGraphNodes(Tree, Both);
			TestEqual(TEXT("The result selects as it is"), FSubsystem::GetSelectedGraphNodes(Tree), Both);
		});

		It(TEXT("Finds gameplay tags, also inside a tag container"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Dynamic = FSubsystem::AddTask(RootComposite, UBTTask_RunBehaviorDynamic::StaticClass());
			UBehaviorTreeGraphNode* Check = Dynamic
				? FSubsystem::AddDecorator(Dynamic, UBTDecorator_CheckGameplayTagsOnActor::StaticClass()) : nullptr;
			if (!TestNotNull(TEXT("Check"), Check))
			{
				return;
			}
			SetStructProperty<FGameplayTag>(FSubsystem::GetNodeInstance(Dynamic), TEXT("InjectionTag"), [](FGameplayTag& Tag)
			{
				Tag = MakeUnregisteredTag(TEXT("GameAIToolsTests.Find.Ambush"));
			});
			SetStructProperty<FGameplayTagContainer>(FSubsystem::GetNodeInstance(Check), TEXT("GameplayTags"), [](FGameplayTagContainer& Tags)
			{
				// AddTag would look the tag up in the tag manager
				const FArrayProperty* TagArray
					= CastFieldChecked<FArrayProperty>(FGameplayTagContainer::StaticStruct()->FindPropertyByName(TEXT("GameplayTags")));
				FScriptArrayHelper Helper(TagArray, TagArray->ContainerPtrToValuePtr<void>(&Tags));
				*reinterpret_cast<FGameplayTag*>(Helper.GetRawPtr(Helper.AddValue())) = MakeUnregisteredTag(TEXT("GameAIToolsTests.Find.Flank"));
			});

			TestEqual(TEXT("A tag property"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::GameplayTag, TEXT("find.ambush"))
				, FFound({ Dynamic }));
			TestEqual(TEXT("A tag in a container"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::GameplayTag, TEXT("Flank"))
				, FFound({ Check }));
			TestEqual(TEXT("Both"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::GameplayTag, TEXT("GameAIToolsTests.Find"))
				, FFound({ Dynamic, Check }));
			TestEqual(TEXT("Tags are not searched by BlackboardKey"), FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::BlackboardKey
				, TEXT("Ambush")).Num(), 0);
		});

		It(TEXT("Finds composite decorator conditions by class, and injected decorators, subnodes after their owner"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			const bool bSubtreeBuilt = FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass())
				&& FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());
			if (!TestTrue(TEXT("Subtree with a root decorator"), bSubtreeBuilt) || !MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			// the service is attached first, so the order checked below is the bucket order, not the attach order
			UBehaviorTreeGraphNode* Service = Task ? FSubsystem::AddService(Task, UBTService_DefaultFocus::StaticClass()) : nullptr;
			UBehaviorTreeGraphNode* Composite = Task ? FSubsystem::AddCompositeDecorator(Task) : nullptr;
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			if (!TestNotNull(TEXT("Composite decorator"), Composite) || !TestNotNull(TEXT("Service"), Service)
				|| !TestNotNull(TEXT("Run node"), RunNode)
				|| !TestNotNull(TEXT("Condition"), FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass())))
			{
				return;
			}
			SetSubtreeRaw(RunNode, Subtree);
			const FNodes Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			if (!TestEqual(TEXT("One injected decorator"), Injected.Num(), 1))
			{
				return;
			}

			TestEqual(TEXT("A condition's instance class returns its composite decorator")
				, FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("BTDecorator_Cooldown")), FFound({ Composite }));
			TestEqual(TEXT("Logic graph plumbing is not searched")
				, FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("BehaviorTreeDecoratorGraphNode_Logic")).Num(), 0);
			const FFound Subnodes = FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("BehaviorTreeGraphNode_"));
			TestTrue(TEXT("Composite decorator precedes the service on one owner")
				, Subnodes.IndexOfByKey(Composite) != INDEX_NONE && Subnodes.IndexOfByKey(Composite) < Subnodes.IndexOfByKey(Service));
			const FFound InjectedHits = FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("BTDecorator_TimeLimit"));
			TestEqual(TEXT("The injected copy is found"), InjectedHits, FFound({ Injected[0] }));

			const FScopedAssetEditor OpenEditor(*Tree);
			if (!TestNotNull(TEXT("Editor open"), OpenEditor.GetInstance()))
			{
				return;
			}
			FSubsystem::SelectGraphNodes(Tree, InjectedHits);
			TestEqual(TEXT("The injected hit selects"), FSubsystem::GetSelectedGraphNodes(Tree), InjectedHits);
		});

		It(TEXT("Raises for a null tree, a tree without a graph and a search with no words"), [this]()
		{
			ExpectRaise(TEXT("Null tree"), TEXT("null"), []()
			{
				FSubsystem::FindGraphNodes(nullptr, EBehaviorTreeSearchType::Node, TEXT("Wait"));
			});
			UBehaviorTree* Bare = Sandbox->CreateTree();
			ExpectRaise(TEXT("No graph"), TEXT("no editor graph"), [Bare]()
			{
				FSubsystem::FindGraphNodes(Bare, EBehaviorTreeSearchType::Node, TEXT("Wait"));
			});
			TestNull(TEXT("The read created no graph"), Bare ? Bare->BTGraph.Get() : nullptr);
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			ExpectRaise(TEXT("Only spaces"), TEXT("no words"), [this]()
			{
				FSubsystem::FindGraphNodes(Tree, EBehaviorTreeSearchType::Node, TEXT("   "));
			});
		});
	});

	Describe(TEXT("Layout"), [this]()
	{
		It(TEXT("Arranges children left to right in order, levels below their parents, without an editor open, and undoes"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Tall = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Middle = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Last = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Under = FSubsystem::AddTask(Tall, UBTTask_Wait::StaticClass());
			for (int32 Count = 0; Count < 3; ++Count)
			{
				FSubsystem::AddDecorator(Tall, UBTDecorator_Cooldown::StaticClass());
			}
			FSubsystem::AddService(Last, UBTService_DefaultFocus::StaticClass());
			// scramble: far away and squeezed together (child order follows X, so the X order is kept)
			constexpr int32 ScrambleOrigin = 5000;
			constexpr int32 ScrambleStep = 10;
			int32 Scramble = ScrambleOrigin;
			for (UBehaviorTreeGraphNode* Node : { RootComposite, Tall, Middle, Last, Under })
			{
				Node->NodePosX = Scramble;
				Node->NodePosY = ScrambleOrigin;
				Scramble += ScrambleStep;
			}
			const int32 UnderScrambledX = ScrambleOrigin + 4 * ScrambleStep;
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			FSubsystem::AutoArrange(Tree);
			TestEqual(TEXT("Child order kept"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Tall, Middle, Last }));
			TestTrue(TEXT("Children left to right"), Tall->NodePosX < Middle->NodePosX && Middle->NodePosX < Last->NodePosX);
			TestTrue(TEXT("Root above its composite"), Root->NodePosY < RootComposite->NodePosY);
			TestTrue(TEXT("Composite above its children"), RootComposite->NodePosY < Tall->NodePosY && Tall->NodePosY == Middle->NodePosY);
			const FVector2D TallSize = UE::BehaviorTreeScripting::EstimateNodeSize(*Tall);
			const FVector2D PlainSize = UE::BehaviorTreeScripting::EstimateNodeSize(*Middle);
			const FVector2D OneRowSize = UE::BehaviorTreeScripting::EstimateNodeSize(*Last);
			TestTrue(TEXT("Three decorators add three rows of the height one service adds"), OneRowSize.Y > PlainSize.Y
				&& FMath::IsNearlyEqual(TallSize.Y - PlainSize.Y, 3.0 * (OneRowSize.Y - PlainSize.Y)) && TallSize.X == PlainSize.X);
			TestTrue(TEXT("A node with three decorators leaves room for them above its child"), Under->NodePosY - Tall->NodePosY >= TallSize.Y);
			TestTrue(TEXT("Everything moved"), RootComposite->NodePosY != ScrambleOrigin && Tall->NodePosY != ScrambleOrigin
				&& Under->NodePosY != ScrambleOrigin);
			TestTrue(TEXT("Arrange bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);

			TestTrue(TEXT("Undo arrange"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo restores the pile"), Under->NodePosX, UnderScrambledX);
			TestEqual(TEXT("Undo restores the root composite"), RootComposite->NodePosY, ScrambleOrigin);

			ExpectRaise(TEXT("Null tree"), TEXT("null"), []()
			{
				FSubsystem::AutoArrange(nullptr);
			});
			UBehaviorTree* Rootless = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Rootless, UBTComposite_Selector::StaticClass());
			FSubsystem::GetGraph(Rootless)->Nodes.Remove(FSubsystem::GetRootGraphNode(Rootless));
			ExpectRaise(TEXT("Rootless graph"), TEXT("no root node"), [Rootless]()
			{
				FSubsystem::AutoArrange(Rootless);
			});
			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("Read-only"), TEXT("read-only"), [this]()
			{
				FSubsystem::AutoArrange(Tree);
			});
			TestEqual(TEXT("Unchanged on refusal"), Under->NodePosX, UnderScrambledX);
		});
	});

	Describe(TEXT("Execution index"), [this]()
	{
		It(TEXT("Numbers from the current graph when the instances carry no indices, as after loading a saved tree"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Sequence = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Inner = FSubsystem::AddTask(Sequence, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Inner, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Last = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Loose = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("Loose"), Loose))
			{
				return;
			}
			// the numbered kinds this read handles: services on a composite and on a task, a wired composite decorator condition,
			// a task's own decorator next to its injected ones
			FSubsystem::AddService(Sequence, UBTService_DefaultFocus::StaticClass());
			FSubsystem::AddService(Last, UBTService_DefaultFocus::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Last);
			const TArray<UBehaviorTreeDecoratorGraphNode*> LogicNodes = FSubsystem::GetCompositeDecoratorGraphNodes(Composite);
			if (!TestEqual(TEXT("A new composite decorator holds its output node"), LogicNodes.Num(), 1))
			{
				return;
			}
			FSubsystem::ConnectCompositeDecoratorNodes(FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_TimeLimit::StaticClass())
				, LogicNodes[0]);
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Run = FSubsystem::AddTask(Sequence, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(Run, Subtree);
			FSubsystem::AddDecorator(Run, UBTDecorator_Blackboard::StaticClass());
			UEdGraphPin* LooseIn = Loose->GetInputPin();
			if (!TestNotNull(TEXT("Loose has an input pin"), LooseIn) || !TestEqual(TEXT("Loose is linked"), LooseIn->LinkedTo.Num(), 1))
			{
				return;
			}
			LooseIn->LinkedTo[0]->BreakLinkTo(LooseIn);
			FSubsystem::GetGraph(Tree)->UpdateAsset();
			const int32 InnerIndex = FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Inner));
			const int32 DecoratorIndex = FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Decorator));
			const int32 LastIndex = FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Last));
			TestTrue(TEXT("Compiled indices are distinct and non-zero"), InnerIndex > 0 && DecoratorIndex > 0 && LastIndex > 0
				&& InnerIndex != DecoratorIndex && DecoratorIndex != LastIndex);

			// the instances a graph node carries: its own, its services', its decorators' and its composite decorators' conditions
			auto InstancesOf = [](UBehaviorTreeGraphNode& Node, bool bWithDecorators)
			{
				TArray<UBTNode*> Instances = { Cast<UBTNode>(Node.NodeInstance) };
				for (UAIGraphNode* SubNode : Node.Services)
				{
					Instances.Add(Cast<UBTNode>(SubNode->NodeInstance));
				}
				for (UAIGraphNode* SubNode : Node.Decorators)
				{
					if (UBehaviorTreeGraphNode_CompositeDecorator* CompositeNode = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(SubNode))
					{
						Instances.Append(FSubsystem::GetCompositeDecoratorLogic(CompositeNode).Decorators);
					}
					else if (bWithDecorators)
					{
						Instances.Add(Cast<UBTNode>(SubNode->NodeInstance));
					}
				}
				Instances.Remove(nullptr);
				return Instances;
			};

			// the read numbers exactly as the compile did, for every connected instance: root composite, sequence and its service,
			// inner task and its decorator, run task with its own decorator and two injected ones, last task with its service and
			// its composite decorator's condition
			constexpr int32 NumberedInstances = 12;
			int32 Compared = 0;
			for (UEdGraphNode* EdNode : FSubsystem::GetGraph(Tree)->Nodes)
			{
				UBehaviorTreeGraphNode* Node = Cast<UBehaviorTreeGraphNode>(EdNode);
				if (!Node || Node == Loose || Cast<UBehaviorTreeGraphNode_Root>(Node))
				{
					continue;
				}
				// the root composite's decorators are root-level and carry no index
				for (UBTNode* Instance : InstancesOf(*Node, /*bWithDecorators*/Node != RootComposite))
				{
					TestEqual(FString::Printf(TEXT("%s reads the compiled index"), *Instance->GetNodeName())
						, FSubsystem::GetExecutionIndex(Instance), static_cast<int32>(Instance->GetExecutionIndex()));
					++Compared;
				}
			}
			TestEqual(TEXT("The comparison covered every numbered instance"), Compared, NumberedInstances);

			// what a tree looks like after loading: every instance carries the constructor's index, 0
			// the parent is nulled as well, so a read that re-parented would show
			for (UEdGraphNode* EdNode : FSubsystem::GetGraph(Tree)->Nodes)
			{
				if (UBehaviorTreeGraphNode* Node = Cast<UBehaviorTreeGraphNode>(EdNode))
				{
					for (UBTNode* Instance : InstancesOf(*Node, /*bWithDecorators*/true))
					{
						Instance->InitializeNode(nullptr, 0, 0, 0);
					}
				}
			}
			TestEqual(TEXT("Every instance reads 0 raw"), FSubsystem::GetNodeInstance(Last)->GetExecutionIndex(), 0);

			// a mode the compile would rewrite: the reads must not run that rewrite
			UBTDecorator* DecoratorInstance = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(Decorator));
			FByteProperty* ModeProperty = FindFProperty<FByteProperty>(UBTDecorator::StaticClass(), TEXT("FlowAbortMode"));
			if (!TestNotNull(TEXT("Decorator instance"), DecoratorInstance) || !TestNotNull(TEXT("FlowAbortMode property"), ModeProperty))
			{
				return;
			}
			ModeProperty->SetPropertyValue_InContainer(DecoratorInstance, static_cast<uint8>(EBTFlowAbortMode::LowerPriority));

			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;
			Tree->GetOutermost()->SetDirtyFlag(false);
			TestEqual(TEXT("Task index is recovered from the graph"), FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Inner)), InnerIndex);
			TestEqual(TEXT("Decorator index is recovered"), FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Decorator)), DecoratorIndex);
			TestEqual(TEXT("Inverse lookup agrees"), FSubsystem::FindGraphNodeByExecutionIndex(Tree, LastIndex), Last);
			ExpectRaise(TEXT("A disconnected task carrying 0 still raises"), TEXT("not connected"), [Loose]()
			{
				FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Loose));
			});
			TestEqual(TEXT("Reads do not rebuild"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore);
			TestFalse(TEXT("Reads do not dirty the package"), Tree->GetOutermost()->IsDirty());
			TestEqual(TEXT("Reads do not rewrite the abort mode"), DecoratorInstance->GetFlowAbortMode(), EBTFlowAbortMode::LowerPriority);
			TestNull(TEXT("Reads do not re-parent the instance"), DecoratorInstance->GetParentNode());
			TestEqual(TEXT("Reads leave the raw index alone"), static_cast<int32>(FSubsystem::GetNodeInstance(Last)->GetExecutionIndex()), 0);
		});

		It(TEXT("Follows the compiled order, round-trips through the inverse lookup, and raises for what has no index"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Sequence = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* First = FSubsystem::AddTask(Sequence, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Second = FSubsystem::AddTask(Sequence, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Last = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Second, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Service = FSubsystem::AddService(Sequence, UBTService_DefaultFocus::StaticClass());
			auto IndexOf = [](UBehaviorTreeGraphNode* Node)
			{
				return FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Node));
			};

			TestEqual(TEXT("Root composite is 0"), IndexOf(RootComposite), 0);
			TestTrue(TEXT("Depth-first order"), IndexOf(Sequence) < IndexOf(First) && IndexOf(First) < IndexOf(Second)
				&& IndexOf(Second) < IndexOf(Last));
			TestTrue(TEXT("A decorator precedes its owner and follows the previous sibling")
				, IndexOf(First) < IndexOf(Decorator) && IndexOf(Decorator) < IndexOf(Second));
			TestTrue(TEXT("A service sits between its owner and its children")
				, IndexOf(Sequence) < IndexOf(Service) && IndexOf(Service) < IndexOf(First));
			for (UBehaviorTreeGraphNode* Node : { RootComposite, Sequence, First, Second, Last, Decorator, Service })
			{
				TestEqual(FString::Printf(TEXT("Round trip for %s"), *Node->GetName())
					, FSubsystem::FindGraphNodeByExecutionIndex(Tree, IndexOf(Node)), Node);
			}
			// a composite decorator's conditions carry the indices; the lookup answers with the composite's graph node
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Last);
			const TArray<UBehaviorTreeDecoratorGraphNode*> CompositeNodes = FSubsystem::GetCompositeDecoratorGraphNodes(Composite);
			if (!TestTrue(TEXT("The composite decorator has its output node"), CompositeNodes.Num() > 0))
			{
				return;
			}
			UBehaviorTreeDecoratorGraphNode* Output = CompositeNodes[0];
			UBehaviorTreeDecoratorGraphNode* And = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::And);
			FSubsystem::ConnectCompositeDecoratorNodes(
				FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass()), And);
			FSubsystem::ConnectCompositeDecoratorNodes(
				FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_TimeLimit::StaticClass()), And);
			FSubsystem::ConnectCompositeDecoratorNodes(And, Output);
			const FBehaviorTreeCompositeDecoratorLogic Logic = FSubsystem::GetCompositeDecoratorLogic(Composite);
			if (TestEqual(TEXT("Two conditions compiled"), Logic.Decorators.Num(), 2))
			{
				const int32 FirstCondition = FSubsystem::GetExecutionIndex(Logic.Decorators[0]);
				const int32 SecondCondition = FSubsystem::GetExecutionIndex(Logic.Decorators[1]);
				TestTrue(TEXT("Conditions precede their owner"), IndexOf(Second) < FirstCondition
					&& FirstCondition < SecondCondition && SecondCondition < IndexOf(Last));
				TestEqual(TEXT("First condition resolves to the composite")
					, FSubsystem::FindGraphNodeByExecutionIndex(Tree, FirstCondition), Composite);
				TestEqual(TEXT("Second condition resolves to the composite")
					, FSubsystem::FindGraphNodeByExecutionIndex(Tree, SecondCondition), Composite);
				// once the conditions are gone the composite must not answer for the indices it used to span
				FSubsystem::DisconnectCompositeDecoratorNodes(And, Output);
				TestEqual(TEXT("Unwired composite contributes nothing"), FSubsystem::GetCompositeDecoratorLogic(Composite).Decorators.Num(), 0);
				// Last renumbers into FirstCondition's old index; SecondCondition's is carried by nothing, so a cached range would still answer it
				TestNull(TEXT("Stale range does not resolve to the composite"), FSubsystem::FindGraphNodeByExecutionIndex(Tree, SecondCondition));
				FSubsystem::ConnectCompositeDecoratorNodes(And, Output);
			}
			TestNull(TEXT("No node for an unused index"), FSubsystem::FindGraphNodeByExecutionIndex(Tree, 9000));
			ExpectRaise(TEXT("Negative index"), TEXT("not an execution index"), [this]()
			{
				FSubsystem::FindGraphNodeByExecutionIndex(Tree, -1);
			});
			ExpectRaise(TEXT("The disconnected marker is not an index"), TEXT("not an execution index"), [this]()
			{
				FSubsystem::FindGraphNodeByExecutionIndex(Tree, MAX_uint16);
			});
			ExpectRaise(TEXT("Null tree"), TEXT("null"), []()
			{
				FSubsystem::FindGraphNodeByExecutionIndex(nullptr, 0);
			});
			ExpectRaise(TEXT("Null instance"), TEXT("null"), []()
			{
				FSubsystem::GetExecutionIndex(nullptr);
			});

			UBehaviorTreeGraphNode* RootDecorator = FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			ExpectRaise(TEXT("Root-level decorator"), TEXT("root-level decorator"), [RootDecorator]()
			{
				FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(RootDecorator));
			});

			// unlink the sequence from the root composite; it and everything under it lose their indices
			UEdGraphPin* SequenceIn = Sequence->GetInputPin();
			UEdGraphPin* RootOut = SequenceIn && SequenceIn->LinkedTo.Num() ? SequenceIn->LinkedTo[0] : nullptr;
			if (!TestNotNull(TEXT("Sequence is linked"), RootOut))
			{
				return;
			}
			RootOut->BreakLinkTo(SequenceIn);
			FSubsystem::GetGraph(Tree)->UpdateAsset();
			ExpectRaise(TEXT("Disconnected composite"), TEXT("not connected"), [Sequence]()
			{
				FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Sequence));
			});
			ExpectRaise(TEXT("Task under a disconnected composite"), TEXT("not connected"), [First]()
			{
				FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(First));
			});
			ExpectRaise(TEXT("Subnode of a disconnected owner"), TEXT("not connected"), [Decorator]()
			{
				FSubsystem::GetExecutionIndex(FSubsystem::GetNodeInstance(Decorator));
			});
			UBehaviorTreeDecoratorGraphNode* Loose = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Blackboard::StaticClass());
			UBTNode* LooseInstance = Loose ? Cast<UBTNode>(Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(Loose)->NodeInstance) : nullptr;
			if (TestNotNull(TEXT("Loose condition"), LooseInstance))
			{
				ExpectRaise(TEXT("Condition the logic graph's output does not reach"), TEXT("not connected to its composite decorator")
					, [LooseInstance]()
				{
					FSubsystem::GetExecutionIndex(LooseInstance);
				});
			}
			const int32 LastIndex = IndexOf(Last);
			TestEqual(TEXT("The still-connected task renumbers after the root composite and its own conditions")
				, LastIndex, 1 + Logic.Decorators.Num());
			TestEqual(TEXT("Inverse lookup skips disconnected nodes"), FSubsystem::FindGraphNodeByExecutionIndex(Tree, LastIndex), Last);
		});
	});

	Describe(TEXT("Structure"), [this]()
	{
		It(TEXT("Adds a root composite, then children in order, and compiles them into the asset"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			TestTrue(TEXT("Asset root node is the composite instance"), Tree->RootNode == FSubsystem::GetNodeInstance(RootComposite));

			UBehaviorTreeGraphNode* First = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Second = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Front = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass(), /*Index*/0);
			TestEqual(TEXT("Children in index order"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Front, First, Second }));
			TestEqual(TEXT("Asset root composite has three children"), CompiledRootChildren(), 3);
			TestTrue(TEXT("Asset child order follows the graph"), CompiledRootChild(0) == FSubsystem::GetNodeInstance(Front));
		});

		It(TEXT("Gives the two-pin and subtree graph nodes to the exact classes only, as the editor's add menu does"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Parallel = FSubsystem::AddComposite(RootComposite, UBTComposite_SimpleParallel::StaticClass());
			UBehaviorTreeGraphNode* ParallelSubclass =
				FSubsystem::AddComposite(RootComposite, UGameAIToolsTests_SimpleParallelSubclass::StaticClass());
			UBehaviorTreeGraphNode* Run = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			UBehaviorTreeGraphNode* RunSubclass = FSubsystem::AddTask(RootComposite, UGameAIToolsTests_RunBehaviorSubclass::StaticClass());
			if (!TestNotNull(TEXT("Parallel"), Parallel) || !TestNotNull(TEXT("Parallel subclass"), ParallelSubclass)
				|| !TestNotNull(TEXT("Run"), Run) || !TestNotNull(TEXT("Run subclass"), RunSubclass))
			{
				return;
			}
			TestEqual(TEXT("Simple Parallel"), Parallel->GetClass(), UBehaviorTreeGraphNode_SimpleParallel::StaticClass());
			TestEqual(TEXT("Its subclass gets a plain composite node"), ParallelSubclass->GetClass()
				, UBehaviorTreeGraphNode_Composite::StaticClass());
			TestEqual(TEXT("Run Behavior"), Run->GetClass(), UBehaviorTreeGraphNode_SubtreeTask::StaticClass());
			TestEqual(TEXT("Its subclass gets a plain task node"), RunSubclass->GetClass(), UBehaviorTreeGraphNode_Task::StaticClass());
		});

		It(TEXT("Refuses to place nodes on a graph whose schema is not the Behavior Tree one"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraph* Graph = FSubsystem::GetGraph(Tree);
			const TSubclassOf<UEdGraphSchema> SavedSchema = Graph->Schema;
			Graph->Schema = UAIGraphSchema::StaticClass();
			ON_SCOPE_EXIT
			{
				Graph->Schema = SavedSchema;
			};
			ExpectRaise(TEXT("AddComposite on a foreign schema"), TEXT("not a Behavior Tree schema"), [this]()
			{
				FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			});
			TestEqual(TEXT("Nothing was added"), FSubsystem::GetChildGraphNodes(RootComposite).Num(), 0);
		});

		It(TEXT("Refuses a second root composite and reports the occupied slot in advance"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			ExpectRaise(TEXT("Second root composite"), TEXT("already has a root composite"), [this]()
			{
				FSubsystem::AddRootComposite(Tree, UBTComposite_Sequence::StaticClass());
			});
			TestEqual(TEXT("Root still has one child"), FSubsystem::GetChildGraphNodes(Root).Num(), 1);

			ExpectRaise(TEXT("AddComposite under the root"), TEXT("would replace"), [this]()
			{
				FSubsystem::AddComposite(Root, UBTComposite_Sequence::StaticClass());
			});

			UBehaviorTreeGraphNode* Other = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			const FBehaviorTreeConnectionCheck Check = FSubsystem::CanConnectNodes(Root, Other);
			TestFalse(TEXT("Not allowed"), Check.bAllowed);
			TestTrue(TEXT("Parent slot occupied"), Check.bParentSlotOccupied);
			TestTrue(TEXT("Child already parented"), Check.bChildAlreadyParented);
			TestTrue(TEXT("Reason names the replacement"), Check.Reason.Contains(TEXT("would replace")));
		});

		It(TEXT("Applies the Simple Parallel pin rules"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Parallel = FSubsystem::AddComposite(RootComposite, UBTComposite_SimpleParallel::StaticClass());
			if (!TestNotNull(TEXT("Parallel added"), Parallel))
			{
				return;
			}

			ExpectRaise(TEXT("Composite on pin 0"), TEXT("Only task nodes"), [Parallel]()
			{
				FSubsystem::AddComposite(Parallel, UBTComposite_Sequence::StaticClass(), -1, 0);
			});

			UBehaviorTreeGraphNode* MainTask = FSubsystem::AddTask(Parallel, UBTTask_Wait::StaticClass(), -1, 0);
			TestNotNull(TEXT("Task on pin 0 accepted"), MainTask);
			UBehaviorTreeGraphNode* Background = FSubsystem::AddComposite(Parallel, UBTComposite_Sequence::StaticClass(), -1, 1);
			TestNotNull(TEXT("Composite on pin 1 accepted"), Background);

			ExpectRaise(TEXT("Second node on pin 1"), TEXT("would replace"), [Parallel]()
			{
				FSubsystem::AddTask(Parallel, UBTTask_Wait::StaticClass(), -1, 1);
			});
			ExpectRaise(TEXT("Second task on pin 0"), TEXT("would replace"), [Parallel]()
			{
				FSubsystem::AddTask(Parallel, UBTTask_Wait::StaticClass(), -1, 0);
			});

			TestEqual(TEXT("Pin 0 lists the main task"), FSubsystem::GetChildGraphNodes(Parallel, 0), FNodes({ MainTask }));
			TestEqual(TEXT("Pin 1 lists the background branch"), FSubsystem::GetChildGraphNodes(Parallel, 1), FNodes({ Background }));
			const UBTCompositeNode* ParallelInstance = Cast<UBTCompositeNode>(FSubsystem::GetNodeInstance(Parallel));
			TestEqual(TEXT("Asset parallel has two children"), ParallelInstance ? ParallelInstance->GetChildrenNum() : -1, 2);

			const FBehaviorTreeConnectionCheck Check = FSubsystem::CanConnectNodes(Parallel, Background, 0);
			TestFalse(TEXT("Background composite cannot move to pin 0"), Check.bAllowed);
			TestTrue(TEXT("Reason is the schema's"), Check.Reason.Contains(TEXT("Only task nodes")));
		});

		It(TEXT("Refuses a child under a task, an out-of-range pin, a null parent and an abstract class without changing the graph"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			ExpectRaise(TEXT("Task under task"), TEXT("no output pins"), [Task]()
			{
				FSubsystem::AddTask(Task, UBTTask_Wait::StaticClass());
			});
			ExpectRaise(TEXT("Pin 1 of a composite"), TEXT("out of range"), [this]()
			{
				FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass(), -1, 1);
			});
			ExpectRaise(TEXT("Negative pin"), TEXT("out of range"), [this]()
			{
				FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass(), -1, -1);
			});
			ExpectRaise(TEXT("Null parent"), TEXT("null"), []()
			{
				FSubsystem::AddTask(nullptr, UBTTask_Wait::StaticClass());
			});
			ExpectRaise(TEXT("Abstract task"), TEXT("placeable"), [this]()
			{
				FSubsystem::AddTask(RootComposite, UBTTaskNode::StaticClass());
			});
			ExpectRaise(TEXT("Null class"), TEXT("placeable"), [this]()
			{
				FSubsystem::AddComposite(RootComposite, nullptr);
			});
			ExpectRaise(TEXT("Abstract root composite"), TEXT("placeable"), [this]()
			{
				FSubsystem::AddRootComposite(Sandbox->CreateTree(), UBTCompositeNode::StaticClass());
			});

			TestEqual(TEXT("Graph unchanged after refusals"), Tree->BTGraph->Nodes.Num(), NodeCount);
			TestEqual(TEXT("Asset unchanged after refusals"), CompiledRootChildren(), 1);
		});

		It(TEXT("CanConnectNodes validates its inputs"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTree* OtherTree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(OtherTree, UBTComposite_Selector::StaticClass());
			UBehaviorTreeGraphNode* OtherRoot = FSubsystem::GetRootGraphNode(OtherTree);

			ExpectRaise(TEXT("Null parent"), TEXT("null"), [Task]()
			{
				FSubsystem::CanConnectNodes(nullptr, Task);
			});
			ExpectRaise(TEXT("Null child"), TEXT("null"), [this]()
			{
				FSubsystem::CanConnectNodes(RootComposite, nullptr);
			});
			ExpectRaise(TEXT("Different graphs"), TEXT("different graphs"), [this, OtherRoot]()
			{
				FSubsystem::CanConnectNodes(OtherRoot, RootComposite);
			});
			ExpectRaise(TEXT("Root as child"), TEXT("no input pin"), [this]()
			{
				FSubsystem::CanConnectNodes(RootComposite, Root);
			});
			ExpectRaise(TEXT("Task as parent"), TEXT("no output pins"), [this, Task]()
			{
				FSubsystem::CanConnectNodes(Task, RootComposite);
			});

			const FBehaviorTreeConnectionCheck SameNode = FSubsystem::CanConnectNodes(RootComposite, RootComposite);
			TestFalse(TEXT("Same node refused"), SameNode.bAllowed);
			TestTrue(TEXT("Same node reason"), SameNode.Reason.Contains(TEXT("same node")));

			UBehaviorTreeGraphNode* Sequence = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			const FBehaviorTreeConnectionCheck Reparent = FSubsystem::CanConnectNodes(Sequence, Task);
			TestTrue(TEXT("Task may move under the sequence"), Reparent.bAllowed);
			TestTrue(TEXT("Task is already parented"), Reparent.bChildAlreadyParented);
			TestFalse(TEXT("Sequence pin is not single-link"), Reparent.bParentSlotOccupied);
			TestTrue(TEXT("No reason when allowed"), Reparent.Reason.IsEmpty());

			const FBehaviorTreeConnectionCheck Cycle = FSubsystem::CanConnectNodes(Sequence, RootComposite);
			TestFalse(TEXT("Cycle refused"), Cycle.bAllowed);
			TestTrue(TEXT("Cycle reason"), Cycle.Reason.Contains(TEXT("cycle")));
		});

		It(TEXT("Moves a child among its siblings and recompiles the order"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* A = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* B = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* C = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());

			FSubsystem::MoveGraphNode(RootComposite, C, 0);
			TestEqual(TEXT("C moved to the front"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ C, A, B }));
			TestTrue(TEXT("Asset order follows"), CompiledRootChild(0) == FSubsystem::GetNodeInstance(C));

			FSubsystem::MoveGraphNode(RootComposite, C, 99);
			TestEqual(TEXT("Past the end appends"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ A, B, C }));

			FSubsystem::MoveGraphNode(RootComposite, A, -1);
			TestEqual(TEXT("-1 appends"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ B, C, A }));

			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;
			const int32 TransactionsBefore = GEditor->Trans->GetQueueLength();
			Tree->GetOutermost()->SetDirtyFlag(false);
			FSubsystem::MoveGraphNode(RootComposite, C, 1);
			FSubsystem::MoveGraphNode(RootComposite, A, -1);
			FSubsystem::MoveGraphNode(RootComposite, A, 99);
			TestEqual(TEXT("Same-index moves change nothing"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ B, C, A }));
			TestEqual(TEXT("Same-index moves do not rebuild"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore);
			TestEqual(TEXT("Same-index moves open no transaction"), GEditor->Trans->GetQueueLength(), TransactionsBefore);
			TestFalse(TEXT("Same-index moves do not dirty the package"), Tree->GetOutermost()->IsDirty());

			// a position set outside this subsystem: the child already reads at the index, but the compile has not caught up
			C->NodePosX = B->NodePosX - 1000;
			TestEqual(TEXT("C reads first"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ C, B, A }));
			FSubsystem::MoveGraphNode(RootComposite, C, 0);
			TestEqual(TEXT("A move to the read index still recompiles"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore + 1);
			TestTrue(TEXT("The compiled order caught up"), CompiledRootChild(0) == FSubsystem::GetNodeInstance(C));

			ExpectRaise(TEXT("Not a child"), TEXT("not a child"), [this]()
			{
				FSubsystem::MoveGraphNode(Root, Root, 0);
			});
			ExpectRaise(TEXT("Null"), TEXT("null"), [A]()
			{
				FSubsystem::MoveGraphNode(nullptr, A, 0);
			});
		});

		It(TEXT("Removes a branch with its descendants and refuses the root and subnodes"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Branch = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddTask(Branch, UBTTask_Wait::StaticClass());
			FSubsystem::AddTask(Branch, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Kept = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("Kept task added"), Kept))
			{
				return;
			}
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			FSubsystem::RemoveGraphNode(Branch);
			TestEqual(TEXT("Only the kept task remains"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Kept }));
			TestEqual(TEXT("Branch and its two tasks left the graph"), Tree->BTGraph->Nodes.Num(), NodeCount - 3);
			TestEqual(TEXT("Asset recompiled"), CompiledRootChildren(), 1);

			ExpectRaise(TEXT("Root"), TEXT("root node"), [this]()
			{
				FSubsystem::RemoveGraphNode(Root);
			});
			ExpectRaise(TEXT("Null"), TEXT("null"), []()
			{
				FSubsystem::RemoveGraphNode(nullptr);
			});
			// raw check: PVS-Studio V522 still fires after TestNotNull guards in this spec
			if (Kept == nullptr)
			{
				AddError(TEXT("Kept task is null"));
				return;
			}
			UBehaviorTreeGraphNode* Decorator = AttachSubnode<UBehaviorTreeGraphNode_Decorator>(*Kept, UBTDecorator_Cooldown::StaticClass());
			ExpectRaise(TEXT("Subnode"), TEXT("decorator or service"), [Decorator]()
			{
				FSubsystem::RemoveGraphNode(Decorator);
			});
			TestEqual(TEXT("Subnode still attached"), FSubsystem::GetDecoratorGraphNodes(Kept).Num(), 1);
		});

		It(TEXT("Refuses every edit on a tree in a read-only folder, leaving it unchanged"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* A = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* B = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();

			ExpectRaise(TEXT("AddTask"), TEXT("read-only"), [this]()
			{
				FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			});
			ExpectRaise(TEXT("AddComposite"), TEXT("read-only"), [this]()
			{
				FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			});
			UBehaviorTree* Fresh = Sandbox->CreateTree();
			ExpectRaise(TEXT("AddRootComposite"), TEXT("read-only"), [Fresh]()
			{
				FSubsystem::AddRootComposite(Fresh, UBTComposite_Sequence::StaticClass());
			});
			TestTrue(TEXT("No graph was created before the refusal"), Fresh && Fresh->BTGraph == nullptr);
			ExpectRaise(TEXT("MoveGraphNode"), TEXT("read-only"), [this, B]()
			{
				FSubsystem::MoveGraphNode(RootComposite, B, 0);
			});
			ExpectRaise(TEXT("RemoveGraphNode"), TEXT("read-only"), [A]()
			{
				FSubsystem::RemoveGraphNode(A);
			});

			TestEqual(TEXT("Children unchanged"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ A, B }));
			TestEqual(TEXT("Node count unchanged"), Tree->BTGraph->Nodes.Num(), NodeCount);
			TestNotNull(TEXT("Reads still work"), FSubsystem::GetNodeInstance(A));
		});

		It(TEXT("Keeps sibling X positions distinct when inserting into a closed gap"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* First = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Last = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			FNodes Expected = { First, Last };
			for (int32 Count = 0; Count < InsertsIntoOneGap; ++Count)
			{
				Expected.Insert(FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass(), /*Index*/1), 1);
			}
			TestEqual(TEXT("Insert order is kept"), FSubsystem::GetChildGraphNodes(RootComposite), Expected);

			const TArray<int32> Positions = ChildXPositions(RootComposite);
			bool bStrictlyIncreasing = Positions.Num() == Expected.Num();
			for (int32 Index = 1; Index < Positions.Num(); ++Index)
			{
				bStrictlyIncreasing &= Positions[Index] > Positions[Index - 1];
			}
			TestTrue(TEXT("X positions strictly increase"), bStrictlyIncreasing);
		});

		It(TEXT("Reads and inserts siblings in X order after a position set outside this subsystem"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* A = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* B = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* C = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			if (!TestNotNull(TEXT("A"), A) || !TestNotNull(TEXT("B"), B) || !TestNotNull(TEXT("C"), C))
			{
				return;
			}
			// what BlueprintToolset's SetNodePosition does: the position only, the pin's link order left as it was
			C->NodePosX = A->NodePosX - 1000;
			TestEqual(TEXT("Children read in X order before any rebuild"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ C, A, B }));

			UBehaviorTreeGraphNode* First = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass(), /*Index*/0);
			TestEqual(TEXT("Index 0 lands before the moved node"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ First, C, A, B }));
			TestTrue(TEXT("Compiled order follows"), CompiledRootChild(0) == FSubsystem::GetNodeInstance(First)
				&& CompiledRootChild(1) == FSubsystem::GetNodeInstance(C));

			UBehaviorTreeGraphNode* Removed = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass(), /*Index*/2);
			UBehaviorTreeGraphNode* Kept = FSubsystem::AddTask(Removed, UBTTask_Wait::StaticClass());
			B->NodePosX = First->NodePosX - 1000;
			FSubsystem::RemoveNodeKeepChildren(Removed);
			TestEqual(TEXT("The sibling list rewritten by RemoveNodeKeepChildren keeps the moved node's place")
				, FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ B, First, C, Kept, A }));

			A->NodePosX = Kept->NodePosX;
			A->NodePosY = Kept->NodePosY - 10;
			TestEqual(TEXT("Equal X reads in Y order, as the compile sorts"), FSubsystem::GetChildGraphNodes(RootComposite)
				, FNodes({ B, First, C, A, Kept }));
			UBehaviorTreeGraphNode* Between = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass(), /*Index*/4);
			TestEqual(TEXT("An insert between tied siblings respaces them in their running order"), FSubsystem::GetChildGraphNodes(RootComposite)
				, FNodes({ B, First, C, A, Between, Kept }));
			TestTrue(TEXT("Compiled order agrees"), CompiledRootChild(3) == FSubsystem::GetNodeInstance(A)
				&& CompiledRootChild(4) == FSubsystem::GetNodeInstance(Between) && CompiledRootChild(5) == FSubsystem::GetNodeInstance(Kept));

			// a full tie: the read keeps whatever order the compile settled on, and repeated reads do not flip it
			Between->NodePosX = A->NodePosX;
			Between->NodePosY = A->NodePosY;
			FSubsystem::GetGraph(Tree)->UpdateAsset();
			const FNodes Tied = FSubsystem::GetChildGraphNodes(RootComposite);
			TestEqual(TEXT("Six children"), Tied.Num(), 6);
			for (int32 Index = 0; Index < Tied.Num(); ++Index)
			{
				TestTrue(TEXT("Read order is the compiled order through a full tie")
					, CompiledRootChild(Index) == FSubsystem::GetNodeInstance(Tied[Index]));
			}
			TestEqual(TEXT("A second read agrees"), FSubsystem::GetChildGraphNodes(RootComposite), Tied);
			// the execution indices of fully tied siblings are not asserted: the editor's numbering pass sorts them with an
			// unstable sort of its own and may permute them against the compiled child order
		});

		It(TEXT("Undo reverts an add, a move and a remove in graph and asset"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* A = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			TestTrue(TEXT("Undo add"), GEditor->UndoTransaction());
			TestEqual(TEXT("Add undone in graph"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ A }));
			TestEqual(TEXT("Add undone in node list"), Tree->BTGraph->Nodes.Num(), NodeCount);
			TestEqual(TEXT("Add undone in asset"), CompiledRootChildren(), 1);

			UBehaviorTreeGraphNode* B = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			FSubsystem::MoveGraphNode(RootComposite, B, 0);
			TestEqual(TEXT("Moved"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ B, A }));
			TestTrue(TEXT("Undo move"), GEditor->UndoTransaction());
			TestEqual(TEXT("Move undone in graph"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ A, B }));
			TestTrue(TEXT("Move undone in asset"), CompiledRootChild(0) == FSubsystem::GetNodeInstance(A));

			FSubsystem::RemoveGraphNode(A);
			TestTrue(TEXT("Undo remove"), GEditor->UndoTransaction());
			TestEqual(TEXT("Remove undone in graph"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ A, B }));
			TestEqual(TEXT("Remove undone in node list"), Tree->BTGraph->Nodes.Num(), NodeCount + 1);
			TestEqual(TEXT("Remove undone in asset"), CompiledRootChildren(), 2);
		});
	});

	Describe(TEXT("Relinking"), [this]()
	{
		It(TEXT("Reparents a branch with its subnodes and settings, into a composite and into a Simple Parallel slot"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Branch = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Leaf = FSubsystem::AddTask(Branch, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Branch, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Other = FSubsystem::AddComposite(RootComposite, UBTComposite_Selector::StaticClass());
			UBehaviorTreeGraphNode* OtherTask = FSubsystem::AddTask(Other, UBTTask_Wait::StaticClass());
			UBTNode* BranchInstance = FSubsystem::GetNodeInstance(Branch);
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			FSubsystem::ReparentNode(Branch, Other, /*Index*/0);
			TestEqual(TEXT("Branch left the root composite"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Other }));
			TestEqual(TEXT("Branch is first under Other"), FSubsystem::GetChildGraphNodes(Other), FNodes({ Branch, OtherTask }));
			TestEqual(TEXT("Branch keeps its child"), FSubsystem::GetChildGraphNodes(Branch), FNodes({ Leaf }));
			TestEqual(TEXT("Branch keeps its decorator"), FSubsystem::GetDecoratorGraphNodes(Branch), FNodes({ Decorator }));
			TestTrue(TEXT("Instance kept"), FSubsystem::GetNodeInstance(Branch) == BranchInstance);
			TestEqual(TEXT("No node created or lost"), Tree->BTGraph->Nodes.Num(), NodeCount);
			if (TestEqual(TEXT("Compiled root has one child"), CompiledRootChildren(), 1))
			{
				const UBTCompositeNode* OtherInstance = Cast<UBTCompositeNode>(FSubsystem::GetNodeInstance(Other));
				TestTrue(TEXT("Compiled branch moved"), OtherInstance && OtherInstance->GetChildrenNum() == 2
					&& OtherInstance->GetChildNode(0) == BranchInstance);
			}

			UBehaviorTreeGraphNode* Parallel = FSubsystem::AddComposite(RootComposite, UBTComposite_SimpleParallel::StaticClass());
			FSubsystem::ReparentNode(Branch, Parallel, -1, /*OutputPin*/1);
			TestEqual(TEXT("Branch in the background slot"), FSubsystem::GetChildGraphNodes(Parallel, 1), FNodes({ Branch }));
			TestEqual(TEXT("Other lost it"), FSubsystem::GetChildGraphNodes(Other), FNodes({ OtherTask }));
		});

		It(TEXT("Refuses a reparent the schema refuses, leaving the graph unchanged"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Branch = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Parallel = FSubsystem::AddComposite(RootComposite, UBTComposite_SimpleParallel::StaticClass());
			const FNodes Before = FSubsystem::GetChildGraphNodes(RootComposite);

			ExpectRaise(TEXT("Composite into the main slot"), TEXT("Only task nodes"), [Branch, Parallel]()
			{
				FSubsystem::ReparentNode(Branch, Parallel, /*Index*/-1, /*OutputPin*/0);
			});
			ExpectRaise(TEXT("Into an occupied root pin"), TEXT("would replace"), [this, Branch]()
			{
				FSubsystem::ReparentNode(Branch, Root);
			});
			ExpectRaise(TEXT("Under its own descendant"), TEXT("cycle"), [Branch]()
			{
				UBehaviorTreeGraphNode* Inner = FSubsystem::AddComposite(Branch, UBTComposite_Sequence::StaticClass());
				FSubsystem::ReparentNode(Branch, Inner);
			});
			ExpectRaise(TEXT("Under a task"), TEXT("no output pins"), [Branch, Task]()
			{
				FSubsystem::ReparentNode(Branch, Task);
			});
			ExpectRaise(TEXT("The root node"), TEXT("root node"), [this, Branch]()
			{
				FSubsystem::ReparentNode(Root, Branch);
			});
			ExpectRaise(TEXT("A decorator"), TEXT("not a composite or task"), [this, Branch]()
			{
				FSubsystem::ReparentNode(FSubsystem::AddDecorator(Branch, UBTDecorator_Cooldown::StaticClass()), RootComposite);
			});
			ExpectRaise(TEXT("Null"), TEXT("null"), [Branch]()
			{
				FSubsystem::ReparentNode(Branch, nullptr);
			});
			TestEqual(TEXT("Root composite children unchanged"), FSubsystem::GetChildGraphNodes(RootComposite), Before);

			UBehaviorTree* OtherTree = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* OtherRoot = FSubsystem::AddRootComposite(OtherTree, UBTComposite_Selector::StaticClass());
			ExpectRaise(TEXT("Into another graph"), TEXT("different graphs"), [Branch, OtherRoot]()
			{
				FSubsystem::ReparentNode(Branch, OtherRoot);
			});

			FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			ExpectRaise(TEXT("Root composite with root decorators"), TEXT("root decorator"), [this, Branch]()
			{
				FSubsystem::ReparentNode(RootComposite, Branch);
			});

			UBehaviorTreeGraphNode* BranchDecorator = FSubsystem::AddDecorator(Branch, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* TaskDecorator = FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			FSubsystem::RemoveSubnode(TaskDecorator);
			ExpectRaise(TEXT("Stale subnode handle after RemoveSubnode"), TEXT("stale"), [this, TaskDecorator]()
			{
				FSubsystem::MoveSubnode(TaskDecorator, RootComposite);
			});
			FSubsystem::RemoveGraphNode(Branch);
			ExpectRaise(TEXT("Stale handle"), TEXT("stale"), [this, Branch]()
			{
				FSubsystem::ReparentNode(Branch, RootComposite);
			});
			ExpectRaise(TEXT("Stale handle as parent"), TEXT("stale"), [Branch, Task]()
			{
				FSubsystem::ReparentNode(Task, Branch);
			});
			ExpectRaise(TEXT("Stale subnode handle of a removed branch"), TEXT("stale"), [this, BranchDecorator]()
			{
				FSubsystem::MoveSubnode(BranchDecorator, RootComposite);
			});
		});

		It(TEXT("Moves the root pin's node and bumps the ModCounter when the root composite changes"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Inner = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Leaf = FSubsystem::AddTask(Inner, UBTTask_Wait::StaticClass());
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			// the root composite has exactly one composite child, so it can go and its child takes the root pin
			FSubsystem::RemoveNodeKeepChildren(RootComposite);
			TestEqual(TEXT("Inner took the root pin"), FSubsystem::GetChildGraphNodes(Root), FNodes({ Inner }));
			TestTrue(TEXT("Asset root is Inner"), Tree->RootNode == FSubsystem::GetNodeInstance(Inner));
			TestEqual(TEXT("Leaf kept"), FSubsystem::GetChildGraphNodes(Inner), FNodes({ Leaf }));
			TestTrue(TEXT("Root change bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);

			// every other node hangs under the root pin's node, so reparenting it away is always a cycle
			UBehaviorTreeGraphNode* Fresh = FSubsystem::AddComposite(Inner, UBTComposite_Selector::StaticClass());
			ExpectRaise(TEXT("Root composite under its own descendant"), TEXT("cycle"), [Inner, Fresh]()
			{
				FSubsystem::ReparentNode(Inner, Fresh);
			});
			TestEqual(TEXT("Root pin unchanged"), FSubsystem::GetChildGraphNodes(Root), FNodes({ Inner }));
		});

		It(TEXT("Removes a node keeping its children in its slot, and refuses when a child cannot hang there"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* First = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Middle = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Last = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* A = FSubsystem::AddTask(Middle, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* B = FSubsystem::AddComposite(Middle, UBTComposite_Selector::StaticClass());
			FSubsystem::AddDecorator(Middle, UBTDecorator_Cooldown::StaticClass());
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			FSubsystem::RemoveNodeKeepChildren(Middle);
			TestEqual(TEXT("Children took the slot in order"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ First, A, B, Last }));
			TestEqual(TEXT("Only the node left the graph"), Tree->BTGraph->Nodes.Num(), NodeCount - 1);
			TestEqual(TEXT("Compiled children follow"), CompiledRootChildren(), 4);
			TestTrue(TEXT("Compiled order follows"), CompiledRootChild(1) == FSubsystem::GetNodeInstance(A)
				&& CompiledRootChild(2) == FSubsystem::GetNodeInstance(B));

			// the root pin takes one composite, so the root composite can go only when it has exactly one composite child
			ExpectRaise(TEXT("Root composite with several children"), TEXT("takes one link"), [this]()
			{
				FSubsystem::RemoveNodeKeepChildren(RootComposite);
			});
			TestEqual(TEXT("Graph unchanged"), FSubsystem::GetChildGraphNodes(Root), FNodes({ RootComposite }));
			UBehaviorTree* Small = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* SmallRoot = FSubsystem::AddRootComposite(Small, UBTComposite_Selector::StaticClass());
			FSubsystem::AddTask(SmallRoot, UBTTask_Wait::StaticClass());
			ExpectRaise(TEXT("Task child under the root pin"), TEXT("Only composite nodes"), [SmallRoot]()
			{
				FSubsystem::RemoveNodeKeepChildren(SmallRoot);
			});
			TestEqual(TEXT("Small tree unchanged"), FSubsystem::GetChildGraphNodes(FSubsystem::GetRootGraphNode(Small)), FNodes({ SmallRoot }));

			ExpectRaise(TEXT("The root node"), TEXT("root node"), [this]()
			{
				FSubsystem::RemoveNodeKeepChildren(Root);
			});
			ExpectRaise(TEXT("Null"), TEXT("null"), []()
			{
				FSubsystem::RemoveNodeKeepChildren(nullptr);
			});
		});

		It(TEXT("Undo reverts a reparent and a remove-keep-children in graph and asset"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Branch = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Leaf = FSubsystem::AddTask(Branch, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Other = FSubsystem::AddComposite(RootComposite, UBTComposite_Selector::StaticClass());
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			FSubsystem::ReparentNode(Branch, Other);
			TestTrue(TEXT("Reparent bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);
			TestTrue(TEXT("Undo reparent"), GEditor->UndoTransaction());
			TestEqual(TEXT("Reparent undone"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Branch, Other }));
			TestEqual(TEXT("Other empty again"), FSubsystem::GetChildGraphNodes(Other).Num(), 0);
			TestEqual(TEXT("Reparent undone in asset"), CompiledRootChildren(), 2);

			FSubsystem::RemoveNodeKeepChildren(Branch);
			TestEqual(TEXT("Leaf took the slot"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Leaf, Other }));
			TestTrue(TEXT("Remove-keep-children bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);
			TestTrue(TEXT("Undo remove-keep-children"), GEditor->UndoTransaction());
			TestEqual(TEXT("Branch back"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Branch, Other }));
			TestEqual(TEXT("Leaf back under Branch"), FSubsystem::GetChildGraphNodes(Branch), FNodes({ Leaf }));
			TestEqual(TEXT("Node count back"), Tree->BTGraph->Nodes.Num(), NodeCount);
			TestEqual(TEXT("Asset back"), CompiledRootChildren(), 2);

			FSubsystem::ReparentNode(Other, RootComposite, 0);
			TestEqual(TEXT("Same-pin reparent reorders"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Other, Branch }));
			FSubsystem::ReparentNode(Other, RootComposite, 0);
			FSubsystem::ReparentNode(Other, RootComposite, -1);
			TestEqual(TEXT("-1 moves last"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Branch, Other }));
			FSubsystem::ReparentNode(Other, RootComposite, 1);
			FSubsystem::ReparentNode(Other, RootComposite, 99);
			// three no-ops recorded no transaction, so one undo reverts the move to -1
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo reverted the real reorder, not a no-op"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Other, Branch }));
		});

		It(TEXT("Handles Simple Parallel pins in remove-keep-children and refuses an occupied slot"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Parallel = FSubsystem::AddComposite(RootComposite, UBTComposite_SimpleParallel::StaticClass());
			UBehaviorTreeGraphNode* Main = FSubsystem::AddTask(Parallel, UBTTask_Wait::StaticClass(), -1, 0);
			UBehaviorTreeGraphNode* Background = FSubsystem::AddComposite(Parallel, UBTComposite_Sequence::StaticClass(), -1, 1);
			UBehaviorTreeGraphNode* Spare = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());

			ExpectRaise(TEXT("Into the occupied background slot"), TEXT("would replace"), [Spare, Parallel]()
			{
				FSubsystem::ReparentNode(Spare, Parallel, -1, 1);
			});
			TestEqual(TEXT("Background slot unchanged"), FSubsystem::GetChildGraphNodes(Parallel, 1), FNodes({ Background }));
			TestEqual(TEXT("Spare unchanged"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Parallel, Spare }));

			FSubsystem::RemoveNodeKeepChildren(Parallel);
			TestEqual(TEXT("Main then background took the slot"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Main, Background, Spare }));
			TestEqual(TEXT("Compiled"), CompiledRootChildren(), 3);

			FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			ExpectRaise(TEXT("Root composite with root decorators"), TEXT("root decorator"), [this]()
			{
				FSubsystem::RemoveNodeKeepChildren(RootComposite);
			});
			TestEqual(TEXT("Root pin unchanged"), FSubsystem::GetChildGraphNodes(Root), FNodes({ RootComposite }));
		});

		It(TEXT("Refuses relinking on a read-only tree"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Branch = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Other = FSubsystem::AddComposite(RootComposite, UBTComposite_Selector::StaticClass());
			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("ReparentNode read-only"), TEXT("read-only"), [Branch, Other]()
			{
				FSubsystem::ReparentNode(Branch, Other);
			});
			ExpectRaise(TEXT("RemoveNodeKeepChildren read-only"), TEXT("read-only"), [Branch]()
			{
				FSubsystem::RemoveNodeKeepChildren(Branch);
			});
			TestEqual(TEXT("Unchanged"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Branch, Other }));
		});
	});

	Describe(TEXT("Subnodes"), [this]()
	{
		It(TEXT("Attaches decorators and services to composites and tasks and compiles them into the asset"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			TestTrue(TEXT("Decorator allowed on a task"), FSubsystem::CanAttachSubnode(Task, UBTDecorator_Cooldown::StaticClass()).bAllowed);
			TestTrue(TEXT("Service allowed on a composite")
				, FSubsystem::CanAttachSubnode(RootComposite, UBTService_DefaultFocus::StaticClass()).bAllowed);

			UBehaviorTreeGraphNode* TaskDecorator = FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* TaskService = FSubsystem::AddService(Task, UBTService_DefaultFocus::StaticClass());
			UBehaviorTreeGraphNode* CompositeService = FSubsystem::AddService(RootComposite, UBTService_DefaultFocus::StaticClass());
			TestEqual(TEXT("Task decorators"), FSubsystem::GetDecoratorGraphNodes(Task), FNodes({ TaskDecorator }));
			TestEqual(TEXT("Task services"), FSubsystem::GetServiceGraphNodes(Task), FNodes({ TaskService }));
			TestEqual(TEXT("Composite services"), FSubsystem::GetServiceGraphNodes(RootComposite), FNodes({ CompositeService }));
			TestTrue(TEXT("ModCounter moved for a non-root owner"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);

			if (TestEqual(TEXT("Compiled child count"), CompiledRootChildren(), 1))
			{
				const FBTCompositeChild& Child = Tree->RootNode->Children[0];
				TestTrue(TEXT("Compiled child decorator"), Child.Decorators.Num() == 1
					&& Child.Decorators[0] == FSubsystem::GetNodeInstance(TaskDecorator));
				TestTrue(TEXT("Compiled task service"), Child.ChildTask && Child.ChildTask->Services.Num() == 1
					&& Child.ChildTask->Services[0] == FSubsystem::GetNodeInstance(TaskService));
				TestTrue(TEXT("Compiled composite service"), Tree->RootNode->Services.Num() == 1
					&& Tree->RootNode->Services[0] == FSubsystem::GetNodeInstance(CompositeService));
			}
		});

		It(TEXT("Refuses the root node, a subnode owner, a wrong class, a null owner and a read-only tree"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			const FBehaviorTreeAttachCheck OnRoot = FSubsystem::CanAttachSubnode(Root, UBTDecorator_Cooldown::StaticClass());
			TestFalse(TEXT("Root refused"), OnRoot.bAllowed);
			TestTrue(TEXT("Root reason"), OnRoot.Reason.Contains(TEXT("root node")));
			ExpectRaise(TEXT("AddDecorator on the root"), TEXT("root node"), [this]()
			{
				FSubsystem::AddDecorator(Root, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("AddService on the root"), TEXT("root node"), [this]()
			{
				FSubsystem::AddService(Root, UBTService_DefaultFocus::StaticClass());
			});
			TestEqual(TEXT("Nothing attached to the root"), Root->SubNodes.Num(), 0);

			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(RootComposite, UBTDecorator_Cooldown::StaticClass());
			const FBehaviorTreeAttachCheck OnDecorator = FSubsystem::CanAttachSubnode(Decorator, UBTService_DefaultFocus::StaticClass());
			TestFalse(TEXT("Decorator owner refused"), OnDecorator.bAllowed);
			TestTrue(TEXT("Decorator owner reason"), OnDecorator.Reason.Contains(TEXT("not a composite or task")));
			ExpectRaise(TEXT("AddDecorator on a decorator"), TEXT("not a composite or task"), [Decorator]()
			{
				FSubsystem::AddDecorator(Decorator, UBTDecorator_Cooldown::StaticClass());
			});

			ExpectRaise(TEXT("Task class is not a subnode class"), TEXT("not a decorator or service class"), [this]()
			{
				FSubsystem::CanAttachSubnode(RootComposite, UBTTask_Wait::StaticClass());
			});
			const FBehaviorTreeAttachCheck Abstract = FSubsystem::CanAttachSubnode(RootComposite, UBTDecorator::StaticClass());
			TestFalse(TEXT("Abstract class refused by the check"), Abstract.bAllowed);
			TestTrue(TEXT("Abstract class reason"), Abstract.Reason.Contains(TEXT("not a placeable")));
			ExpectRaise(TEXT("Abstract decorator"), TEXT("placeable"), [this]()
			{
				FSubsystem::AddDecorator(RootComposite, UBTDecorator::StaticClass());
			});
			ExpectRaise(TEXT("Abstract service"), TEXT("placeable"), [this]()
			{
				FSubsystem::AddService(RootComposite, UBTService::StaticClass());
			});
			ExpectRaise(TEXT("Null owner"), TEXT("null"), []()
			{
				FSubsystem::AddDecorator(nullptr, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("Null owner for the check"), TEXT("null"), []()
			{
				FSubsystem::CanAttachSubnode(nullptr, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("Detached subnode"), TEXT("not a decorator or service attached"), [this]()
			{
				FSubsystem::RemoveSubnode(RootComposite);
			});
			ExpectRaise(TEXT("Null subnode"), TEXT("null"), []()
			{
				FSubsystem::MoveSubnode(nullptr, nullptr, 0);
			});

			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("AddDecorator read-only"), TEXT("read-only"), [this]()
			{
				FSubsystem::AddDecorator(RootComposite, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("AddService read-only"), TEXT("read-only"), [this]()
			{
				FSubsystem::AddService(RootComposite, UBTService_DefaultFocus::StaticClass());
			});
			ExpectRaise(TEXT("MoveSubnode read-only"), TEXT("read-only"), [this, Decorator]()
			{
				FSubsystem::MoveSubnode(Decorator, RootComposite, 0);
			});
			ExpectRaise(TEXT("RemoveSubnode read-only"), TEXT("read-only"), [Decorator]()
			{
				FSubsystem::RemoveSubnode(Decorator);
			});
			TestEqual(TEXT("Decorator still attached"), FSubsystem::GetDecoratorGraphNodes(RootComposite), FNodes({ Decorator }));
		});

		It(TEXT("Moves a subnode within and across owners and removes it, recompiling the asset"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* TaskA = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* TaskB = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* First = FSubsystem::AddDecorator(TaskA, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Second = FSubsystem::AddDecorator(TaskA, UBTDecorator_TimeLimit::StaticClass());
			UBTNode* SecondInstance = FSubsystem::GetNodeInstance(Second);
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			FSubsystem::MoveSubnode(Second, TaskA, 0);
			TestEqual(TEXT("Reordered within the owner"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ Second, First }));
			FSubsystem::MoveSubnode(Second, TaskA, -1);
			TestEqual(TEXT("-1 moves last"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ First, Second }));

			FSubsystem::MoveSubnode(Second, TaskB);
			TestEqual(TEXT("Old owner lost it"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ First }));
			TestEqual(TEXT("New owner has it"), FSubsystem::GetDecoratorGraphNodes(TaskB), FNodes({ Second }));
			TestTrue(TEXT("Instance kept"), FSubsystem::GetNodeInstance(Second) == SecondInstance);
			// raw check: PVS-Studio V522 still fires after TestNotNull guards in this spec
			if (Second == nullptr)
			{
				AddError(TEXT("Moved decorator is null"));
				return;
			}
			TestTrue(TEXT("Parent updated"), Second->ParentNode == TaskB);
			TestTrue(TEXT("ModCounter moved for a move between tasks"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);
			const int32 ModCounterAfterMoves = FSubsystem::GetGraph(Tree)->ModCounter;
			if (TestEqual(TEXT("Compiled children"), CompiledRootChildren(), 2))
			{
				TestTrue(TEXT("Compiled decorator moved"), Tree->RootNode->Children[1].Decorators.Num() == 1
					&& Tree->RootNode->Children[1].Decorators[0] == SecondInstance);
			}

			FSubsystem::MoveSubnode(Second, RootComposite);
			TestTrue(TEXT("Move onto the root composite bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterAfterMoves);
			const int32 ModCounterAfterRootMove = FSubsystem::GetGraph(Tree)->ModCounter;
			TestEqual(TEXT("Now a root decorator"), FSubsystem::GetRootDecoratorGraphNodes(Tree), FNodes({ Second }));

			FSubsystem::RemoveSubnode(Second);
			TestEqual(TEXT("Removed from the root composite"), FSubsystem::GetRootDecoratorGraphNodes(Tree).Num(), 0);
			TestTrue(TEXT("Removal from the root composite bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterAfterRootMove);
			FSubsystem::RemoveSubnode(First);
			TestEqual(TEXT("Removed from the task"), FSubsystem::GetDecoratorGraphNodes(TaskA).Num(), 0);
			if (TestEqual(TEXT("Compiled children after removal"), CompiledRootChildren(), 2))
			{
				TestEqual(TEXT("Compiled decorators gone"), Tree->RootNode->Children[0].Decorators.Num(), 0);
			}
		});

		It(TEXT("Moves a composite decorator between tasks"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* TaskA = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* TaskB = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(TaskA);
			if (!TestNotNull(TEXT("Composite decorator"), Composite))
			{
				return;
			}
			const FString MoveError = CaptureRaise([Composite, TaskB]()
			{
				FSubsystem::MoveSubnode(Composite, TaskB);
			});
			TestTrue(FString::Printf(TEXT("Moving a composite decorator raises nothing: '%s'"), *MoveError), MoveError.IsEmpty());
			TestEqual(TEXT("Old owner lost the composite decorator"), FSubsystem::GetDecoratorGraphNodes(TaskA).Num(), 0);

			// a decorator whose class went missing: no instance, so neither move nor copy may re-bucket it
			UBehaviorTreeGraphNode* Broken = FSubsystem::AddDecorator(TaskA, UBTDecorator_Cooldown::StaticClass());
			if (!TestNotNull(TEXT("Broken decorator"), Broken))
			{
				return;
			}
			Broken->NodeInstance = nullptr;
			ExpectRaise(TEXT("Moving a subnode without an instance"), TEXT("cannot be moved, only removed"), [Broken, TaskB]()
			{
				FSubsystem::MoveSubnode(Broken, TaskB);
			});
			ExpectRaise(TEXT("Copying a subnode without an instance"), TEXT("cannot be copied, only removed"), [Broken, TaskB]()
			{
				FSubsystem::CopySubnode(Broken, TaskB);
			});
			TestEqual(TEXT("The broken decorator stayed on its owner"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ Broken }));
			TestEqual(TEXT("Nothing landed on the target"), FSubsystem::GetDecoratorGraphNodes(TaskB), FNodes({ Composite }));
			TestEqual(TEXT("New owner has the composite decorator"), FSubsystem::GetDecoratorGraphNodes(TaskB), FNodes({ Composite }));
			// raw check: PVS-Studio V522 still fires after TestNotNull guards in this spec
			if (Composite == nullptr)
			{
				AddError(TEXT("Composite decorator is null"));
				return;
			}
			TestTrue(TEXT("Parent updated"), Composite->ParentNode == TaskB);
		});

		It(TEXT("Refuses cross-owner moves the attach rules refuse and moves across graphs, leaving the graph unchanged"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Service = FSubsystem::AddService(Task, UBTService_DefaultFocus::StaticClass());
			UBehaviorTreeGraphNode* OtherDecorator = FSubsystem::AddDecorator(RootComposite, UBTDecorator_TimeLimit::StaticClass());
			UBehaviorTree* OtherTree = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* OtherRoot = FSubsystem::AddRootComposite(OtherTree, UBTComposite_Selector::StaticClass());

			ExpectRaise(TEXT("Onto the root node"), TEXT("root node"), [this, Decorator]()
			{
				FSubsystem::MoveSubnode(Decorator, Root);
			});
			ExpectRaise(TEXT("Onto a decorator"), TEXT("not a composite or task"), [Decorator, OtherDecorator]()
			{
				FSubsystem::MoveSubnode(Decorator, OtherDecorator);
			});
			ExpectRaise(TEXT("Into another graph"), TEXT("different graphs"), [Decorator, OtherRoot]()
			{
				FSubsystem::MoveSubnode(Decorator, OtherRoot);
			});
			ExpectRaise(TEXT("Null new owner"), TEXT("null"), [Decorator]()
			{
				FSubsystem::MoveSubnode(Decorator, nullptr);
			});
			ExpectRaise(TEXT("Detached node as subnode"), TEXT("not a decorator or service attached"), [this, Task]()
			{
				FSubsystem::MoveSubnode(Task, RootComposite);
			});
			ExpectRaise(TEXT("Null subnode for remove"), TEXT("null"), []()
			{
				FSubsystem::RemoveSubnode(nullptr);
			});
			TestEqual(TEXT("Decorator unchanged"), FSubsystem::GetDecoratorGraphNodes(Task), FNodes({ Decorator }));
			TestEqual(TEXT("Root composite unchanged"), FSubsystem::GetDecoratorGraphNodes(RootComposite), FNodes({ OtherDecorator }));
			TestEqual(TEXT("Other tree unchanged"), FSubsystem::GetDecoratorGraphNodes(OtherRoot).Num(), 0);

			FSubsystem::MoveSubnode(Service, RootComposite);
			TestEqual(TEXT("Service moved across owners"), FSubsystem::GetServiceGraphNodes(RootComposite), FNodes({ Service }));
			TestEqual(TEXT("Service left the task"), FSubsystem::GetServiceGraphNodes(Task).Num(), 0);
			TestTrue(TEXT("Compiled composite service"), Tree->RootNode && Tree->RootNode->Services.Num() == 1
				&& Tree->RootNode->Services[0] == FSubsystem::GetNodeInstance(Service));
			FSubsystem::RemoveSubnode(Service);
			TestEqual(TEXT("Service removed"), FSubsystem::GetServiceGraphNodes(RootComposite).Num(), 0);
			TestTrue(TEXT("Compiled service gone"), Tree->RootNode && Tree->RootNode->Services.Num() == 0);
		});

		It(TEXT("Undo reverts a subnode add, move and remove in graph and asset"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* TaskA = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* TaskB = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(TaskA, UBTDecorator_Cooldown::StaticClass());
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			FSubsystem::AddDecorator(TaskA, UBTDecorator_TimeLimit::StaticClass());
			TestTrue(TEXT("Undo add"), GEditor->UndoTransaction());
			TestEqual(TEXT("Add undone"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ Decorator }));
			TestTrue(TEXT("Add undone in asset"), CompiledRootChildren() == 2 && Tree->RootNode->Children[0].Decorators.Num() == 1);

			FSubsystem::MoveSubnode(Decorator, TaskB);
			TestTrue(TEXT("Undo move"), GEditor->UndoTransaction());
			TestEqual(TEXT("Move undone on the old owner"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ Decorator }));
			TestEqual(TEXT("Move undone on the new owner"), FSubsystem::GetDecoratorGraphNodes(TaskB).Num(), 0);
			// raw check: PVS-Studio V522 still fires after TestNotNull guards in this spec
			if (Decorator == nullptr)
			{
				AddError(TEXT("Moved decorator is null"));
				return;
			}
			TestTrue(TEXT("Parent restored"), Decorator->ParentNode == TaskA);
			TestTrue(TEXT("Move undone in asset"), CompiledRootChildren() == 2 && Tree->RootNode->Children[1].Decorators.Num() == 0);

			FSubsystem::RemoveSubnode(Decorator);
			TestTrue(TEXT("Undo remove"), GEditor->UndoTransaction());
			TestEqual(TEXT("Remove undone"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ Decorator }));
			TestTrue(TEXT("Remove undone in asset"), CompiledRootChildren() == 2 && Tree->RootNode->Children[0].Decorators.Num() == 1);

			FSubsystem::MoveSubnode(Decorator, TaskA, 0);
			TestEqual(TEXT("A no-op move leaves ModCounter alone"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore);
		});

		It(TEXT("Keeps injected decorators last and immovable"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());

			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			SetSubtreeRaw(RunNode, Subtree);
			const FNodes Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			if (!TestEqual(TEXT("One injected decorator"), Injected.Num(), 1))
			{
				return;
			}
			TestTrue(TEXT("Marked injected"), Injected[0]->bInjectedNode != 0);

			ExpectRaise(TEXT("Move injected"), TEXT("injected"), [Injected]()
			{
				FSubsystem::MoveSubnode(Injected[0], Injected[0]->ParentNode ? Cast<UBehaviorTreeGraphNode>(Injected[0]->ParentNode) : nullptr, 0);
			});
			ExpectRaise(TEXT("Remove injected"), TEXT("injected"), [Injected]()
			{
				FSubsystem::RemoveSubnode(Injected[0]);
			});

			TestTrue(TEXT("Add still allowed above injected"), FSubsystem::CanAttachSubnode(RunNode, UBTDecorator_Cooldown::StaticClass()).bAllowed);
			UBehaviorTreeGraphNode* Added = FSubsystem::AddDecorator(RunNode, UBTDecorator_Cooldown::StaticClass());
			TestEqual(TEXT("New decorator lands above the injected one"), FSubsystem::GetDecoratorGraphNodes(RunNode)
				, FNodes({ Added, Injected[0] }));
			UBehaviorTreeGraphNode* Clamped = FSubsystem::AddDecorator(RunNode, UBTDecorator_Cooldown::StaticClass(), /*Index*/5);
			TestEqual(TEXT("Index below the injected one is clamped above it"), FSubsystem::GetDecoratorGraphNodes(RunNode)
				, FNodes({ Added, Clamped, Injected[0] }));
			FSubsystem::MoveSubnode(Clamped, RunNode, 99);
			TestEqual(TEXT("Move past the end stays above the injected one"), FSubsystem::GetDecoratorGraphNodes(RunNode)
				, FNodes({ Added, Clamped, Injected[0] }));

			UBehaviorTreeGraphNode* FromElsewhere = FSubsystem::AddDecorator(RootComposite, UBTDecorator_Cooldown::StaticClass());
			FSubsystem::MoveSubnode(FromElsewhere, RunNode);
			TestEqual(TEXT("Move onto an owner with injected decorators lands above them"), FSubsystem::GetDecoratorGraphNodes(RunNode)
				, FNodes({ Added, Clamped, FromElsewhere, Injected[0] }));
		});
	});

	Describe(TEXT("Subtrees"), [this]()
	{
		It(TEXT("SetSubtree injects the subtree's root decorators and RefreshInjectedNodes follows later edits"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());

			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(RunNode, Subtree);
			TestTrue(TEXT("Subtree set on the instance"), FSubsystem::GetSubtree(FSubsystem::GetNodeInstance(RunNode)) == Subtree);
			FNodes Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			if (!TestEqual(TEXT("One injected decorator"), Injected.Num(), 1))
			{
				return;
			}
			TestTrue(TEXT("Marked injected"), Injected[0]->bInjectedNode != 0);
			TestTrue(TEXT("Injecting subtree resolved"), FSubsystem::GetInjectingSubtree(Injected[0]) == Subtree);

			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_Cooldown::StaticClass());
			TestEqual(TEXT("Parent unchanged until refreshed"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);
			FSubsystem::RefreshInjectedNodes(Tree);
			Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			TestEqual(TEXT("Refresh picked up the second root decorator"), Injected.Num(), 2);
			for (const UBehaviorTreeGraphNode* Node : Injected)
			{
				TestTrue(TEXT("Still injected"), Node->bInjectedNode != 0);
			}

			FSubsystem::SetSubtree(RunNode, nullptr);
			TestNull(TEXT("Subtree cleared"), FSubsystem::GetSubtree(FSubsystem::GetNodeInstance(RunNode)));
			TestEqual(TEXT("Injected copies removed"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 0);
		});

		It(TEXT("Undo restores the injected copies and a no-op refresh leaves no undo entry"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(RunNode, Subtree);
			TestEqual(TEXT("Injected"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);
			TestTrue(TEXT("Undo SetSubtree"), GEditor->UndoTransaction());
			TestNull(TEXT("Subtree cleared by undo"), FSubsystem::GetSubtree(FSubsystem::GetNodeInstance(RunNode)));
			TestEqual(TEXT("Injected copies gone by undo"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 0);

			FSubsystem::SetSubtree(RunNode, Subtree);
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_Cooldown::StaticClass());
			FSubsystem::RefreshInjectedNodes(Tree);
			TestEqual(TEXT("Refreshed to two"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 2);
			const int32 ModCounterAfterRefresh = FSubsystem::GetGraph(Tree)->ModCounter;
			FSubsystem::RefreshInjectedNodes(Tree);
			TestEqual(TEXT("A second refresh is a no-op"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterAfterRefresh);
			TestTrue(TEXT("Undo refresh"), GEditor->UndoTransaction());
			TestEqual(TEXT("Back to one injected copy"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);

			FSubsystem::SetSubtree(RunNode, nullptr);
			TestTrue(TEXT("Undo clear"), GEditor->UndoTransaction());
			TestEqual(TEXT("Copies back"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);

			UBehaviorTree* Plain = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* PlainComposite = FSubsystem::AddRootComposite(Plain, UBTComposite_Selector::StaticClass());
			TestNotNull(TEXT("A task under the plain tree's composite"), FSubsystem::AddTask(PlainComposite, UBTTask_Wait::StaticClass()));
			const int32 PlainCounter = FSubsystem::GetGraph(Plain)->ModCounter;
			FSubsystem::RefreshInjectedNodes(Plain);
			TestEqual(TEXT("No subtrees: nothing rebuilt"), FSubsystem::GetGraph(Plain)->ModCounter, PlainCounter);
			TestTrue(TEXT("No undo entry from the no-op"), GEditor->UndoTransaction());
			TestEqual(TEXT("That undo reverted the task add"), FSubsystem::GetChildGraphNodes(PlainComposite).Num(), 0);
			const int32 PlainCounterAfterUndo = FSubsystem::GetGraph(Plain)->ModCounter;
			Plain->GetOutermost()->SetDirtyFlag(false);
			FSubsystem::RefreshInjectedNodes(Plain);
			TestFalse(TEXT("No-op refresh does not dirty"), Plain->GetOutermost()->IsDirty());
			TestEqual(TEXT("No-op refresh does not rebuild"), FSubsystem::GetGraph(Plain)->ModCounter, PlainCounterAfterUndo);
		});

		It(TEXT("SetSubtree with the asset already referenced is a no-op"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(RunNode, Subtree);
			TestEqual(TEXT("Injected"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;
			Tree->GetOutermost()->SetDirtyFlag(false);
			FSubsystem::SetSubtree(RunNode, Subtree);
			TestEqual(TEXT("Same asset leaves ModCounter alone"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore);
			TestFalse(TEXT("Same asset does not dirty"), Tree->GetOutermost()->IsDirty());
			TestEqual(TEXT("Same asset keeps the copies"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);
			// the no-op recorded no transaction, so one undo reverts the real set
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestNull(TEXT("That undo reverted the real set"), FSubsystem::GetSubtree(FSubsystem::GetNodeInstance(RunNode)));

			UBehaviorTreeGraphNode* Clear = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			const int32 ClearCounter = FSubsystem::GetGraph(Tree)->ModCounter;
			FSubsystem::SetSubtree(Clear, nullptr);
			TestEqual(TEXT("Clearing an empty task leaves ModCounter alone"), FSubsystem::GetGraph(Tree)->ModCounter, ClearCounter);
		});

		It(TEXT("SetSubtree refreshes when swapping between subtrees with the same short name"), [this]()
		{
			// the refresh cache keys on the subtree's short name, so two assets named alike in different folders would alias
			UBehaviorTree* First = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(First, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(First, UBTDecorator_TimeLimit::StaticClass());
			UBehaviorTree* Second = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Second, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Second, UBTDecorator_Cooldown::StaticClass());
			FSubsystem::AddRootDecorator(Second, UBTDecorator_Cooldown::StaticClass());
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(RunNode, First);
			TestEqual(TEXT("First injected"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);
			UBehaviorTreeGraphNode_SubtreeTask* SubtreeNode = Cast<UBehaviorTreeGraphNode_SubtreeTask>(RunNode);
			if (!TestNotNull(TEXT("Run node is a subtree task node"), SubtreeNode))
			{
				return;
			}
			// force the alias: the cache already carries Second's name and version, as it would for a same-named asset
			SubtreeNode->SubtreePath = Second->GetName();
			SubtreeNode->SubtreeVersion = FSubsystem::GetGraph(Second)->ModCounter;
			FSubsystem::SetSubtree(RunNode, Second);
			TestEqual(TEXT("Second injected despite the cached name"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 2);
		});

		It(TEXT("RefreshInjectedNodes picks up a BehaviorAsset written directly"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());

			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			UBTNode* Run = FSubsystem::GetNodeInstance(RunNode);
			FObjectProperty* Property = Run ? FindFProperty<FObjectProperty>(Run->GetClass(), TEXT("BehaviorAsset")) : nullptr;
			if (!TestNotNull(TEXT("BehaviorAsset property"), Property))
			{
				return;
			}
			Property->SetObjectPropertyValue_InContainer(Run, Subtree);
			TestEqual(TEXT("Raw write injects nothing by itself"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 0);

			FSubsystem::RefreshInjectedNodes(Tree);
			TestEqual(TEXT("Refresh injects the root decorator"), FSubsystem::GetDecoratorGraphNodes(RunNode).Num(), 1);
		});

		It(TEXT("Raises for a non-RunBehavior node, a non-injected node, nulls and a read-only tree"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());

			ExpectRaise(TEXT("SetSubtree on a task"), TEXT("not a Run Behavior task"), [this, Task]()
			{
				FSubsystem::SetSubtree(Task, Tree);
			});
			ExpectRaise(TEXT("SetSubtree null node"), TEXT("null"), [this]()
			{
				FSubsystem::SetSubtree(nullptr, Tree);
			});
			ExpectRaise(TEXT("GetInjectingSubtree on an own decorator"), TEXT("not injected"), [Decorator]()
			{
				FSubsystem::GetInjectingSubtree(Decorator);
			});
			ExpectRaise(TEXT("GetInjectingSubtree null"), TEXT("null"), []()
			{
				FSubsystem::GetInjectingSubtree(nullptr);
			});
			ExpectRaise(TEXT("RefreshInjectedNodes null"), TEXT("null"), []()
			{
				FSubsystem::RefreshInjectedNodes(nullptr);
			});

			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("SetSubtree read-only"), TEXT("read-only"), [this, RunNode]()
			{
				FSubsystem::SetSubtree(RunNode, Tree);
			});
			TestNull(TEXT("Subtree unchanged"), FSubsystem::GetSubtree(FSubsystem::GetNodeInstance(RunNode)));
			ExpectRaise(TEXT("RefreshInjectedNodes read-only"), TEXT("read-only"), [this]()
			{
				FSubsystem::RefreshInjectedNodes(Tree);
			});
		});
	});

	Describe(TEXT("Copy"), [this]()
	{
		It(TEXT("Copies a branch with settings, subnodes and composite decorator logic within a tree and into another"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Branch = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Leaf = FSubsystem::AddTask(Branch, UBTTask_Wait::StaticClass());
			UBTTask_Wait* LeafWait = Cast<UBTTask_Wait>(FSubsystem::GetNodeInstance(Leaf));
			if (!TestNotNull(TEXT("Leaf wait"), LeafWait))
			{
				return;
			}
			LeafWait->WaitTime = FValueOrBBKey_Float(3.5f);
			FSubsystem::AddDecorator(Branch, UBTDecorator_Cooldown::StaticClass());
			FSubsystem::AddService(Leaf, UBTService_DefaultFocus::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Leaf);
			const TArray<UBehaviorTreeDecoratorGraphNode*> CompositeNodes = FSubsystem::GetCompositeDecoratorGraphNodes(Composite);
			if (!TestTrue(TEXT("The composite decorator has its output node"), CompositeNodes.Num() > 0))
			{
				return;
			}
			UBehaviorTreeDecoratorGraphNode* Output = CompositeNodes[0];
			UBehaviorTreeDecoratorGraphNode* Not = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Not);
			FSubsystem::ConnectCompositeDecoratorNodes(
				FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass()), Not);
			FSubsystem::ConnectCompositeDecoratorNodes(Not, Output);
			UBehaviorTreeGraphNode* Other = FSubsystem::AddComposite(RootComposite, UBTComposite_Selector::StaticClass());
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			const FNodes Copies = FSubsystem::CopyNodes({ Branch }, Other);
			if (!TestEqual(TEXT("One copy"), Copies.Num(), 1))
			{
				return;
			}
			UBehaviorTreeGraphNode* BranchCopy = Copies[0];
			TestTrue(TEXT("Copy is distinct"), BranchCopy != Branch);
			TestEqual(TEXT("Copy hangs under Other"), FSubsystem::GetChildGraphNodes(Other), FNodes({ BranchCopy }));
			TestEqual(TEXT("Source untouched"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Branch, Other }));
			TestEqual(TEXT("Branch and leaf copied"), Tree->BTGraph->Nodes.Num(), NodeCount + 2);
			const FNodes CopiedChildren = FSubsystem::GetChildGraphNodes(BranchCopy);
			if (!TestEqual(TEXT("Leaf copied"), CopiedChildren.Num(), 1))
			{
				return;
			}
			const UBTTask_Wait* LeafCopy = Cast<UBTTask_Wait>(FSubsystem::GetNodeInstance(CopiedChildren[0]));
			TestTrue(TEXT("Settings copied"), LeafCopy && LeafCopy != LeafWait
				&& LeafCopy->WaitTime.GetValue(static_cast<const UBlackboardComponent*>(nullptr)) == 3.5f);
			TestEqual(TEXT("Decorator copied"), FSubsystem::GetDecoratorGraphNodes(BranchCopy).Num(), 1);
			TestEqual(TEXT("Service copied"), FSubsystem::GetServiceGraphNodes(CopiedChildren[0]).Num(), 1);
			const FNodes LeafDecorators = FSubsystem::GetDecoratorGraphNodes(CopiedChildren[0]);
			if (TestEqual(TEXT("Composite decorator copied"), LeafDecorators.Num(), 1))
			{
				const FBehaviorTreeCompositeDecoratorLogic Logic = FSubsystem::GetCompositeDecoratorLogic(LeafDecorators[0]);
				TestTrue(TEXT("Logic copied"), Logic.Operations.Num() == 2 && Logic.Decorators.Num() == 1
					&& Logic.Decorators[0] != Cast<UBTDecorator>(FSubsystem::GetCompositeDecoratorLogic(Composite).Decorators[0]));
			}
			TestEqual(TEXT("Compiled"), CompiledRootChildren(), 2);

			UBehaviorTree* OtherTree = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* OtherRoot = FSubsystem::AddRootComposite(OtherTree, UBTComposite_Selector::StaticClass());
			// right to left on purpose: the copies and the link order must follow Nodes, not the sources' X positions
			const FNodes Abroad = FSubsystem::CopyNodes({ Other, Branch }, OtherRoot);
			TestEqual(TEXT("Two copies into another tree"), Abroad.Num(), 2);
			TestEqual(TEXT("Both hang under the other root composite in the order of Nodes"), FSubsystem::GetChildGraphNodes(OtherRoot), Abroad);
			TestTrue(TEXT("The first copy is the copy of Other, a selector"), Abroad.Num() == 2
				&& FSubsystem::GetNodeInstance(Abroad[0])->IsA<UBTComposite_Selector>()
				&& FSubsystem::GetNodeInstance(Abroad[1])->IsA<UBTComposite_Sequence>());
			TestTrue(TEXT("Instances belong to the other tree"), Abroad.Num() == 2
				&& FSubsystem::GetNodeInstance(Abroad[0])->GetTypedOuter<UBehaviorTree>() == OtherTree);
			TestEqual(TEXT("Other tree compiled"), OtherTree->RootNode ? OtherTree->RootNode->GetChildrenNum() : -1, 2);
		});

		It(TEXT("Refuses mixed parents, a refusing target, the root, subnodes and a read-only target before any change"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Branch = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Leaf = FSubsystem::AddTask(Branch, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Parallel = FSubsystem::AddComposite(RootComposite, UBTComposite_SimpleParallel::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			const int32 NodeCount = Tree->BTGraph->Nodes.Num();

			ExpectRaise(TEXT("Mixed parents"), TEXT("share one parent"), [Branch, Leaf, this]()
			{
				FSubsystem::CopyNodes({ Branch, Leaf }, RootComposite);
			});
			ExpectRaise(TEXT("Composite into the main slot"), TEXT("Only task nodes"), [Branch, Parallel]()
			{
				FSubsystem::CopyNodes({ Branch }, Parallel, -1, 0);
			});
			ExpectRaise(TEXT("Two nodes into a single slot"), TEXT("takes one link"), [Branch, Task, Parallel]()
			{
				FSubsystem::CopyNodes({ Task, Branch }, Parallel, -1, 1);
			});
			ExpectRaise(TEXT("Under a task"), TEXT("no output pins"), [Branch, Task]()
			{
				FSubsystem::CopyNodes({ Branch }, Task);
			});
			ExpectRaise(TEXT("The root node"), TEXT("root node"), [this, Branch]()
			{
				FSubsystem::CopyNodes({ Root }, Branch);
			});
			ExpectRaise(TEXT("A subnode in CopyNodes"), TEXT("not a composite or task"), [Decorator, Branch]()
			{
				FSubsystem::CopyNodes({ Decorator }, Branch);
			});
			ExpectRaise(TEXT("Empty list"), TEXT("empty"), [this]()
			{
				FSubsystem::CopyNodes({}, RootComposite);
			});
			ExpectRaise(TEXT("Null target"), TEXT("null"), [Branch]()
			{
				FSubsystem::CopyNodes({ Branch }, nullptr);
			});
			ExpectRaise(TEXT("Null element"), TEXT("null"), [Branch, this]()
			{
				FSubsystem::CopyNodes({ Branch, nullptr }, RootComposite);
			});
			ExpectRaise(TEXT("Listed twice"), TEXT("listed twice"), [Branch, this]()
			{
				FSubsystem::CopyNodes({ Branch, Branch }, RootComposite);
			});
			ExpectRaise(TEXT("Output pin out of range"), TEXT("output pin"), [Branch, this]()
			{
				FSubsystem::CopyNodes({ Branch }, RootComposite, -1, 5);
			});
			UBehaviorTree* Elsewhere = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* ElsewhereRoot = FSubsystem::AddRootComposite(Elsewhere, UBTComposite_Selector::StaticClass());
			UBehaviorTreeGraphNode* ElsewhereTask = FSubsystem::AddTask(ElsewhereRoot, UBTTask_Wait::StaticClass());
			ExpectRaise(TEXT("Nodes from two graphs"), TEXT("different graphs"), [Branch, ElsewhereTask, this]()
			{
				FSubsystem::CopyNodes({ Branch, ElsewhereTask }, RootComposite);
			});
			ExpectRaise(TEXT("Stale source handle"), TEXT("stale"), [ElsewhereTask, this]()
			{
				FSubsystem::RemoveGraphNode(ElsewhereTask);
				FSubsystem::CopyNodes({ ElsewhereTask }, RootComposite);
			});
			ExpectRaise(TEXT("CopySubnode onto the root node"), TEXT("root node"), [this, Decorator]()
			{
				FSubsystem::CopySubnode(Decorator, Root);
			});
			ExpectRaise(TEXT("CopySubnode of a non-subnode"), TEXT("not a decorator or service attached"), [Task, Branch]()
			{
				FSubsystem::CopySubnode(Task, Branch);
			});
			TestEqual(TEXT("Graph unchanged"), Tree->BTGraph->Nodes.Num(), NodeCount);
			TestEqual(TEXT("Children unchanged"), FSubsystem::GetChildGraphNodes(RootComposite), FNodes({ Branch, Task, Parallel }));

			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("CopyNodes read-only"), TEXT("read-only"), [Branch, this]()
			{
				FSubsystem::CopyNodes({ Branch }, RootComposite);
			});
			ExpectRaise(TEXT("CopySubnode read-only"), TEXT("read-only"), [Decorator, Branch]()
			{
				FSubsystem::CopySubnode(Decorator, Branch);
			});
			TestEqual(TEXT("Graph still unchanged"), Tree->BTGraph->Nodes.Num(), NodeCount);
		});

		It(TEXT("Copies a decorator and a service to another owner keeping their settings, in the same or another tree"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* TaskA = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* TaskB = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(TaskA, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Service = FSubsystem::AddService(TaskA, UBTService_DefaultFocus::StaticClass());
			UBTDecorator_Cooldown* Cooldown = Cast<UBTDecorator_Cooldown>(FSubsystem::GetNodeInstance(Decorator));
			if (!TestNotNull(TEXT("Cooldown"), Cooldown))
			{
				return;
			}
			Cooldown->CoolDownTime = FValueOrBBKey_Float(7.0f);
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			UBehaviorTreeGraphNode* DecoratorCopy = FSubsystem::CopySubnode(Decorator, TaskB);
			UBehaviorTreeGraphNode* ServiceCopy = FSubsystem::CopySubnode(Service, TaskB);
			TestEqual(TEXT("Source keeps its subnodes"), FSubsystem::GetDecoratorGraphNodes(TaskA), FNodes({ Decorator }));
			TestEqual(TEXT("Decorator copied"), FSubsystem::GetDecoratorGraphNodes(TaskB), FNodes({ DecoratorCopy }));
			TestEqual(TEXT("Service copied"), FSubsystem::GetServiceGraphNodes(TaskB), FNodes({ ServiceCopy }));
			const UBTDecorator_Cooldown* CooldownCopy = Cast<UBTDecorator_Cooldown>(FSubsystem::GetNodeInstance(DecoratorCopy));
			TestTrue(TEXT("Settings copied to a new instance"), CooldownCopy && CooldownCopy != Cooldown
				&& CooldownCopy->CoolDownTime.GetValue(static_cast<const UBlackboardComponent*>(nullptr)) == 7.0f);
			TestTrue(TEXT("Subnode copies bump ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);
			if (TestEqual(TEXT("Compiled"), CompiledRootChildren(), 2))
			{
				TestEqual(TEXT("Compiled decorator on B"), Tree->RootNode->Children[1].Decorators.Num(), 1);
			}

			FSubsystem::CopySubnode(Decorator, RootComposite, 0);
			TestEqual(TEXT("Now a root decorator"), FSubsystem::GetRootDecoratorGraphNodes(Tree).Num(), 1);

			UBehaviorTree* OtherTree = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* OtherRoot = FSubsystem::AddRootComposite(OtherTree, UBTComposite_Selector::StaticClass());
			UBehaviorTreeGraphNode* Abroad = FSubsystem::CopySubnode(Decorator, OtherRoot);
			TestEqual(TEXT("Copied into another tree"), FSubsystem::GetDecoratorGraphNodes(OtherRoot), FNodes({ Abroad }));
			TestTrue(TEXT("Instance belongs to the other tree"), Abroad
				&& FSubsystem::GetNodeInstance(Abroad)->GetTypedOuter<UBehaviorTree>() == OtherTree);

			// a tree's root composite copies with its root decorators as plain decorators on the copy
			UBehaviorTreeGraphNode* OtherTask = FSubsystem::AddTask(OtherRoot, UBTTask_Wait::StaticClass());
			const TArray<UBehaviorTreeGraphNode*> RootCopies = FSubsystem::CopyNodes({ RootComposite }, OtherRoot);
			if (TestEqual(TEXT("Root composite copied into the other tree"), RootCopies.Num(), 1))
			{
				TestEqual(TEXT("Copy carries the root decorator"), FSubsystem::GetDecoratorGraphNodes(RootCopies[0]).Num(), 1);
				TestEqual(TEXT("Copy carries the children"), FSubsystem::GetChildGraphNodes(RootCopies[0]).Num(), 2);
				TestEqual(TEXT("Linked after the existing child"), FSubsystem::GetChildGraphNodes(OtherRoot), FNodes({ OtherTask, RootCopies[0] }));
			}

			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_TimeLimit::StaticClass());
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(RunNode, Subtree);
			const FNodes Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			if (TestEqual(TEXT("Injected copy present"), Injected.Num(), 1))
			{
				ExpectRaise(TEXT("Injected decorator cannot be copied"), TEXT("injected"), [Injected, TaskB]()
				{
					FSubsystem::CopySubnode(Injected[0], TaskB);
				});
			}
		});
	});

	Describe(TEXT("Composite decorators"), [this]()
	{
		using FInnerNodes = TArray<UBehaviorTreeDecoratorGraphNode*>;

		It(TEXT("Builds (A AND NOT B), reads it back and compiles it"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Task);
			if (!TestNotNull(TEXT("Composite decorator added"), Composite))
			{
				return;
			}
			TestEqual(TEXT("Attached as a decorator"), FSubsystem::GetDecoratorGraphNodes(Task), FNodes({ Composite }));
			FInnerNodes Inner = FSubsystem::GetCompositeDecoratorGraphNodes(Composite);
			if (!TestEqual(TEXT("Only the output node at first"), Inner.Num(), 1))
			{
				return;
			}
			UBehaviorTreeDecoratorGraphNode* Output = Inner[0];
			TestEqual(TEXT("Empty logic compiles to nothing"), FSubsystem::GetCompositeDecoratorLogic(Composite).Decorators.Num(), 0);

			UBehaviorTreeDecoratorGraphNode* A = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Blackboard::StaticClass());
			UBehaviorTreeDecoratorGraphNode* B = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeDecoratorGraphNode* And = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::And);
			UBehaviorTreeDecoratorGraphNode* Not = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Not);
			TestTrue(TEXT("A condition node hands out its decorator")
				, A && Cast<UBTDecorator_Blackboard>(FSubsystem::GetCompositeDecoratorCondition(A)));
			ExpectRaise(TEXT("An operation tests nothing"), TEXT("not a condition node"), [And]()
			{
				FSubsystem::GetCompositeDecoratorCondition(And);
			});
			ExpectRaise(TEXT("Null condition"), TEXT("null"), []()
			{
				FSubsystem::GetCompositeDecoratorCondition(nullptr);
			});
			if (!TestNotNull(TEXT("A"), A) || !TestNotNull(TEXT("B"), B) || !TestNotNull(TEXT("And"), And) || !TestNotNull(TEXT("Not"), Not))
			{
				return;
			}
			TestEqual(TEXT("Five logic nodes, output first"), FSubsystem::GetCompositeDecoratorGraphNodes(Composite)
				, FInnerNodes({ Output, A, B, And, Not }));
			TestTrue(TEXT("A condition's instance is reachable before it is wired"), Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(A)
				&& Cast<UBTDecorator_Blackboard>(Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(A)->NodeInstance) != nullptr);
			TestEqual(TEXT("Unconnected nodes compile to nothing"), FSubsystem::GetCompositeDecoratorLogic(Composite).Operations.Num(), 0);

			FSubsystem::ConnectCompositeDecoratorNodes(A, And);
			FSubsystem::ConnectCompositeDecoratorNodes(B, Not);
			FSubsystem::ConnectCompositeDecoratorNodes(Not, And);
			FSubsystem::ConnectCompositeDecoratorNodes(And, Output);

			const FBehaviorTreeCompositeDecoratorLogic Logic = FSubsystem::GetCompositeDecoratorLogic(Composite);
			const UBTDecorator* AInstance = Cast<UBTDecorator>(Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(A)->NodeInstance);
			const UBTDecorator* BInstance = Cast<UBTDecorator>(Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(B)->NodeInstance);
			TestTrue(TEXT("Decorators in prefix order"), Logic.Decorators.Num() == 2
				&& Logic.Decorators[0] == AInstance && Logic.Decorators[1] == BInstance);
			if (TestEqual(TEXT("Four operations"), Logic.Operations.Num(), 4))
			{
				TestTrue(TEXT("And of 2"), Logic.Operations[0].Operation == EBehaviorTreeDecoratorLogicOperation::And
					&& Logic.Operations[0].Number == 2);
				TestTrue(TEXT("Test A"), Logic.Operations[1].Operation == EBehaviorTreeDecoratorLogicOperation::Test
					&& Logic.Operations[1].Number == 0);
				TestTrue(TEXT("Not of 1"), Logic.Operations[2].Operation == EBehaviorTreeDecoratorLogicOperation::Not
					&& Logic.Operations[2].Number == 1);
				TestTrue(TEXT("Test B"), Logic.Operations[3].Operation == EBehaviorTreeDecoratorLogicOperation::Test
					&& Logic.Operations[3].Number == 1);
			}
			TestFalse(TEXT("Description built"), Logic.Description.IsEmpty());

			if (TestEqual(TEXT("Compiled child"), CompiledRootChildren(), 1))
			{
				const FBTCompositeChild& Child = Tree->RootNode->Children[0];
				TestEqual(TEXT("Compiled decorators"), Child.Decorators.Num(), 2);
				TestEqual(TEXT("Compiled operations"), Child.DecoratorOps.Num(), 4);
				TestTrue(TEXT("Compiled instances match"), Child.Decorators.Num() == 2
					&& Child.Decorators[0] == AInstance && Child.Decorators[1] == BInstance);
			}

			FSubsystem::DisconnectCompositeDecoratorNodes(Not, And);
			TestEqual(TEXT("Disconnected branch drops out"), FSubsystem::GetCompositeDecoratorLogic(Composite).Decorators.Num(), 1);
			const int32 AndInputs = And->Pins.FilterByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Input; }).Num();
			TestEqual(TEXT("And keeps both inputs"), AndInputs, 2);
			ExpectRaise(TEXT("Disconnect what is not linked"), TEXT("does not feed"), [Not, And]()
			{
				FSubsystem::DisconnectCompositeDecoratorNodes(Not, And);
			});
			FSubsystem::ConnectCompositeDecoratorNodes(Not, And);
			TestEqual(TEXT("Reconnected into the free input"), FSubsystem::GetCompositeDecoratorLogic(Composite).Decorators.Num(), 2);

			FSubsystem::RemoveCompositeDecoratorNode(Not);
			TestEqual(TEXT("Node removed"), FSubsystem::GetCompositeDecoratorGraphNodes(Composite), FInnerNodes({ Output, A, B, And }));
			TestEqual(TEXT("B dropped out of the compiled logic"), FSubsystem::GetCompositeDecoratorLogic(Composite).Decorators.Num(), 1);
			ExpectRaise(TEXT("Stale inner handle as source"), TEXT("stale"), [Not, And]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(Not, And);
			});
			ExpectRaise(TEXT("Stale inner handle removed again"), TEXT("stale"), [Not]()
			{
				FSubsystem::RemoveCompositeDecoratorNode(Not);
			});
			FSubsystem::RemoveCompositeDecoratorNode(B);
			ExpectRaise(TEXT("Stale condition handle"), TEXT("stale"), [B]()
			{
				FSubsystem::GetCompositeDecoratorCondition(B);
			});
			TestEqual(TEXT("Stale handle changed nothing"), FSubsystem::GetCompositeDecoratorLogic(Composite).Decorators.Num(), 1);
			FSubsystem::RemoveSubnode(Composite);
			ExpectRaise(TEXT("Inner node of a removed composite"), TEXT("stale"), [A, And]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(A, And);
			});
		});

		It(TEXT("Grows And inputs, and refuses bad links, the output node's removal, wrong nodes and a read-only tree"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(RootComposite);
			UBehaviorTreeGraphNode* Plain = FSubsystem::AddDecorator(RootComposite, UBTDecorator_Cooldown::StaticClass());
			const TArray<UBehaviorTreeDecoratorGraphNode*> CompositeNodes = FSubsystem::GetCompositeDecoratorGraphNodes(Composite);
			if (!TestTrue(TEXT("The composite decorator has its output node"), CompositeNodes.Num() > 0))
			{
				return;
			}
			UBehaviorTreeDecoratorGraphNode* Output = CompositeNodes[0];
			UBehaviorTreeDecoratorGraphNode* And = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::And);
			UBehaviorTreeDecoratorGraphNode* A = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeDecoratorGraphNode* B = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeDecoratorGraphNode* C = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			if (!TestNotNull(TEXT("And"), And) || !TestNotNull(TEXT("C"), C))
			{
				return;
			}
			FSubsystem::ConnectCompositeDecoratorNodes(A, And);
			FSubsystem::ConnectCompositeDecoratorNodes(B, And);
			FSubsystem::ConnectCompositeDecoratorNodes(C, And);
			FSubsystem::ConnectCompositeDecoratorNodes(And, Output);
			const FBehaviorTreeCompositeDecoratorLogic Logic = FSubsystem::GetCompositeDecoratorLogic(Composite);
			TestTrue(TEXT("And grew to three inputs"), Logic.Operations.Num() == 4 && Logic.Operations[0].Number == 3);

			ExpectRaise(TEXT("Second output link"), TEXT("already feeds"), [A, Output]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(A, Output);
			});
			ExpectRaise(TEXT("Self link on a free input"), TEXT("same node"), [Composite]()
			{
				UBehaviorTreeDecoratorGraphNode* Or = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Or);
				FSubsystem::ConnectCompositeDecoratorNodes(Or, Or);
			});
			ExpectRaise(TEXT("Self link on a full operation"), TEXT("to itself"), [Composite]()
			{
				UBehaviorTreeDecoratorGraphNode* Or = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Or);
				UBehaviorTreeDecoratorGraphNode* D = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
				UBehaviorTreeDecoratorGraphNode* E = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
				FSubsystem::ConnectCompositeDecoratorNodes(D, Or);
				FSubsystem::ConnectCompositeDecoratorNodes(E, Or);
				FSubsystem::ConnectCompositeDecoratorNodes(Or, Or);
			});
			ExpectRaise(TEXT("Into a condition"), TEXT("takes no inputs"), [Composite, A]()
			{
				UBehaviorTreeDecoratorGraphNode* Or = FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Or);
				FSubsystem::ConnectCompositeDecoratorNodes(Or, A);
			});
			ExpectRaise(TEXT("From the output node"), TEXT("has no output"), [Output, And]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(Output, And);
			});
			ExpectRaise(TEXT("Explicit linked input"), TEXT("already linked"), [Composite, And]()
			{
				UBehaviorTreeDecoratorGraphNode* D = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
				FSubsystem::ConnectCompositeDecoratorNodes(D, And, 0);
			});
			ExpectRaise(TEXT("Input out of range"), TEXT("has no input"), [Composite, And]()
			{
				UBehaviorTreeDecoratorGraphNode* D = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
				FSubsystem::ConnectCompositeDecoratorNodes(D, And, 7);
			});
			ExpectRaise(TEXT("Not does not grow"), TEXT("only And and Or grow"), [Composite]()
			{
				UBehaviorTreeDecoratorGraphNode* Not
					= FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Not);
				UBehaviorTreeDecoratorGraphNode* D = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
				UBehaviorTreeDecoratorGraphNode* E = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
				FSubsystem::ConnectCompositeDecoratorNodes(D, Not);
				FSubsystem::ConnectCompositeDecoratorNodes(E, Not);
			});
			ExpectRaise(TEXT("Removing the output node"), TEXT("output node"), [Output]()
			{
				FSubsystem::RemoveCompositeDecoratorNode(Output);
			});
			ExpectRaise(TEXT("Test is not an operation"), TEXT("And, Or or Not"), [Composite]()
			{
				FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Test);
			});
			ExpectRaise(TEXT("Abstract condition class"), TEXT("placeable"), [Composite]()
			{
				FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator::StaticClass());
			});
			ExpectRaise(TEXT("Plain decorator is not composite"), TEXT("not a composite decorator"), [Plain]()
			{
				FSubsystem::AddCompositeDecoratorOperation(Plain, EBehaviorTreeDecoratorLogicOperation::And);
			});
			ExpectRaise(TEXT("Null composite"), TEXT("null"), []()
			{
				FSubsystem::GetCompositeDecoratorLogic(nullptr);
			});
			ExpectRaise(TEXT("Null inner node"), TEXT("null"), []()
			{
				FSubsystem::RemoveCompositeDecoratorNode(nullptr);
			});
			ExpectRaise(TEXT("Null target"), TEXT("To is null"), [A]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(A, nullptr);
			});
			UBehaviorTreeDecoratorGraphNode* Loose = NewObject<UBehaviorTreeDecoratorGraphNode_Logic>(Tree->BTGraph);
			ExpectRaise(TEXT("Node outside a logic graph"), TEXT("not inside a composite decorator"), [Loose, And]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(Loose, And);
			});
			ExpectRaise(TEXT("Composite decorator on the root node"), TEXT("root node"), [this]()
			{
				FSubsystem::AddCompositeDecorator(Root);
			});
			UBehaviorTreeGraphNode* OtherComposite = FSubsystem::AddCompositeDecorator(RootComposite);
			const TArray<UBehaviorTreeDecoratorGraphNode*> OtherCompositeNodes = FSubsystem::GetCompositeDecoratorGraphNodes(OtherComposite);
			if (!TestTrue(TEXT("The composite decorator has its output node"), OtherCompositeNodes.Num() > 0))
			{
				return;
			}
			UBehaviorTreeDecoratorGraphNode* OtherOutput = OtherCompositeNodes[0];
			ExpectRaise(TEXT("Across composite decorators"), TEXT("different composite decorators"), [A, OtherOutput]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(A, OtherOutput);
			});
			TestEqual(TEXT("Logic unchanged by the refusals"), FSubsystem::GetCompositeDecoratorLogic(Composite).Operations.Num(), 4);

			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("AddCompositeDecorator read-only"), TEXT("read-only"), [this]()
			{
				FSubsystem::AddCompositeDecorator(RootComposite);
			});
			ExpectRaise(TEXT("AddCondition read-only"), TEXT("read-only"), [Composite]()
			{
				FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("AddOperation read-only"), TEXT("read-only"), [Composite]()
			{
				FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::Or);
			});
			ExpectRaise(TEXT("Connect read-only"), TEXT("read-only"), [C, And]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(C, And);
			});
			ExpectRaise(TEXT("Remove read-only"), TEXT("read-only"), [C]()
			{
				FSubsystem::RemoveCompositeDecoratorNode(C);
			});
			ExpectRaise(TEXT("Disconnect read-only"), TEXT("read-only"), [And, Output]()
			{
				FSubsystem::DisconnectCompositeDecoratorNodes(And, Output);
			});
		});

		It(TEXT("Refuses to edit an injected composite decorator"), [this]()
		{
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			UBehaviorTreeGraphNode* SubtreeRoot = FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Source = FSubsystem::AddCompositeDecorator(SubtreeRoot);
			UBehaviorTreeDecoratorGraphNode* Condition = FSubsystem::AddCompositeDecoratorCondition(Source, UBTDecorator_Cooldown::StaticClass());
			const TArray<UBehaviorTreeDecoratorGraphNode*> SourceNodes = FSubsystem::GetCompositeDecoratorGraphNodes(Source);
			if (!TestTrue(TEXT("The composite decorator has its output node"), SourceNodes.Num() > 0))
			{
				return;
			}
			FSubsystem::ConnectCompositeDecoratorNodes(Condition, SourceNodes[0]);
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(RunNode, Subtree);
			const FNodes Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			if (!TestEqual(TEXT("One injected composite decorator"), Injected.Num(), 1)
				|| !TestTrue(TEXT("Marked injected"), Injected[0]->bInjectedNode != 0))
			{
				return;
			}
			UBehaviorTreeGraphNode* Copy = Injected[0];
			const FInnerNodes CopyNodes = FSubsystem::GetCompositeDecoratorGraphNodes(Copy);
			TestEqual(TEXT("Injected logic readable"), FSubsystem::GetCompositeDecoratorLogic(Copy).Decorators.Num(), 1);
			if (!TestEqual(TEXT("Injected inner nodes readable"), CopyNodes.Num(), 2))
			{
				return;
			}
			ExpectRaise(TEXT("Add condition to injected"), TEXT("injected"), [Copy]()
			{
				FSubsystem::AddCompositeDecoratorCondition(Copy, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("Add operation to injected"), TEXT("injected"), [Copy]()
			{
				FSubsystem::AddCompositeDecoratorOperation(Copy, EBehaviorTreeDecoratorLogicOperation::And);
			});
			ExpectRaise(TEXT("Connect inside injected"), TEXT("injected"), [CopyNodes]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(CopyNodes[1], CopyNodes[0]);
			});
			ExpectRaise(TEXT("Remove inside injected"), TEXT("injected"), [CopyNodes]()
			{
				FSubsystem::RemoveCompositeDecoratorNode(CopyNodes[1]);
			});
			ExpectRaise(TEXT("Disconnect inside injected"), TEXT("injected"), [CopyNodes]()
			{
				FSubsystem::DisconnectCompositeDecoratorNodes(CopyNodes[1], CopyNodes[0]);
			});
			TestEqual(TEXT("Injected logic untouched"), FSubsystem::GetCompositeDecoratorGraphNodes(Copy).Num(), 2);
		});

		It(TEXT("Marks the logic struct fields read-only"), [this]()
		{
			TestNotEqual(TEXT("The logic entry struct and the operation enum get distinct Python names")
				, FBehaviorTreeDecoratorLogicEntry::StaticStruct()->GetName()
				, StaticEnum<EBehaviorTreeDecoratorLogicOperation>()->GetName().RightChop(1));
			for (const TCHAR* PropertyName : { TEXT("Operation"), TEXT("Number") })
			{
				const FProperty* Property = FBehaviorTreeDecoratorLogicEntry::StaticStruct()->FindPropertyByName(PropertyName);
				TestTrue(FString::Printf(TEXT("%s is PythonReadOnly"), PropertyName), Property && Property->HasMetaData(TEXT("PythonReadOnly")));
			}
			const UScriptStruct* Logic = FBehaviorTreeCompositeDecoratorLogic::StaticStruct();
			for (const TCHAR* PropertyName : { TEXT("Decorators"), TEXT("Operations"), TEXT("Description") })
			{
				const FProperty* Property = Logic->FindPropertyByName(PropertyName);
				TestTrue(FString::Printf(TEXT("%s is PythonReadOnly"), PropertyName), Property && Property->HasMetaData(TEXT("PythonReadOnly")));
			}
		});
	});

	Describe(TEXT("Abort modes"), [this]()
	{
		using FModes = TArray<TEnumAsByte<EBTFlowAbortMode::Type>>;

		It(TEXT("Sets the mode of a composite decorator's condition, wired or not, and the composite's description follows"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Task);
			UBehaviorTreeDecoratorGraphNode* Condition =
				FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Blackboard::StaticClass());
			UBTDecorator* Instance =
				Condition ? Cast<UBTDecorator>(Cast<UBehaviorTreeDecoratorGraphNode_Decorator>(Condition)->NodeInstance) : nullptr;
			if (!TestNotNull(TEXT("Composite"), Composite) || !TestNotNull(TEXT("Condition instance"), Instance))
			{
				return;
			}
			TestEqual(TEXT("An unwired condition resolves to its composite"), FSubsystem::GetGraphNode(Instance), Composite);
			FSubsystem::SetFlowAbortMode(Instance, EBTFlowAbortMode::Self);
			TestEqual(TEXT("Mode set before wiring"), Instance->GetFlowAbortMode(), EBTFlowAbortMode::Self);

			const TArray<UBehaviorTreeDecoratorGraphNode*> CompositeNodes = FSubsystem::GetCompositeDecoratorGraphNodes(Composite);
			if (!TestTrue(TEXT("The composite decorator has its output node"), CompositeNodes.Num() > 0))
			{
				return;
			}
			UBehaviorTreeDecoratorGraphNode* Output = CompositeNodes[0];
			FSubsystem::ConnectCompositeDecoratorNodes(Condition, Output);
			UBehaviorTreeGraphNode_CompositeDecorator* CompositeNode = Cast<UBehaviorTreeGraphNode_CompositeDecorator>(Composite);
			TestTrue(TEXT("Wired: description shows the abort")
				, FSubsystem::GetCompositeDecoratorLogic(Composite).Description.Contains(TEXT("aborts self")));
			TestTrue(TEXT("Wired: the composite can abort flow"), CompositeNode && CompositeNode->bCanAbortFlow);

			FSubsystem::SetFlowAbortMode(Instance, EBTFlowAbortMode::None);
			TestFalse(TEXT("Cleared: description drops the abort")
				, FSubsystem::GetCompositeDecoratorLogic(Composite).Description.Contains(TEXT("aborts")));
			TestTrue(TEXT("Cleared: the composite cannot abort flow"), CompositeNode && !CompositeNode->bCanAbortFlow);
			FSubsystem::SetFlowAbortMode(Instance, EBTFlowAbortMode::LowerPriority);
			TestTrue(TEXT("Set again: description shows the new abort")
				, FSubsystem::GetCompositeDecoratorLogic(Composite).Description.Contains(TEXT("aborts lower priority")));
			TestTrue(TEXT("Set again: the composite can abort flow"), CompositeNode && CompositeNode->bCanAbortFlow);
		});

		It(TEXT("Lists the modes the parent composite permits and sets a valid one that survives a rebuild"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Sequence = FSubsystem::AddComposite(RootComposite, UBTComposite_Sequence::StaticClass());
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(Sequence, UBTTask_Wait::StaticClass());
			UBTDecorator* UnderSequence = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(
				FSubsystem::AddDecorator(Task, UBTDecorator_Blackboard::StaticClass())));
			UBTDecorator* UnderSelector = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(
				FSubsystem::AddDecorator(Sequence, UBTDecorator_Blackboard::StaticClass())));
			if (!TestNotNull(TEXT("Decorator under the sequence"), UnderSequence)
				|| !TestNotNull(TEXT("Decorator under the selector"), UnderSelector))
			{
				return;
			}
			TestEqual(TEXT("A sequence cannot abort lower priority"), FSubsystem::GetValidFlowAbortModes(UnderSequence)
				, FModes({ EBTFlowAbortMode::None, EBTFlowAbortMode::Self }));
			TestEqual(TEXT("A selector permits everything"), FSubsystem::GetValidFlowAbortModes(UnderSelector)
				, FModes({ EBTFlowAbortMode::None, EBTFlowAbortMode::Self, EBTFlowAbortMode::LowerPriority, EBTFlowAbortMode::Both }));
			UBTDecorator* Cooldown = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(
				FSubsystem::AddDecorator(Sequence, UBTDecorator_Cooldown::StaticClass())));
			UBTDecorator* RootLevel = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(
				FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass())));
			if (!TestNotNull(TEXT("Cooldown under the selector"), Cooldown) || !TestNotNull(TEXT("Root-level cooldown"), RootLevel))
			{
				return;
			}
			// Cooldown clears bAllowAbortChildNodes, which removes Self and Both whatever the parent permits
			TestEqual(TEXT("A decorator's own flags narrow the set"), FSubsystem::GetValidFlowAbortModes(Cooldown)
				, FModes({ EBTFlowAbortMode::None, EBTFlowAbortMode::LowerPriority }));
			TestEqual(TEXT("A root-level decorator is limited by its own flags only"), FSubsystem::GetValidFlowAbortModes(RootLevel)
				, FModes({ EBTFlowAbortMode::None, EBTFlowAbortMode::LowerPriority }));

			FSubsystem::SetFlowAbortMode(UnderSequence, EBTFlowAbortMode::Self);
			FSubsystem::GetGraph(Tree)->UpdateAsset();
			TestEqual(TEXT("Valid mode survives UpdateAsset"), UnderSequence->GetFlowAbortMode(), EBTFlowAbortMode::Self);

			ExpectRaise(TEXT("Invalid mode"), TEXT("valid modes: None, Self"), [UnderSequence]()
			{
				FSubsystem::SetFlowAbortMode(UnderSequence, EBTFlowAbortMode::LowerPriority);
			});
			TestEqual(TEXT("Value unchanged after refusal"), UnderSequence->GetFlowAbortMode(), EBTFlowAbortMode::Self);
		});

		It(TEXT("Bumps the ModCounter for any decorator without a recompile and raises for nulls, a stale instance and a read-only tree"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBTDecorator* TaskDecorator = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(
				FSubsystem::AddDecorator(Task, UBTDecorator_Blackboard::StaticClass())));
			if (!TestNotNull(TEXT("Task decorator"), TaskDecorator))
			{
				return;
			}
			const int32 TaskCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;
			FSubsystem::SetFlowAbortMode(TaskDecorator, EBTFlowAbortMode::Self);
			TestEqual(TEXT("Non-root decorator setting bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter, TaskCounterBefore + 1);
			TestTrue(TEXT("Undo the task decorator setting"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo restores the mode"), TaskDecorator->GetFlowAbortMode(), EBTFlowAbortMode::None);
			TestEqual(TEXT("Undo restores the counter"), FSubsystem::GetGraph(Tree)->ModCounter, TaskCounterBefore);
			UBTDecorator* RootDecorator = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(
				FSubsystem::AddRootDecorator(Tree, UBTDecorator_Blackboard::StaticClass())));
			if (!TestNotNull(TEXT("Root decorator"), RootDecorator))
			{
				return;
			}
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;
			FSubsystem::SetFlowAbortMode(RootDecorator, EBTFlowAbortMode::Both);
			TestEqual(TEXT("Root decorator setting bumps ModCounter"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore + 1);
			TestEqual(TEXT("Mode set"), RootDecorator->GetFlowAbortMode(), EBTFlowAbortMode::Both);
			TestTrue(TEXT("Compiled root decorator is the same instance and sees the mode"), Tree->RootDecorators.Num() == 1
				&& Tree->RootDecorators[0] == RootDecorator && Tree->RootDecorators[0]->GetFlowAbortMode() == EBTFlowAbortMode::Both);
			FSubsystem::SetFlowAbortMode(RootDecorator, EBTFlowAbortMode::Both);
			TestEqual(TEXT("Setting the same mode changes nothing"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore + 1);

			ExpectRaise(TEXT("Null for the lister"), TEXT("null"), []()
			{
				FSubsystem::GetValidFlowAbortModes(nullptr);
			});
			ExpectRaise(TEXT("Null for the setter"), TEXT("null"), []()
			{
				FSubsystem::SetFlowAbortMode(nullptr, EBTFlowAbortMode::None);
			});
			UBTDecorator* Stale = NewObject<UBTDecorator_Blackboard>(Tree);
			ExpectRaise(TEXT("Instance outside the graph"), TEXT("not wrapped"), [Stale]()
			{
				FSubsystem::SetFlowAbortMode(Stale, EBTFlowAbortMode::None);
			});
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			FSubsystem::AddRootDecorator(Subtree, UBTDecorator_Blackboard::StaticClass());
			UBehaviorTreeGraphNode* RunNode = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			FSubsystem::SetSubtree(RunNode, Subtree);
			const FNodes Injected = FSubsystem::GetDecoratorGraphNodes(RunNode);
			if (TestEqual(TEXT("One injected copy"), Injected.Num(), 1))
			{
				UBTDecorator* InjectedDecorator = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(Injected[0]));
				ExpectRaise(TEXT("Injected copy refused"), TEXT("injected"), [InjectedDecorator]()
				{
					FSubsystem::SetFlowAbortMode(InjectedDecorator, EBTFlowAbortMode::None);
				});
			}

			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("Read-only"), TEXT("read-only"), [RootDecorator]()
			{
				FSubsystem::SetFlowAbortMode(RootDecorator, EBTFlowAbortMode::None);
			});
			TestEqual(TEXT("Unchanged on refusal"), RootDecorator->GetFlowAbortMode(), EBTFlowAbortMode::Both);
		});
	});

	Describe(TEXT("Root decorators"), [this]()
	{
		It(TEXT("Refuses to wrap a compiled root that has no editor graph"), [this]()
		{
			UBehaviorTree* Compiled = Sandbox->CreateTree();
			Compiled->RootNode = NewObject<UBTComposite_Selector>(Compiled);
			ExpectRaise(TEXT("AddRootDecorator"), TEXT("compiled root but no editor graph"), [Compiled]()
			{
				FSubsystem::AddRootDecorator(Compiled, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("AddRootComposite"), TEXT("compiled root but no editor graph"), [Compiled]()
			{
				FSubsystem::AddRootComposite(Compiled, UBTComposite_Sequence::StaticClass());
			});
			ExpectRaise(TEXT("AutoArrange"), TEXT("compiled root but no editor graph"), [Compiled]()
			{
				FSubsystem::AutoArrange(Compiled);
			});
			ExpectRaise(TEXT("AddCommentBoxAt"), TEXT("compiled root but no editor graph"), [Compiled]()
			{
				FSubsystem::AddCommentBoxAt(Compiled, TEXT("Note"), FBox2D(FVector2D(0, 0), FVector2D(200, 100)));
			});
			const FString RefreshError = UE::GameAIToolsTests::CaptureRaise([Compiled]()
			{
				FSubsystem::RefreshInjectedNodes(Compiled);
			});
			TestTrue(TEXT("RefreshInjectedNodes stays a no-op"), RefreshError.IsEmpty());
			TestNull(TEXT("No graph was created"), Compiled->BTGraph.Get());
			TestTrue(TEXT("The compiled root is untouched"), Cast<UBTComposite_Selector>(Compiled->RootNode) != nullptr);
		});

		It(TEXT("Compiles a root decorator into the asset at once and bumps the graph's ModCounter"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;

			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			if (!TestNotNull(TEXT("Root decorator added"), Decorator))
			{
				return;
			}
			TestEqual(TEXT("Listed as a root decorator"), FSubsystem::GetRootDecoratorGraphNodes(Tree), FNodes({ Decorator }));
			TestEqual(TEXT("Attached to the root composite"), FSubsystem::GetDecoratorGraphNodes(RootComposite), FNodes({ Decorator }));
			TestEqual(TEXT("Compiled into RootDecorators"), Tree->RootDecorators.Num(), 1);
			TestTrue(TEXT("Compiled instance is the node's"), Tree->RootDecorators.Num() == 1
				&& Tree->RootDecorators[0] == FSubsystem::GetNodeInstance(Decorator));
			// raw check: PVS-Studio V522 still fires after TestNotNull guards in this spec
			if (Decorator == nullptr)
			{
				AddError(TEXT("Root decorator is null"));
				return;
			}
			TestTrue(TEXT("Marked root level"), Decorator->bRootLevel != 0);
			TestTrue(TEXT("ModCounter moved"), FSubsystem::GetGraph(Tree)->ModCounter > ModCounterBefore);

			UBehaviorTreeGraphNode* First = FSubsystem::AddRootDecorator(Tree, UBTDecorator_TimeLimit::StaticClass(), /*Index*/0);
			UBehaviorTreeGraphNode* Last = FSubsystem::AddRootDecorator(Tree, UBTDecorator_TimeLimit::StaticClass(), /*Index*/99);
			UBehaviorTreeGraphNode* Middle = FSubsystem::AddRootDecorator(Tree, UBTDecorator_TimeLimit::StaticClass(), /*Index*/1);
			TestEqual(TEXT("Index 0 inserts first, out of range appends, 1 lands second"), FSubsystem::GetRootDecoratorGraphNodes(Tree)
				, FNodes({ First, Middle, Decorator, Last }));
			TArray<UBTNode*> CompiledOrder;
			for (UBTDecorator* Compiled : Tree->RootDecorators)
			{
				CompiledOrder.Add(Compiled);
			}
			TestEqual(TEXT("Compiled order follows"), CompiledOrder, TArray<UBTNode*>({ FSubsystem::GetNodeInstance(First)
				, FSubsystem::GetNodeInstance(Middle), FSubsystem::GetNodeInstance(Decorator), FSubsystem::GetNodeInstance(Last) }));
		});

		It(TEXT("Undo removes a root decorator from graph and asset and restores the ModCounter"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;
			FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestEqual(TEXT("No root decorator graph nodes"), FSubsystem::GetRootDecoratorGraphNodes(Tree).Num(), 0);
			TestEqual(TEXT("No compiled root decorators"), Tree->RootDecorators.Num(), 0);
			TestEqual(TEXT("ModCounter restored"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore);
		});

		It(TEXT("Raises without a root composite, for a null tree, an abstract class and a read-only tree"), [this]()
		{
			Tree = Sandbox->CreateTree();
			ExpectRaise(TEXT("Read without a graph"), TEXT("has no editor graph"), [this]()
			{
				FSubsystem::GetRootDecoratorGraphNodes(Tree);
			});
			ExpectRaise(TEXT("No root composite"), TEXT("no root composite"), [this]()
			{
				FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("Null tree"), TEXT("null"), []()
			{
				FSubsystem::AddRootDecorator(nullptr, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("Null tree for the lister"), TEXT("null"), []()
			{
				FSubsystem::GetRootDecoratorGraphNodes(nullptr);
			});

			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			ExpectRaise(TEXT("Abstract decorator"), TEXT("placeable"), [this]()
			{
				FSubsystem::AddRootDecorator(Tree, UBTDecorator::StaticClass());
			});

			const FScopedFolderDeny ReadOnly = Sandbox->DenyWrites();
			ExpectRaise(TEXT("Read-only tree"), TEXT("read-only"), [this]()
			{
				FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			});
			TestEqual(TEXT("Nothing attached"), FSubsystem::GetRootDecoratorGraphNodes(Tree).Num(), 0);

			UBehaviorTree* Fresh = Sandbox->CreateTree();
			ExpectRaise(TEXT("Read-only tree never opened"), TEXT("read-only"), [Fresh]()
			{
				FSubsystem::AddRootDecorator(Fresh, UBTDecorator_Cooldown::StaticClass());
			});
			TestTrue(TEXT("No graph was created before the refusal"), Fresh && Fresh->BTGraph == nullptr);
		});

		It(TEXT("Refuses to remove a root composite that carries root decorators"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			ExpectRaise(TEXT("Root composite with root decorators"), TEXT("root decorator"), [this]()
			{
				FSubsystem::RemoveGraphNode(RootComposite);
			});
			TestEqual(TEXT("Root composite still linked"), FSubsystem::GetChildGraphNodes(Root), FNodes({ RootComposite }));
			TestEqual(TEXT("Asset still compiled"), Tree->RootDecorators.Num(), 1);
		});
	});

	Describe(TEXT("PIE"), [this]()
	{
		It(TEXT("Refuses every edit while a Play In Editor session runs, as the editor's graph does, and leaves the tree unchanged"), [this]()
		{
			if (!MakeTreeWithRootComposite())
			{
				return;
			}
			UBehaviorTreeGraphNode* Task = FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			UBehaviorTreeGraphNode* Run = FSubsystem::AddTask(RootComposite, UBTTask_RunBehavior::StaticClass());
			UBehaviorTreeGraphNode* Decorator = FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeGraphNode* Composite = FSubsystem::AddCompositeDecorator(Run);
			UBehaviorTreeDecoratorGraphNode* Condition = FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			UBehaviorTreeDecoratorGraphNode* Operation
				= FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::And);
			UEdGraphNode_Comment* Box = FSubsystem::AddCommentBoxAt(Tree, TEXT("Note"), FBox2D(FVector2D(0, 0), FVector2D(200, 100)));
			UBehaviorTree* Subtree = Sandbox->CreateTree();
			FSubsystem::AddRootComposite(Subtree, UBTComposite_Sequence::StaticClass());
			UBehaviorTree* Fresh = Sandbox->CreateTree();
			if (!TestNotNull(TEXT("Task"), Task) || !TestNotNull(TEXT("Run"), Run) || !TestNotNull(TEXT("Decorator"), Decorator)
				|| !TestNotNull(TEXT("Composite"), Composite) || !TestNotNull(TEXT("Condition"), Condition)
				|| !TestNotNull(TEXT("Operation"), Operation) || !TestNotNull(TEXT("Box"), Box) || !TestNotNull(TEXT("Fresh"), Fresh))
			{
				return;
			}
			UBTDecorator* DecoratorInstance = Cast<UBTDecorator>(FSubsystem::GetNodeInstance(Decorator));
			if (!TestNotNull(TEXT("Decorator instance"), DecoratorInstance)
				|| !TestTrue(TEXT("Precondition: no PIE session"), !GEditor->bIsSimulatingInEditor && GEditor->PlayWorld == nullptr))
			{
				return;
			}
			// a non-default abort mode, so a leaked SetFlowAbortMode(None) below would show
			FSubsystem::SetFlowAbortMode(DecoratorInstance, EBTFlowAbortMode::LowerPriority);
			if (!TestEqual(TEXT("Abort mode set before PIE"), DecoratorInstance->GetFlowAbortMode(), EBTFlowAbortMode::LowerPriority))
			{
				return;
			}
			const int32 ModCounterBefore = FSubsystem::GetGraph(Tree)->ModCounter;
			const FNodes ChildrenBefore = FSubsystem::GetChildGraphNodes(RootComposite);
			const TArray<UBehaviorTreeDecoratorGraphNode*> LogicNodesBefore = FSubsystem::GetCompositeDecoratorGraphNodes(Composite);
			const EBTFlowAbortMode::Type AbortModeBefore = DecoratorInstance->GetFlowAbortMode();

			const bool bWasSimulating = GEditor->bIsSimulatingInEditor;
			GEditor->bIsSimulatingInEditor = true;
			ON_SCOPE_EXIT
			{
				GEditor->bIsSimulatingInEditor = bWasSimulating;
			};
			const TCHAR* Simulating = TEXT("Play In Editor session is running");
			const FBehaviorTreeConnectionCheck Check = FSubsystem::CanConnectNodes(RootComposite, Task);
			TestTrue(TEXT("CanConnectNodes reports the PIE refusal in advance"), !Check.bAllowed && Check.Reason.Contains(Simulating));
			ExpectRaise(TEXT("AddComposite"), Simulating, [this]()
			{
				FSubsystem::AddComposite(RootComposite, UBTComposite_Selector::StaticClass());
			});
			ExpectRaise(TEXT("AddTask"), Simulating, [this]()
			{
				FSubsystem::AddTask(RootComposite, UBTTask_Wait::StaticClass());
			});
			ExpectRaise(TEXT("AddRootComposite"), Simulating, [Fresh]()
			{
				FSubsystem::AddRootComposite(Fresh, UBTComposite_Selector::StaticClass());
			});
			TestNull(TEXT("A refused AddRootComposite created no graph"), Fresh->BTGraph.Get());
			ExpectRaise(TEXT("MoveGraphNode"), Simulating, [this, Task]()
			{
				FSubsystem::MoveGraphNode(RootComposite, Task, 1);
			});
			ExpectRaise(TEXT("ReparentNode"), Simulating, [this, Task]()
			{
				FSubsystem::ReparentNode(Task, RootComposite);
			});
			ExpectRaise(TEXT("RemoveGraphNode"), Simulating, [Task]()
			{
				FSubsystem::RemoveGraphNode(Task);
			});
			ExpectRaise(TEXT("RemoveNodeKeepChildren"), Simulating, [this]()
			{
				FSubsystem::RemoveNodeKeepChildren(RootComposite);
			});
			ExpectRaise(TEXT("AutoArrange"), Simulating, [this]()
			{
				FSubsystem::AutoArrange(Tree);
			});
			ExpectRaise(TEXT("AddDecorator"), Simulating, [Task]()
			{
				FSubsystem::AddDecorator(Task, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("AddService"), Simulating, [Task]()
			{
				FSubsystem::AddService(Task, UBTService_DefaultFocus::StaticClass());
			});
			ExpectRaise(TEXT("MoveSubnode"), Simulating, [Decorator, Run]()
			{
				FSubsystem::MoveSubnode(Decorator, Run);
			});
			ExpectRaise(TEXT("RemoveSubnode"), Simulating, [Decorator]()
			{
				FSubsystem::RemoveSubnode(Decorator);
			});
			ExpectRaise(TEXT("CopyNodes"), Simulating, [this, Task]()
			{
				FSubsystem::CopyNodes({ Task }, RootComposite);
			});
			ExpectRaise(TEXT("CopySubnode"), Simulating, [Decorator, Run]()
			{
				FSubsystem::CopySubnode(Decorator, Run);
			});
			ExpectRaise(TEXT("AddCompositeDecorator"), Simulating, [Task]()
			{
				FSubsystem::AddCompositeDecorator(Task);
			});
			ExpectRaise(TEXT("AddCompositeDecoratorCondition"), Simulating, [Composite]()
			{
				FSubsystem::AddCompositeDecoratorCondition(Composite, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("AddCompositeDecoratorOperation"), Simulating, [Composite]()
			{
				FSubsystem::AddCompositeDecoratorOperation(Composite, EBehaviorTreeDecoratorLogicOperation::And);
			});
			ExpectRaise(TEXT("ConnectCompositeDecoratorNodes"), Simulating, [Condition, Operation]()
			{
				FSubsystem::ConnectCompositeDecoratorNodes(Condition, Operation);
			});
			ExpectRaise(TEXT("DisconnectCompositeDecoratorNodes"), Simulating, [Condition, Operation]()
			{
				FSubsystem::DisconnectCompositeDecoratorNodes(Condition, Operation);
			});
			ExpectRaise(TEXT("RemoveCompositeDecoratorNode"), Simulating, [Condition]()
			{
				FSubsystem::RemoveCompositeDecoratorNode(Condition);
			});
			ExpectRaise(TEXT("SetFlowAbortMode"), Simulating, [DecoratorInstance]()
			{
				FSubsystem::SetFlowAbortMode(DecoratorInstance, EBTFlowAbortMode::None);
			});
			ExpectRaise(TEXT("AddRootDecorator"), Simulating, [this]()
			{
				FSubsystem::AddRootDecorator(Tree, UBTDecorator_Cooldown::StaticClass());
			});
			ExpectRaise(TEXT("SetSubtree"), Simulating, [Run, Subtree]()
			{
				FSubsystem::SetSubtree(Run, Subtree);
			});
			ExpectRaise(TEXT("RefreshInjectedNodes"), Simulating, [this]()
			{
				FSubsystem::RefreshInjectedNodes(Tree);
			});
			ExpectRaise(TEXT("AddCommentBox"), Simulating, [this, Task]()
			{
				FSubsystem::AddCommentBox(Tree, TEXT("Group"), { Task }, 50);
			});
			ExpectRaise(TEXT("AddCommentBoxAt"), Simulating, [this]()
			{
				FSubsystem::AddCommentBoxAt(Tree, TEXT("Note"), FBox2D(FVector2D(300, 0), FVector2D(500, 100)));
			});
			ExpectRaise(TEXT("RemoveCommentBox"), Simulating, [Box]()
			{
				FSubsystem::RemoveCommentBox(Box);
			});

			TestEqual(TEXT("Children unchanged"), FSubsystem::GetChildGraphNodes(RootComposite), ChildrenBefore);
			TestEqual(TEXT("The decorator stayed on its task"), FSubsystem::GetDecoratorGraphNodes(Task), FNodes({ Decorator }));
			TestEqual(TEXT("The run task kept only its composite decorator"), FSubsystem::GetDecoratorGraphNodes(Run), FNodes({ Composite }));
			TestEqual(TEXT("The composite decorator's logic nodes are unchanged")
				, FSubsystem::GetCompositeDecoratorGraphNodes(Composite), LogicNodesBefore);
			TestEqual(TEXT("The abort mode is unchanged"), DecoratorInstance->GetFlowAbortMode(), AbortModeBefore);
			TestTrue(TEXT("The comment box stayed"), FSubsystem::GetCommentBoxes(Tree).Contains(Box));
			TestEqual(TEXT("Nothing was rebuilt"), FSubsystem::GetGraph(Tree)->ModCounter, ModCounterBefore);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
