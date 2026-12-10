// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AISystem.h"
#include "AssetSandbox.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTreeGraphNode_Root.h"
#include "Scripting/BehaviorTreeEditingSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FBehaviorTreeRootBlackboardSpec, "System.AI.Scripting.BehaviorTree.RootBlackboard"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	TUniquePtr<UE::GameAIToolsTests::FAssetSandbox> Sandbox;
	TStrongObjectPtr<UBlackboardData> Blackboard;
	/** What the AI config names as DefaultBlackboard during a case, so the root node's default pick is known and is not Blackboard. */
	TStrongObjectPtr<UBlackboardData> DecoyBlackboard;
	TSoftObjectPtr<UBlackboardData> SavedDefaultBlackboard;
	UBehaviorTree* Tree = nullptr;

	/** Creates the graph of Tree, which has none yet, through its first root composite; null when that failed. */
	UBehaviorTreeGraphNode_Root* CreateGraph()
	{
		TestNull(TEXT("Factory-created tree has no graph"), Tree->BTGraph.Get());
		TestNotNull(TEXT("Root composite added"), UBehaviorTreeEditingSubsystem::AddRootComposite(Tree, UBTComposite_Selector::StaticClass()));
		return Cast<UBehaviorTreeGraphNode_Root>(UBehaviorTreeEditingSubsystem::GetRootGraphNode(Tree));
	}
END_DEFINE_SPEC(FBehaviorTreeRootBlackboardSpec)

void FBehaviorTreeRootBlackboardSpec::Define()
{
	BeforeAll([this]()
	{
		Sandbox = MakeUnique<UE::GameAIToolsTests::FAssetSandbox>(TEXT("BTRootBlackboardTest"));
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	BeforeEach([this]()
	{
		Blackboard.Reset(NewObject<UBlackboardData>(GetTransientPackage(), NAME_None, RF_Transactional));
		DecoyBlackboard.Reset(NewObject<UBlackboardData>(GetTransientPackage(), NAME_None, RF_Transactional));
		UAISystem* AIConfig = GetMutableDefault<UAISystem>();
		SavedDefaultBlackboard = AIConfig->DefaultBlackboard;
		AIConfig->DefaultBlackboard = DecoyBlackboard.Get();
		Tree = Sandbox->CreateTree();
	});

	AfterEach([this]()
	{
		Tree = nullptr;
		GetMutableDefault<UAISystem>()->DefaultBlackboard = SavedDefaultBlackboard;
		SavedDefaultBlackboard.Reset();
		DecoyBlackboard.Reset();
		Blackboard.Reset();
	});

	It(TEXT("Creating the graph keeps the blackboard the tree already references"), [this]()
	{
		if (!TestNotNull(TEXT("Tree created"), Tree))
		{
			return;
		}
		Tree->BlackboardAsset = Blackboard.Get();
		UBehaviorTreeGraphNode_Root* Root = CreateGraph();
		TestTrue(TEXT("The tree keeps its blackboard"), Tree->BlackboardAsset == Blackboard.Get());
		if (TestNotNull(TEXT("Root graph node"), Root))
		{
			TestTrue(TEXT("The root node shows the tree's blackboard"), Root->BlackboardAsset == Blackboard.Get());
		}
	});

	It(TEXT("Creating the graph of a tree without a blackboard gives it the AI config's default blackboard"), [this]()
	{
		if (!TestNotNull(TEXT("Tree created"), Tree))
		{
			return;
		}
		TestNull(TEXT("Factory-created tree has no blackboard"), Tree->BlackboardAsset.Get());
		UBehaviorTreeGraphNode_Root* Root = CreateGraph();
		TestTrue(TEXT("The tree gets the default blackboard"), Tree->BlackboardAsset == DecoyBlackboard.Get());
		if (TestNotNull(TEXT("Root graph node"), Root))
		{
			TestTrue(TEXT("The root node shows the default blackboard"), Root->BlackboardAsset == DecoyBlackboard.Get());
		}
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
