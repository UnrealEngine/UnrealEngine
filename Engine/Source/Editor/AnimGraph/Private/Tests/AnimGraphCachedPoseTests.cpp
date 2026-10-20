// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGraphNode_IdentityPose.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SaveCachedPose.h"
#include "AnimGraphNode_UseCachedPose.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimNode_SaveCachedPose.h"
#include "Animation/AnimNode_UseCachedPose.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintCompileOptions.h"
#include "Engine/SkeletalMesh.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Math/Transform.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CString.h"
#include "PreviewScene.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AnimGraph::CachedPoseTests
{
	// A template anim blueprint compiles without a skeleton. CreateBlueprint marks the asset standalone,
	// so release that on scope exit for GC to reclaim it.
	struct FTempAnimBlueprint
	{
		UAnimBlueprint* Blueprint = nullptr;

		explicit FTempAnimBlueprint(const TCHAR* NamePrefix)
		{
			Blueprint = Cast<UAnimBlueprint>(FKismetEditorUtilities::CreateBlueprint(
				UAnimInstance::StaticClass(),
				GetTransientPackage(),
				MakeUniqueObjectName(GetTransientPackage(), UAnimBlueprint::StaticClass(), FName(NamePrefix)),
				BPTYPE_Normal,
				UAnimBlueprint::StaticClass(),
				UAnimBlueprintGeneratedClass::StaticClass(),
				NAME_None));

			if (Blueprint)
			{
				Blueprint->bIsTemplate = true;
				Blueprint->TargetSkeleton = nullptr;
			}
		}

		~FTempAnimBlueprint()
		{
			if (Blueprint)
			{
				Blueprint->ClearFlags(RF_Standalone);
			}
		}
	};

	static UEdGraph* FindAnimGraph(const UAnimBlueprint& Blueprint)
	{
		for (UEdGraph* Graph : Blueprint.FunctionGraphs)
		{
			if (Graph && Graph->GetFName() == UEdGraphSchema_K2::GN_AnimGraph)
			{
				return Graph;
			}
		}
		return nullptr;
	}

	template<typename NodeType>
	static NodeType* SpawnNode(UEdGraph& Graph)
	{
		FGraphNodeCreator<NodeType> NodeCreator(Graph);
		NodeType* Node = NodeCreator.CreateNode();
		NodeCreator.Finalize();
		return Node;
	}

	static bool ConnectPose(UEdGraphNode& OutputNode, UEdGraphNode& InputNode, const FName InputPinName)
	{
		static const FName OutputPinName(TEXT("Pose"));

		UEdGraphPin* OutputPin = OutputNode.FindPin(OutputPinName, EGPD_Output);
		UEdGraphPin* InputPin = InputNode.FindPin(InputPinName, EGPD_Input);
		return OutputPin && InputPin && OutputNode.GetSchema()->TryCreateConnection(OutputPin, InputPin);
	}

	// Walks the pose links baked into the generated class CDO, i.e. the graph FPoseLink::Evaluate will follow at runtime.
	class FCompiledPoseGraph
	{
	public:
		explicit FCompiledPoseGraph(UAnimBlueprintGeneratedClass& InClass)
			: Class(InClass)
			, DefaultObject(InClass.GetDefaultObject())
		{
		}

		// The node property a pose link on InNode resolves to, by its struct type and the graph node it was compiled from
		template<typename NodeType>
		const FStructProperty* GetPropertyForNode(const UAnimGraphNode_Base* InNode)
		{
			return Class.GetPropertyForNode<NodeType>(InNode);
		}

		const FStructProperty* GetLinkedProperty(const FPoseLinkBase& Link) const
		{
			const TArray<FStructProperty*>& NodeProperties = Class.GetAnimNodeProperties();
			return NodeProperties.IsValidIndex(Link.LinkID) ? NodeProperties[Link.LinkID] : nullptr;
		}

		// Property names along the first cycle found, in traversal order; empty when the graph is acyclic
		TArray<FString> FindCycle() const
		{
			const int32 NumNodes = Class.GetAnimNodeProperties().Num();

			TArray<EVisitState> States;
			States.Init(EVisitState::Unvisited, NumNodes);

			TArray<int32> Path;
			for (int32 StartIndex = 0; StartIndex < NumNodes; ++StartIndex)
			{
				if (States[StartIndex] == EVisitState::Unvisited && Visit(StartIndex, States, Path))
				{
					TArray<FString> CycleNames;
					for (const int32 NodeIndex : Path)
					{
						CycleNames.Add(Class.GetAnimNodeProperties()[NodeIndex]->GetName());
					}
					return CycleNames;
				}
			}
			return {};
		}

	private:
		enum class EVisitState : uint8
		{
			Unvisited,
			InProgress,
			Done,
		};

		void AppendLinkedNodeIndices(int32 NodeIndex, TArray<int32>& OutLinkedIndices) const
		{
			const FStructProperty* NodeProperty = Class.GetAnimNodeProperties()[NodeIndex];
			const void* NodeData = NodeProperty->ContainerPtrToValuePtr<void>(DefaultObject);

			for (TFieldIterator<FProperty> It(NodeProperty->Struct); It; ++It)
			{
				if (const FStructProperty* LinkProperty = CastField<FStructProperty>(*It))
				{
					if (LinkProperty->Struct->IsChildOf(FPoseLinkBase::StaticStruct()))
					{
						AppendLink(*LinkProperty->ContainerPtrToValuePtr<FPoseLinkBase>(NodeData), OutLinkedIndices);
					}
				}
				else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(*It))
				{
					const FStructProperty* InnerProperty = CastField<FStructProperty>(ArrayProperty->Inner);
					if (InnerProperty && InnerProperty->Struct->IsChildOf(FPoseLinkBase::StaticStruct()))
					{
						FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(NodeData));
						for (int32 ElementIndex = 0; ElementIndex < ArrayHelper.Num(); ++ElementIndex)
						{
							AppendLink(*reinterpret_cast<const FPoseLinkBase*>(ArrayHelper.GetRawPtr(ElementIndex)), OutLinkedIndices);
						}
					}
				}
			}
		}

		void AppendLink(const FPoseLinkBase& Link, TArray<int32>& OutLinkedIndices) const
		{
			if (Class.GetAnimNodeProperties().IsValidIndex(Link.LinkID))
			{
				OutLinkedIndices.Add(Link.LinkID);
			}
		}

		bool Visit(int32 NodeIndex, TArray<EVisitState>& States, TArray<int32>& Path) const
		{
			States[NodeIndex] = EVisitState::InProgress;
			Path.Push(NodeIndex);

			TArray<int32> LinkedIndices;
			AppendLinkedNodeIndices(NodeIndex, LinkedIndices);
			for (const int32 LinkedIndex : LinkedIndices)
			{
				if (States[LinkedIndex] == EVisitState::InProgress)
				{
					Path.Push(LinkedIndex);
					return true;
				}
				if (States[LinkedIndex] == EVisitState::Unvisited && Visit(LinkedIndex, States, Path))
				{
					return true;
				}
			}

			Path.Pop();
			States[NodeIndex] = EVisitState::Done;
			return false;
		}

		UAnimBlueprintGeneratedClass& Class;
		UObject* DefaultObject;
	};

	// Root <- Use(Owner) ; Owner <- Use(Leaf) ; Leaf <- IdentityPose
	// With colliding cache names the compiler keeps a single Save node per name, and which one survives depends on
	// node order in the graph. Either survivor is wrong: Owner re-points the inner Use at its own Save node (a
	// self-cycle), Leaf re-points the outer Use past Owner altogether.
	struct FCachedPoseChain
	{
		UAnimGraphNode_SaveCachedPose* LeafSave = nullptr;
		UAnimGraphNode_SaveCachedPose* OwnerSave = nullptr;
		UAnimGraphNode_UseCachedPose* InnerUse = nullptr;
		UAnimGraphNode_UseCachedPose* OuterUse = nullptr;

		bool Build(UEdGraph& Graph, const FString& LeafCacheName, const FString& OwnerCacheName, bool bSpawnOwnerSaveFirst)
		{
			static const FName PosePinName(TEXT("Pose"));
			static const FName ResultPinName(TEXT("Result"));

			TArray<UAnimGraphNode_Root*> RootNodes;
			Graph.GetNodesOfClass(RootNodes);
			if (RootNodes.Num() != 1)
			{
				return false;
			}

			UAnimGraphNode_IdentityPose* LeafPose = SpawnNode<UAnimGraphNode_IdentityPose>(Graph);

			if (bSpawnOwnerSaveFirst)
			{
				OwnerSave = SpawnNode<UAnimGraphNode_SaveCachedPose>(Graph);
				LeafSave = SpawnNode<UAnimGraphNode_SaveCachedPose>(Graph);
			}
			else
			{
				LeafSave = SpawnNode<UAnimGraphNode_SaveCachedPose>(Graph);
				OwnerSave = SpawnNode<UAnimGraphNode_SaveCachedPose>(Graph);
			}
			LeafSave->CacheName = LeafCacheName;
			OwnerSave->CacheName = OwnerCacheName;

			InnerUse = SpawnNode<UAnimGraphNode_UseCachedPose>(Graph);
			InnerUse->SaveCachedPoseNode = LeafSave;

			OuterUse = SpawnNode<UAnimGraphNode_UseCachedPose>(Graph);
			OuterUse->SaveCachedPoseNode = OwnerSave;

			return ConnectPose(*LeafPose, *LeafSave, PosePinName)
				&& ConnectPose(*InnerUse, *OwnerSave, PosePinName)
				&& ConnectPose(*OuterUse, *RootNodes[0], ResultPinName);
		}
	};

	static bool CompileAndVerifyLinks(FAutomationTestBase& Test, const TCHAR* BlueprintNamePrefix, const FString& LeafCacheName, const FString& OwnerCacheName, bool bSpawnOwnerSaveFirst)
	{
		FTempAnimBlueprint TempBlueprint(BlueprintNamePrefix);
		UAnimBlueprint* Blueprint = TempBlueprint.Blueprint;
		if (!Test.TestNotNull(TEXT("Anim blueprint created"), Blueprint))
		{
			return false;
		}

		UEdGraph* AnimGraph = FindAnimGraph(*Blueprint);
		if (!Test.TestNotNull(TEXT("Anim graph exists"), AnimGraph))
		{
			return false;
		}

		FCachedPoseChain Chain;
		if (!Test.TestTrue(TEXT("Cached pose chain built"), Chain.Build(*AnimGraph, LeafCacheName, OwnerCacheName, bSpawnOwnerSaveFirst)))
		{
			return false;
		}

		FCompilerResultsLog Log;
		Log.bSilentMode = true;
		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection, &Log);

		// Rejecting the graph outright is an acceptable outcome; shipping a graph that differs from the authored one is not.
		if (Log.NumErrors > 0)
		{
			return true;
		}

		UAnimBlueprintGeneratedClass* GeneratedClass = Cast<UAnimBlueprintGeneratedClass>(Blueprint->GeneratedClass);
		if (!Test.TestNotNull(TEXT("Generated class"), GeneratedClass))
		{
			return false;
		}

		FCompiledPoseGraph CompiledGraph(*GeneratedClass);
		UObject* DefaultObject = GeneratedClass->GetDefaultObject();

		const FStructProperty* LeafSaveProperty = CompiledGraph.GetPropertyForNode<FAnimNode_SaveCachedPose>(Chain.LeafSave);
		const FStructProperty* OwnerSaveProperty = CompiledGraph.GetPropertyForNode<FAnimNode_SaveCachedPose>(Chain.OwnerSave);
		Test.TestNotNull(TEXT("Leaf Save Cached Pose compiled"), LeafSaveProperty);
		Test.TestNotNull(TEXT("Owner Save Cached Pose compiled"), OwnerSaveProperty);

		if (const FAnimNode_UseCachedPose* InnerNode = GeneratedClass->GetPropertyInstance<FAnimNode_UseCachedPose>(DefaultObject, Chain.InnerUse))
		{
			const FStructProperty* InnerTarget = CompiledGraph.GetLinkedProperty(InnerNode->LinkToCachingNode);
			Test.TestTrue(TEXT("Inner Use Cached Pose links to the Save node it references"), InnerTarget == LeafSaveProperty);
			Test.TestFalse(TEXT("Inner Use Cached Pose does not link back to its own Save node"), InnerTarget == OwnerSaveProperty);
		}
		else
		{
			Test.AddError(TEXT("Inner Use Cached Pose was not compiled"));
		}

		if (const FAnimNode_UseCachedPose* OuterNode = GeneratedClass->GetPropertyInstance<FAnimNode_UseCachedPose>(DefaultObject, Chain.OuterUse))
		{
			Test.TestTrue(TEXT("Outer Use Cached Pose links to the Save node it references"), CompiledGraph.GetLinkedProperty(OuterNode->LinkToCachingNode) == OwnerSaveProperty);
		}
		else
		{
			Test.AddError(TEXT("Outer Use Cached Pose was not compiled"));
		}

		const TArray<FString> Cycle = CompiledGraph.FindCycle();
		Test.TestTrue(FString::Printf(TEXT("Compiled pose links are acyclic (found: %s)"), *FString::Join(Cycle, TEXT(" -> "))), Cycle.IsEmpty());

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimGraphCachedPoseUniqueNamesTest, "Animation.AnimGraph.CachedPose.UniqueNamesCompileToAuthoredLinks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAnimGraphCachedPoseUniqueNamesTest::RunTest(const FString& Parameters)
{
	return UE::AnimGraph::CachedPoseTests::CompileAndVerifyLinks(*this, TEXT("CachedPoseUniqueNames"), TEXT("LeafPose"), TEXT("OwnerPose"), false);
}

// Two Save Cached Pose nodes sharing a CacheName, with a Use Cached Pose inside one of them. Assets authored
// before the unique-name guard still carry this layout. The compiler must not turn it into a self-referential
// pose link: that is the circular link FPoseLink::Evaluate asserts on, and a stack overflow where DO_CHECK is off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimGraphCachedPoseDuplicateNamesCircularLinkTest, "Animation.AnimGraph.CachedPose.DuplicateNamesDoNotCreateCircularLink", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAnimGraphCachedPoseDuplicateNamesCircularLinkTest::RunTest(const FString& Parameters)
{
	return UE::AnimGraph::CachedPoseTests::CompileAndVerifyLinks(*this, TEXT("CachedPoseDuplicateNamesCircular"), TEXT("SharedPose"), TEXT("SharedPose"), true);
}

// Same layout with the other Save node winning the name lookup: the outer Use Cached Pose is silently re-pointed
// past the Save node it was authored against.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimGraphCachedPoseDuplicateNamesRewireTest, "Animation.AnimGraph.CachedPose.DuplicateNamesDoNotRewireUseNodes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAnimGraphCachedPoseDuplicateNamesRewireTest::RunTest(const FString& Parameters)
{
	return UE::AnimGraph::CachedPoseTests::CompileAndVerifyLinks(*this, TEXT("CachedPoseDuplicateNamesRewire"), TEXT("SharedPose"), TEXT("SharedPose"), false);
}

// Drives the circular graph through a real update and evaluation. The Save Cached Pose node has to break the
// recursion itself: the pose link check that reports it in editor builds is compiled out of shipping.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimGraphCachedPoseCircularLinkEvaluationTest, "Animation.AnimGraph.CachedPose.CircularLinkEvaluatesWithoutRecursing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAnimGraphCachedPoseCircularLinkEvaluationTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimGraph::CachedPoseTests;

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP"));
	if (!TestNotNull(TEXT("Engine tutorial skeletal mesh loaded"), SkeletalMesh))
	{
		return false;
	}

	FTempAnimBlueprint TempBlueprint(TEXT("CachedPoseCircularEvaluation"));
	UAnimBlueprint* Blueprint = TempBlueprint.Blueprint;
	if (!TestNotNull(TEXT("Anim blueprint created"), Blueprint))
	{
		return false;
	}
	Blueprint->bIsTemplate = false;
	Blueprint->TargetSkeleton = SkeletalMesh->GetSkeleton();

	UEdGraph* AnimGraph = FindAnimGraph(*Blueprint);
	if (!TestNotNull(TEXT("Anim graph exists"), AnimGraph))
	{
		return false;
	}

	FCachedPoseChain Chain;
	if (!TestTrue(TEXT("Cached pose chain built"), Chain.Build(*AnimGraph, TEXT("SharedPose"), TEXT("SharedPose"), true)))
	{
		return false;
	}

	FCompilerResultsLog Log;
	Log.bSilentMode = true;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection, &Log);

	UAnimBlueprintGeneratedClass* GeneratedClass = Cast<UAnimBlueprintGeneratedClass>(Blueprint->GeneratedClass);
	if (!TestNotNull(TEXT("Generated class"), GeneratedClass))
	{
		return false;
	}

	if (Log.NumErrors > 0 || FCompiledPoseGraph(*GeneratedClass).FindCycle().IsEmpty())
	{
		AddInfo(TEXT("The compiler no longer produces a circular cached pose link, so there is nothing to evaluate"));
		return true;
	}

	// The guards report through ensureMsgf. The handled-ensure report is a heading, an empty line and the
	// message plus callstack, all at Error verbosity, so silence each of those shapes for this test only.
	AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT(""), EAutomationExpectedErrorFlags::Exact, -1);
	AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Circular cached pose 'SharedPose'"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);

	int32 NumCircularPoseEnsures = 0;
	const FDelegateHandle EnsureHandle = FCoreDelegates::OnEnsureFailed.AddLambda(
		[&NumCircularPoseEnsures](const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, const TCHAR* Msg, const TCHAR* CombinedErrorMsg)
		{
			if (FCString::Strstr(Msg, TEXT("Circular cached pose 'SharedPose'")) != nullptr)
			{
				++NumCircularPoseEnsures;
			}
		});

	FPreviewScene PreviewScene;
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage());
	Component->SetSkeletalMesh(SkeletalMesh);
	PreviewScene.AddComponent(Component, FTransform::Identity);
	Component->SetAnimInstanceClass(GeneratedClass);

	// Outside a tick there is no completion handle, so this evaluates synchronously on this thread
	Component->TickAnimation(0.0f, false);
	Component->RefreshBoneTransforms();

	FCoreDelegates::OnEnsureFailed.Remove(EnsureHandle);

	UAnimInstance* AnimInstance = Component->GetAnimInstance();
	TestNotNull(TEXT("Anim instance created"), AnimInstance);
	TestTrue(TEXT("Anim instance uses the compiled class"), AnimInstance && AnimInstance->GetClass() == GeneratedClass);
	TestTrue(TEXT("Save Cached Pose reported the re-entrant update and evaluation"), NumCircularPoseEnsures >= 1);

	PreviewScene.RemoveComponent(Component);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
