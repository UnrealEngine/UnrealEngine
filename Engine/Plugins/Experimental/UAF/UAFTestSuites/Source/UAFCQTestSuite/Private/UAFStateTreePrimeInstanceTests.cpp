// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"

#include "AnimNextStateTree.h"
#include "AnimNextStateTreeSchema.h"
#include "AnimNode/AnimNodeResult.h"
#include "AnimNode/UAFChooserPlayerNode.h"
#include "AnimNode/UAFChooserPlayerNodeBase.h"
#include "AnimNode/UAFConditions/UAFStateAnimTaskIsValidCondition.h"
#include "AnimNode/UAFStateTreeNode.h"
#include "Chooser.h"
#include "StateTree.h"
#include "StateTreeCompiler.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditorData.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeState.h"
#include "Tasks/UAFAnimationTask.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFPrimeInstanceNode.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAFAnimChooser.h"
#include "UAFStateTreeContext.h"
#include "UAFStateTreePrimeInstanceTestTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFStateTreePrimeInstanceTestTypes)

// "UAF State Anim Task Is Valid" (Animation.UAF.StateTree.PrimeInstance).
//
// The condition sits on a state as its last enter condition. It primes the state's UAF anim task node through
// IUAFAnimNodeDescPrimeInstance; a node that cannot prime counts as valid. The host keeps what was primed for a node in a
// temporary FUAFPrimeInstanceNode until the node is created in the same StateTree Start or Tick; what no creation used is
// dropped when the Start or Tick ends.
//   - Walk_* / Consume_* / PrimedInstanceData_*: the walk and the primed instance data, driven directly with a bare update context.
//   - Selection_* / IsValid_*: a recording FUAFStateTreeContext stands in for the node host.
//   - NodeHost_*: the real FUAFStateTreeNode is ticked, including the Start() path in its constructor, a modifier-wrapped node,
//     and a state dropped because the selection beneath it failed.
//   - Chooser_*: a real UUAFAnimChooserTable behind a Chooser Player; the table is evaluated once per state entry.

int32 FUAFCountingPrimeInstanceNodeDesc::PrimeCalls = 0;
int32 FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls = 0;
int32 FUAFCountingPrimeInstanceNodeDesc::DecidedCalls = 0;
int32 FUAFCountingPrimeInstanceNodeDesc::LastConsumedToken = INDEX_NONE;
int32 FUAFCountingChooserNodeResult::ChooseCalls = 0;
TArray<int32> FUAFCountingPrimeInstanceModifierDesc::VisitOrder;
int32 FUAFCountingPrimeInstanceModifierDesc::ConsumedCalls = 0;
int32 FUAFCountingPrimeInstanceModifierDesc::DecidedCalls = 0;

UObject* FUAFCountingChooserNodeResult::ChooseObject(FChooserEvaluationContext& Context) const
{
	++ChooseCalls;
	if (const UE::UAF::FUAFAnimNodeDesc* NodeDataPtr = NodeData.Get().GetPtr())
	{
		if (Context.Params.Num() >= 2)
		{
			if (UE::UAF::Chooser::FUAFChooserPlayerNodeSettings* Settings = Context.Params[1].GetPtr<UE::UAF::Chooser::FUAFChooserPlayerNodeSettings>())
			{
				Settings->AnimNodeData = NodeDataPtr;
			}
		}
		// Non-null means "chose something" even without an asset, as FAnimNodeResult does
		return UObject::StaticClass();
	}
	return nullptr;
}

FObjectChooserBase::EIteratorStatus FUAFCountingChooserNodeResult::IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const
{
	if (UObject* Chosen = ChooseObject(Context))
	{
		return Callback.Execute(Chosen);
	}
	return EIteratorStatus::Continue;
}

namespace UE::UAF::Tests::PrimeInstance
{
	// Stands in for the node host. Keeps what was primed per node with the update context the test keeps alive around the
	// tick, and creates the started node with that primed instance data in scope, as FUAFStateTreeNode::BlendTo does.
	struct FRecordingUAFStateTreeContext : public FUAFStateTreeContext
	{
		struct FPendingPrimed
		{
			const FUAFAnimNodeDesc* NodeDesc = nullptr;
			FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
		};

		FUAFAnimGraphUpdateContext* UpdateContext = nullptr;
		mutable TArray<FPendingPrimed> PendingPrimed;
		mutable int32 StartedCount = 0;

		virtual bool StartAnimation(const FUAFAnimNodeDesc* NodeDesc, const FUAFTransitionDesc* TransitionDesc) const override
		{
			++StartedCount;
			if (NodeDesc == nullptr || UpdateContext == nullptr)
			{
				return NodeDesc != nullptr;
			}

			FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
			const int32 PendingIndex = PendingPrimed.IndexOfByPredicate([NodeDesc](const FPendingPrimed& Pending) { return Pending.NodeDesc == NodeDesc; });
			if (PendingIndex != INDEX_NONE)
			{
				PrimedInstanceData = MoveTemp(PendingPrimed[PendingIndex].PrimedInstanceData);
				PendingPrimed.RemoveAtSwap(PendingIndex);
			}

			FUAFAnimNodePrimedInstanceDataScope PrimedScope(*UpdateContext, PrimedInstanceData);
			TUAFScopedTypeGuard<FUAFAnimNodePrimedInstanceDataScope> ScopeGuard(*UpdateContext, &PrimedScope);
			// Released here, while the update context is still live
			FUAFAnimNodePtr Instance = NodeDesc->CreateInstance(*UpdateContext);
			return Instance.IsValid();
		}

		virtual bool PrimeAnimNodeInstance(const FUAFAnimNodeDesc* NodeDesc, bool& bOutSupported) const override
		{
			bOutSupported = false;
			if (UpdateContext == nullptr || NodeDesc == nullptr)
			{
				return false;
			}

			PendingPrimed.RemoveAllSwap([NodeDesc](const FPendingPrimed& Pending) { return Pending.NodeDesc == NodeDesc; });
			FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
			if (!AnimNodePrimeInstance::PrimeInstance(*UpdateContext, *NodeDesc, PrimedInstanceData, bOutSupported))
			{
				return false;
			}
			if (!PrimedInstanceData.IsEmpty())
			{
				PendingPrimed.Add({NodeDesc, MoveTemp(PrimedInstanceData)});
			}
			return true;
		}

		virtual FUAFAnimGraphUpdateContext* GetUpdateContext() const override
		{
			return UpdateContext;
		}
	};

	static void BindRecordingContext(FStateTreeExecutionContext& Exec, FRecordingUAFStateTreeContext& Recording)
	{
		const FStateTreeDataView RecordingView(FUAFStateTreeContext::StaticStruct(), reinterpret_cast<uint8*>(&Recording));
		Exec.SetContextDataByName(UStateTreeAnimNextSchema::AnimStateTreeExecutionContextName, RecordingView);
		Exec.SetCollectExternalDataCallback(FOnCollectStateTreeExternalData::CreateLambda(
			[RecordingView](const FStateTreeExecutionContext&, const UStateTree*, TArrayView<const FStateTreeExternalDataDesc> ExternalDataDescs, TArrayView<FStateTreeDataView> OutDataViews)
			{
				for (int32 Index = 0; Index < ExternalDataDescs.Num(); ++Index)
				{
					if (ExternalDataDescs[Index].Struct && ExternalDataDescs[Index].Struct->IsChildOf(FUAFStateTreeContext::StaticStruct()))
					{
						OutDataViews[Index] = RecordingView;
					}
				}
				return true;
			}));
	}

	// One update: keeps an update context alive for the recording host while Function runs, like a host node update does
	static void RunUpdate(FRecordingUAFStateTreeContext& Recording, TFunctionRef<void()> Function)
	{
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.1f);
		Recording.UpdateContext = &Context;
		Function();
		// Like the host after Start or Tick: what no creation used goes away without being undone
		Recording.PendingPrimed.Reset();
		Recording.UpdateContext = nullptr;
	}

	// Anim nodes may only be destroyed while an update context is live. Declare after the pointers it guards.
	struct FScopedNodeRelease
	{
		FUAFAnimNodeReferenceCollector& GCReferences;
		TArray<FUAFAnimNodePtr*, TInlineAllocator<4>> Nodes;

		~FScopedNodeRelease()
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
			for (FUAFAnimNodePtr* NodePtr : Nodes)
			{
				*NodePtr = nullptr;
			}
		}
	};

	static FUAFAnimNodeDescEx MakeSequencePlayer()
	{
		TInstancedStruct<FUAFAnimNodeDesc> Player;
		Player.InitializeAs<FUAFSequencePlayerNodeDesc>();
		FUAFAnimNodeDescEx Ex;
		Ex.SetBase(Player);
		return Ex;
	}

	static FUAFAnimNodeDescEx MakeCountingNode(const bool bValid, const int32 Token, const bool bWrapInModifier)
	{
		TInstancedStruct<FUAFAnimNodeDesc> Base;
		Base.InitializeAs<FUAFCountingPrimeInstanceNodeDesc>();
		Base.GetMutable<FUAFCountingPrimeInstanceNodeDesc>().bValid = bValid;
		Base.GetMutable<FUAFCountingPrimeInstanceNodeDesc>().Token = Token;
		FUAFAnimNodeDescEx Ex;
		Ex.SetBase(Base);
		if (bWrapInModifier)
		{
			TInstancedStruct<FUAFModifierAnimNodeDesc> Modifier;
			Modifier.InitializeAs<FUAFScalePlayRateNodeDesc>();
			Ex.AddModifier(Modifier);
		}
		return Ex;
	}

	// Wraps whatever Ex holds so far; the last one added is the outermost
	static void AddCountingModifier(FUAFAnimNodeDescEx& Ex, const int32 Token)
	{
		TInstancedStruct<FUAFModifierAnimNodeDesc> Modifier;
		Modifier.InitializeAs<FUAFCountingPrimeInstanceModifierDesc>();
		Modifier.GetMutable<FUAFCountingPrimeInstanceModifierDesc>().Token = Token;
		Ex.AddModifier(Modifier);
	}

	static FUAFAnimNodeDescEx MakeChooserPlayer(UObject* Outer, const EUAFChooserEvaluationFrequency Frequency)
	{
		UUAFAnimChooserTable* Table = NewObject<UUAFAnimChooserTable>(Outer);
		FUAFCountingChooserNodeResult Row;
		Row.NodeData = MakeSequencePlayer();
		Table->ResultsStructs.Add(FInstancedStruct::Make<FUAFCountingChooserNodeResult>(Row));

		TInstancedStruct<FUAFAnimNodeDesc> Base;
		Base.InitializeAs<Chooser::FUAFChooserPlayerNodeDesc>();
		Base.GetMutable<Chooser::FUAFChooserPlayerNodeDesc>().Chooser = Table;
		Base.GetMutable<Chooser::FUAFChooserPlayerNodeDesc>().EvaluationFrequencyMode = Frequency;
		FUAFAnimNodeDescEx Ex;
		Ex.SetBase(Base);
		return Ex;
	}

	static void AddAnimationTask(UStateTreeState& State, const FUAFAnimNodeDescEx& AnimNode)
	{
		TStateTreeEditorNode<FUAFAnimationTask>& Task = State.AddTask<FUAFAnimationTask>();
		Task.GetNode().AnimNode = AnimNode;
	}

	// Built through reflection because the condition is MinimalAPI.
	static void AddIsValidCondition(UStateTreeState& State)
	{
		FStateTreeEditorNode& ConditionNode = State.EnterConditions.AddDefaulted_GetRef();
		ConditionNode.ID = FGuid::NewGuid();
		ConditionNode.Node.InitializeAs(StateTree::FUAFStateAnimTaskIsValidCondition::StaticStruct());
		if (const UScriptStruct* InstanceType = Cast<const UScriptStruct>(ConditionNode.Node.Get<FStateTreeNodeBase>().GetInstanceDataType()))
		{
			ConditionNode.Instance.InitializeAs(InstanceType);
		}
	}

	// Root -> A -> B over an OnTick edge. B carries the condition; A optionally too, to cover Start(). ExtraNodeB adds a second task to B.
	static UStateTree* BuildTree(UObject* Outer, const FUAFAnimNodeDescEx& NodeA, const bool bConditionOnA, const FUAFAnimNodeDescEx& NodeB, const FUAFAnimNodeDescEx* ExtraNodeB = nullptr)
	{
		UStateTree* StateTree = NewObject<UStateTree>(Outer);
		UStateTreeEditorData* EditorData = NewObject<UStateTreeEditorData>(StateTree);
		StateTree->EditorData = EditorData;
		EditorData->Schema = NewObject<UStateTreeAnimNextSchema>(EditorData);

		UStateTreeState& Root = EditorData->AddSubTree(FName(TEXT("Root")));
		UStateTreeState& StateA = Root.AddChildState(FName(TEXT("A")));
		UStateTreeState& StateB = Root.AddChildState(FName(TEXT("B")));
		AddAnimationTask(StateA, NodeA);
		AddAnimationTask(StateB, NodeB);
		if (ExtraNodeB != nullptr)
		{
			AddAnimationTask(StateB, *ExtraNodeB);
		}
		if (bConditionOnA)
		{
			AddIsValidCondition(StateA);
		}
		AddIsValidCondition(StateB);
		StateA.AddTransition(EStateTreeTransitionTrigger::OnTick, EStateTreeTransitionType::GotoState, &StateB);

		FStateTreeCompilerLog Log;
		FStateTreeCompiler Compiler(Log);
		return Compiler.Compile(*StateTree) ? StateTree : nullptr;
	}

	// Root -> A -> B over an OnTick edge. A plays a sequence; B and its only child Refused each carry the condition and one anim task.
	static UStateTree* BuildTreeWithRefusedChild(UObject* Outer, const FUAFAnimNodeDescEx& NodeB, const FUAFAnimNodeDescEx& RefusedNode)
	{
		UStateTree* StateTree = NewObject<UStateTree>(Outer);
		UStateTreeEditorData* EditorData = NewObject<UStateTreeEditorData>(StateTree);
		StateTree->EditorData = EditorData;
		EditorData->Schema = NewObject<UStateTreeAnimNextSchema>(EditorData);

		UStateTreeState& Root = EditorData->AddSubTree(FName(TEXT("Root")));
		UStateTreeState& StateA = Root.AddChildState(FName(TEXT("A")));
		UStateTreeState& StateB = Root.AddChildState(FName(TEXT("B")));
		UStateTreeState& Refused = StateB.AddChildState(FName(TEXT("Refused")));
		AddAnimationTask(StateA, MakeSequencePlayer());
		AddAnimationTask(StateB, NodeB);
		AddIsValidCondition(StateB);
		AddAnimationTask(Refused, RefusedNode);
		AddIsValidCondition(Refused);
		StateA.AddTransition(EStateTreeTransitionTrigger::OnTick, EStateTreeTransitionType::GotoState, &StateB);

		FStateTreeCompilerLog Log;
		FStateTreeCompiler Compiler(Log);
		return Compiler.Compile(*StateTree) ? StateTree : nullptr;
	}
}

TEST_CLASS(FUAFStateTreePrimeInstanceTests, "Animation.UAF.StateTree.PrimeInstance")
{
	BEFORE_EACH()
	{
		FUAFCountingPrimeInstanceNodeDesc::ResetCounters();
		FUAFCountingPrimeInstanceModifierDesc::ResetCounters();
		FUAFCountingChooserNodeResult::ChooseCalls = 0;
	}

	// The walk reaches every descriptor of a wrapped node, outermost first, and each one finds its own primed instance data when the node is created.
	TEST_METHOD(Walk_VisitsEveryDescriptorOutermostFirst_EachConsumesItsOwnPrimedInstanceData)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		FUAFAnimNodeDescEx Ex = MakeCountingNode(true, 5, false);
		AddCountingModifier(Ex, 1);
		AddCountingModifier(Ex, 2);

		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;
		FScopedNodeRelease NodeRelease{.GCReferences = GCReferences, .Nodes = {&Node}};
		FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
		bool bSupported = false;
		bool bValid = false;
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
			bValid = AnimNodePrimeInstance::PrimeInstance(Context, *Ex.Get().GetPtr(), PrimedInstanceData, bSupported);

			FUAFAnimNodePrimedInstanceDataScope PrimedScope(Context, PrimedInstanceData);
			TUAFScopedTypeGuard<FUAFAnimNodePrimedInstanceDataScope> ScopeGuard(Context, &PrimedScope);
			Node = Ex.Get()->CreateInstance(Context);
		}

		ASSERT_THAT(IsTrue(bValid));
		ASSERT_THAT(IsTrue(bSupported));
		ASSERT_THAT(IsTrue(FUAFCountingPrimeInstanceModifierDesc::VisitOrder == TArray<int32>{ 2, 1 }));
		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		ASSERT_THAT(AreEqual(3, PrimedInstanceData.Num()));

		ASSERT_THAT(IsTrue(Node.IsValid()));
		ASSERT_THAT(AreEqual(2, FUAFCountingPrimeInstanceModifierDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceModifierDesc::DecidedCalls));
		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::DecidedCalls));
		ASSERT_THAT(AreEqual(5, FUAFCountingPrimeInstanceNodeDesc::LastConsumedToken));
	}

	// The walk ends at the first descriptor that finds nothing valid, after the ones wrapping it have done their work.
	TEST_METHOD(Walk_EndsAtFirstInvalidDescriptor_AfterOuterOnesRan)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		FUAFAnimNodeDescEx Ex = MakeCountingNode(false, 5, false);
		AddCountingModifier(Ex, 1);
		AddCountingModifier(Ex, 2);

		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
		FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
		bool bSupported = false;
		ASSERT_THAT(IsFalse(AnimNodePrimeInstance::PrimeInstance(Context, *Ex.Get().GetPtr(), PrimedInstanceData, bSupported)));
		ASSERT_THAT(IsTrue(bSupported));
		ASSERT_THAT(IsTrue(FUAFCountingPrimeInstanceModifierDesc::VisitOrder == TArray<int32>{ 2, 1 }));
		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		// Only the descriptors that succeeded have primed instance data, for the caller to undo
		ASSERT_THAT(AreEqual(2, PrimedInstanceData.Num()));
	}

	// Primed instance data is consumed once: a second creation in the same scope decides on its own, and consumed data is not undone.
	// A host nested under another pushes its own scope: a descriptor primed by the outer host still finds its data
	TEST_METHOD(Consume_FindsPrimedInstanceDataInEnclosingScope)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		FUAFAnimNodeDescEx Ex = MakeCountingNode(true, 9, false);
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;
		FScopedNodeRelease NodeRelease{.GCReferences = GCReferences, .Nodes = {&Node}};
		FUAFAnimNodePrimedInstanceDataArray OuterPrimedInstanceData;
		FUAFAnimNodePrimedInstanceDataArray InnerPrimedInstanceData;
		{
			FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
			bool bSupported = false;
			ASSERT_THAT(IsTrue(AnimNodePrimeInstance::PrimeInstance(Context, *Ex.Get().GetPtr(), OuterPrimedInstanceData, bSupported)));

			FUAFAnimNodePrimedInstanceDataScope OuterScope(Context, OuterPrimedInstanceData);
			TUAFScopedTypeGuard<FUAFAnimNodePrimedInstanceDataScope> OuterGuard(Context, &OuterScope);
			FUAFAnimNodePrimedInstanceDataScope InnerScope(Context, InnerPrimedInstanceData);
			TUAFScopedTypeGuard<FUAFAnimNodePrimedInstanceDataScope> InnerGuard(Context, &InnerScope);
			ASSERT_THAT(IsTrue(InnerScope.ParentScope == &OuterScope));

			Node = Ex.Get()->CreateInstance(Context);
		}

		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::DecidedCalls));
		ASSERT_THAT(AreEqual(9, FUAFCountingPrimeInstanceNodeDesc::LastConsumedToken));
	}

	TEST_METHOD(PrimedInstanceData_ConsumedOnce)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		FUAFAnimNodeDescEx Ex = MakeCountingNode(true, 4, false);
		const FUAFAnimNodeDesc* Desc = Ex.Get().GetPtr();
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);
		FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
		bool bSupported = false;
		ASSERT_THAT(IsTrue(AnimNodePrimeInstance::PrimeInstance(Context, *Desc, PrimedInstanceData, bSupported)));
		ASSERT_THAT(AreEqual(1, PrimedInstanceData.Num()));

		{
			FUAFAnimNodePrimedInstanceDataScope PrimedScope(Context, PrimedInstanceData);
			TUAFScopedTypeGuard<FUAFAnimNodePrimedInstanceDataScope> ScopeGuard(Context, &PrimedScope);
			const FUAFPrimeInstanceTestData* Data = AnimNodePrimeInstance::ConsumeFromScope<FUAFPrimeInstanceTestData>(Context, Desc);
			ASSERT_THAT(IsNotNull(Data));
			ASSERT_THAT(AreEqual(4, Data->Token));
			ASSERT_THAT(IsNull(AnimNodePrimeInstance::ConsumeFromScope(Context, Desc)));
		}
		ASSERT_THAT(IsTrue(PrimedInstanceData[0].bConsumed));
	}

	TEST_METHOD(Selection_InvalidAnimTaskBlocksEntry)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		UStateTree* StateTree = BuildTree(GetTransientPackage(), MakeSequencePlayer(), false, MakeCountingNode(/*bValid=*/ false, 1, false));
		ASSERT_THAT(IsNotNull(StateTree));

		FRecordingUAFStateTreeContext Recording;
		FStateTreeInstanceData InstanceData;
		FStateTreeExecutionContext Exec(*GetTransientPackage(), *StateTree, InstanceData);
		BindRecordingContext(Exec, Recording);
		ASSERT_THAT(IsTrue(Exec.IsValid()));

		RunUpdate(Recording, [&Exec]() { Exec.Start(); });
		RunUpdate(Recording, [&Exec]() { Exec.Tick(0.1f); });
		RunUpdate(Recording, [&Exec]() { Exec.Tick(0.1f); });

		// Only A started; B's node failed to prime on each attempt, so it has no primed instance data to undo, and was never created.
		ASSERT_THAT(AreEqual(1, Recording.StartedCount));
		ASSERT_THAT(AreEqual(2, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::DecidedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));

		RunUpdate(Recording, [&Exec]() { Exec.Stop(); });
	}

	TEST_METHOD(Selection_ValidAnimTaskEntersWithItsPrimedInstance)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		UStateTree* StateTree = BuildTree(GetTransientPackage(), MakeSequencePlayer(), false, MakeCountingNode(/*bValid=*/ true, 3, false));
		ASSERT_THAT(IsNotNull(StateTree));

		FRecordingUAFStateTreeContext Recording;
		FStateTreeInstanceData InstanceData;
		FStateTreeExecutionContext Exec(*GetTransientPackage(), *StateTree, InstanceData);
		BindRecordingContext(Exec, Recording);
		ASSERT_THAT(IsTrue(Exec.IsValid()));

		RunUpdate(Recording, [&Exec]() { Exec.Start(); });
		ASSERT_THAT(AreEqual(1, Recording.StartedCount));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));

		RunUpdate(Recording, [&Exec]() { Exec.Tick(0.1f); });
		ASSERT_THAT(AreEqual(2, Recording.StartedCount));
		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::DecidedCalls));
		ASSERT_THAT(AreEqual(3, FUAFCountingPrimeInstanceNodeDesc::LastConsumedToken));

		RunUpdate(Recording, [&Exec]() { Exec.Stop(); });
	}

	// B has two anim tasks and the second has nothing to play: the condition refuses B, and nothing is created for it.
	TEST_METHOD(IsValid_RefusedState_NothingCreated)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		FUAFAnimNodeDescEx First = MakeCountingNode(/*bValid=*/ true, 1, false);
		AddCountingModifier(First, 7);
		const FUAFAnimNodeDescEx Second = MakeCountingNode(/*bValid=*/ false, 2, false);
		UStateTree* StateTree = BuildTree(GetTransientPackage(), MakeSequencePlayer(), false, First, &Second);
		ASSERT_THAT(IsNotNull(StateTree));

		FRecordingUAFStateTreeContext Recording;
		FStateTreeInstanceData InstanceData;
		FStateTreeExecutionContext Exec(*GetTransientPackage(), *StateTree, InstanceData);
		BindRecordingContext(Exec, Recording);
		ASSERT_THAT(IsTrue(Exec.IsValid()));

		RunUpdate(Recording, [&Exec]() { Exec.Start(); });
		RunUpdate(Recording, [&Exec]() { Exec.Tick(0.1f); });

		ASSERT_THAT(AreEqual(1, Recording.StartedCount));
		ASSERT_THAT(AreEqual(2, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceModifierDesc::ConsumedCalls));

		RunUpdate(Recording, [&Exec]() { Exec.Stop(); });
	}

	// The real host: the instance data the condition primes is consumed when the node is created, both for the state entered by
	// Start() in the node's constructor and for a later transition, and through a modifier wrapping the priming node.
	TEST_METHOD(NodeHost_PrimedInstanceConsumedOnce_StartAndTransition_ThroughModifier)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		UStateTree* StateTree = BuildTree(GetTransientPackage(), MakeCountingNode(true, 11, false), /*bConditionOnA=*/ true, MakeCountingNode(true, 22, /*bWrapInModifier=*/ true));
		ASSERT_THAT(IsNotNull(StateTree));

		UAnimNextStateTree* AnimStateTree = NewObject<UAnimNextStateTree>(GetTransientPackage());
		AnimStateTree->StateTree = StateTree;
		StateTree::FUAFStateTreeNodeDesc NodeDesc;
		NodeDesc.SetStateTree(AnimStateTree);

		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;
		FScopedNodeRelease NodeRelease{.GCReferences = GCReferences, .Nodes = {&Node}};
		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			Node = NodeDesc.CreateInstance(Context);
		}
		ASSERT_THAT(IsTrue(Node.IsValid()));

		// Start() entered A: primed once by the condition, consumed once by creation.
		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		ASSERT_THAT(AreEqual(1, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::DecidedCalls));
		ASSERT_THAT(AreEqual(11, FUAFCountingPrimeInstanceNodeDesc::LastConsumedToken));

		// A -> B: the same through the modifier wrapping B's node.
		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			UpdateGraph(Context, *Node);
		}
		ASSERT_THAT(AreEqual(2, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		ASSERT_THAT(AreEqual(2, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::DecidedCalls));
		ASSERT_THAT(AreEqual(22, FUAFCountingPrimeInstanceNodeDesc::LastConsumedToken));
		ASSERT_THAT(IsNotNull(Node->GetFirstChild()->FindInterface<IUAFTransitionNode>()));
	}

	// The real host: B's condition passes and primes B's node, then B's only child is refused; nothing is created for B.
	TEST_METHOD(NodeHost_SelectionFailedBeneath_NothingCreated)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		UStateTree* StateTree = BuildTreeWithRefusedChild(GetTransientPackage(), MakeCountingNode(true, 5, false), MakeCountingNode(/*bValid=*/ false, 6, false));
		ASSERT_THAT(IsNotNull(StateTree));

		UAnimNextStateTree* AnimStateTree = NewObject<UAnimNextStateTree>(GetTransientPackage());
		AnimStateTree->StateTree = StateTree;
		StateTree::FUAFStateTreeNodeDesc NodeDesc;
		NodeDesc.SetStateTree(AnimStateTree);

		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;
		FScopedNodeRelease NodeRelease{.GCReferences = GCReferences, .Nodes = {&Node}};
		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			Node = NodeDesc.CreateInstance(Context);
		}
		ASSERT_THAT(IsTrue(Node.IsValid()));

		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			UpdateGraph(Context, *Node);
		}

		// B primed (5), its child failed to prime (6), and no counting node was created
		ASSERT_THAT(AreEqual(2, FUAFCountingPrimeInstanceNodeDesc::PrimeCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::ConsumedCalls));
		ASSERT_THAT(AreEqual(0, FUAFCountingPrimeInstanceNodeDesc::DecidedCalls));
	}

	// A Chooser Player evaluating on creation: the table is evaluated once by the condition and not again when the state is entered.
	TEST_METHOD(Chooser_TableEvaluatedOnce_OnBecomeRelevant)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		UStateTree* StateTree = BuildTree(GetTransientPackage(), MakeSequencePlayer(), false, MakeChooserPlayer(GetTransientPackage(), EUAFChooserEvaluationFrequency::OnCreate));
		ASSERT_THAT(IsNotNull(StateTree));

		UAnimNextStateTree* AnimStateTree = NewObject<UAnimNextStateTree>(GetTransientPackage());
		AnimStateTree->StateTree = StateTree;
		StateTree::FUAFStateTreeNodeDesc NodeDesc;
		NodeDesc.SetStateTree(AnimStateTree);

		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;
		FScopedNodeRelease NodeRelease{.GCReferences = GCReferences, .Nodes = {&Node}};
		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			Node = NodeDesc.CreateInstance(Context);
		}
		ASSERT_THAT(IsTrue(Node.IsValid()));
		ASSERT_THAT(AreEqual(0, FUAFCountingChooserNodeResult::ChooseCalls));

		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			UpdateGraph(Context, *Node);
		}
		ASSERT_THAT(AreEqual(1, FUAFCountingChooserNodeResult::ChooseCalls));
		ASSERT_THAT(IsNotNull(Node->GetFirstChild()->FindInterface<IUAFTransitionNode>()));

		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			UpdateGraph(Context, *Node);
		}
		ASSERT_THAT(AreEqual(1, FUAFCountingChooserNodeResult::ChooseCalls));
	}

	// A Chooser Player evaluating every update: its first update starts from the condition's primed instance data, later updates evaluate again.
	TEST_METHOD(Chooser_TableEvaluatedOnce_OnUpdateFirstFrame)
	{
		using namespace UE::UAF;
		using namespace UE::UAF::Tests::PrimeInstance;

		UStateTree* StateTree = BuildTree(GetTransientPackage(), MakeSequencePlayer(), false, MakeChooserPlayer(GetTransientPackage(), EUAFChooserEvaluationFrequency::OnUpdate));
		ASSERT_THAT(IsNotNull(StateTree));

		UAnimNextStateTree* AnimStateTree = NewObject<UAnimNextStateTree>(GetTransientPackage());
		AnimStateTree->StateTree = StateTree;
		StateTree::FUAFStateTreeNodeDesc NodeDesc;
		NodeDesc.SetStateTree(AnimStateTree);

		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;
		FScopedNodeRelease NodeRelease{.GCReferences = GCReferences, .Nodes = {&Node}};
		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			Node = NodeDesc.CreateInstance(Context);
		}
		ASSERT_THAT(IsTrue(Node.IsValid()));

		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			UpdateGraph(Context, *Node);
		}
		ASSERT_THAT(AreEqual(1, FUAFCountingChooserNodeResult::ChooseCalls));

		{
			FUAFAnimGraphUpdateContext Context(AnimStateTree, nullptr, GCReferences, 0.1f);
			UpdateGraph(Context, *Node);
		}
		ASSERT_THAT(AreEqual(2, FUAFCountingChooserNodeResult::ChooseCalls));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
