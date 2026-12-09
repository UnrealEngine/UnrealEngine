// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests of a variable replace on the bindings inside a Sub Tree Input that a State Tree's Anim Tree node holds.
// The sub tree is authored as the details panel authors it, through the Anim Tree node's parameter bindings.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "UAFStateTreeChooserHarness.h"

#include "CQTest.h"

#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNextStateTree.h"
#include "AnimNextStateTreeFactory.h"
#include "AnimNextTest.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Factories/Factory.h"
#include "ObjectTools.h"
#include "Param/ParamType.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "StructUtils/InstancedStruct.h"
#include "Tasks/UAFAnimationTask.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFBlendByBoolNode.h"
#include "UAFTestBlueprintLibrary.h"
#include "UAFTestsUtilities.h"
#include "UncookedOnlyUtils.h"
#include "Variables/AnimNextSoftVariableReference.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Coverage::StateTreeSubTreeInputReplace
{
	using namespace UE::UAF::Coverage::StateTreeChooserHarness;

	inline FName InputName()
	{
		static const FName Name(TEXT("Input"));
		return Name;
	}

	// A Blend By Bool whose BoolValue reads InVariable of InOwner, playing InTrueNode when the value is true.
	inline TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> MakeBlendByBoolDesc(const UObject* InOwner, FName InVariable, const UE::UAF::FUAFAnimNodeDescEx& InTrueNode)
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = FAnimNextVariableReference::FromName(InVariable, InOwner);

		// Descs are created through their UScriptStruct, so their vtables never need to link here.
		TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> DescStruct;
		DescStruct.InitializeAsScriptStruct(UE::UAF::FUAFBlendByBoolNodeDesc::StaticStruct());
		UE::UAF::FUAFBlendByBoolNodeDesc& Desc = DescStruct.GetMutable<UE::UAF::FUAFBlendByBoolNodeDesc>();
		Desc.BoolValue.SetBinding(Binding);
		Desc.TrueNode = InTrueNode;
		return DescStruct;
	}

	// The variables that the two BoolValue bindings in InSubTree read: the outer Blend By Bool's, then its True node's.
	inline TPair<FName, FName> GetBoundVariables(const UE::UAF::FUAFAnimNodeDescEx& InSubTree)
	{
		auto GetBound = [](const UE::UAF::FUAFBlendByBoolNodeDesc* InDesc) -> FName
		{
			const FUAFPropertyBinding* Binding = InDesc != nullptr ? InDesc->BoolValue.GetBinding() : nullptr;
			return Binding != nullptr ? Binding->SourceVariable.GetName() : NAME_None;
		};

		const UE::UAF::FUAFBlendByBoolNodeDesc* Outer = InSubTree.GetBase().GetPtr<UE::UAF::FUAFBlendByBoolNodeDesc>();
		const UE::UAF::FUAFBlendByBoolNodeDesc* Inner = Outer != nullptr ? Outer->TrueNode.GetBase().GetPtr<UE::UAF::FUAFBlendByBoolNodeDesc>() : nullptr;
		return { GetBound(Outer), GetBound(Inner) };
	}
}

TEST_CLASS(FUAFStateTreeSubTreeInputReplaceTests, "Animation.UAF.StateTree.SubTreeInputReplace")
{
	TArray<TWeakObjectPtr<UObject>> CreatedAssets;
	UAnimNextStateTree* StateTreeAsset = nullptr;
	UStateTreeState* RootState = nullptr;

	AFTER_EACH()
	{
		UE::UAF::Tests::FUtils::CleanupAfterTests();
		for (int32 Index = CreatedAssets.Num() - 1; Index >= 0; --Index)
		{
			if (UObject* Object = CreatedAssets[Index].Get())
			{
				ObjectTools::DeleteSingleObject(Object, /*bPerformReferenceCheck*/ false);
			}
		}
		CreatedAssets.Reset();
		UE::UAF::Tests::FUtils::CleanupAfterTests();
	}

	template<typename T>
	T* Track(T* InObject)
	{
		if (InObject)
		{
			CreatedAssets.Add(InObject);
		}
		return InObject;
	}

	// The sub tree that the Input of the Anim Tree node in the root state's UAF Animation task holds, or null.
	const UE::UAF::FUAFAnimNodeDescEx* FindAuthoredSubTree() const
	{
		if (RootState == nullptr || RootState->Tasks.IsEmpty())
		{
			return nullptr;
		}

		const FUAFAnimationTask* Task = RootState->Tasks[0].Node.GetPtr<FUAFAnimationTask>();
		const UE::UAF::FUAFAnimTreeNodeDesc* TreeNode = Task != nullptr ? Task->AnimNode.GetBase().GetPtr<UE::UAF::FUAFAnimTreeNodeDesc>() : nullptr;
		return TreeNode != nullptr ? TreeNode->Parameters.FindSubTree(UE::UAF::Coverage::StateTreeSubTreeInputReplace::InputName()) : nullptr;
	}

	// The Input constant itself, so a test can copy it as a running instance does.
	const UE::UAF::FUAFSubTreeInput* FindAuthoredConstant() const
	{
		if (RootState == nullptr || RootState->Tasks.IsEmpty())
		{
			return nullptr;
		}

		const FUAFAnimationTask* Task = RootState->Tasks[0].Node.GetPtr<FUAFAnimationTask>();
		const UE::UAF::FUAFAnimTreeNodeDesc* TreeNode = Task != nullptr ? Task->AnimNode.GetBase().GetPtr<UE::UAF::FUAFAnimTreeNodeDesc>() : nullptr;
		if (TreeNode == nullptr)
		{
			return nullptr;
		}

		TValueOrError<FBindableStruct*, EPropertyBagResult> Entry = TreeNode->Parameters.Bindings.GetValueStruct<FBindableStruct>(UE::UAF::Coverage::StateTreeSubTreeInputReplace::InputName());
		return Entry.HasValue() ? Entry.GetValue()->GetConstantValue().GetPtr<UE::UAF::FUAFSubTreeInput>() : nullptr;
	}

	// A sub tree with two bindings to VarA, one nested in the other, in the Input of an Anim Tree node that a UAF Animation task plays.
	void AuthorStateTree()
	{
		using namespace UE::UAF::Coverage::StateTreeSubTreeInputReplace;

		StateTreeAsset = Track(Cast<UAnimNextStateTree>(UAFTestsUtilities::CreateFactoryObject(
			NewObject<UAnimNextStateTreeFactory>(GetTransientPackage()), UAnimNextStateTree::StaticClass(), TEXT("SubTreeInputReplaceStateTree"))));
		// Static analysis does not know that a failed ASSERT_THAT ends the test, so each pointer check also returns.
		if (StateTreeAsset == nullptr)
		{
			ASSERT_THAT(IsNotNull(StateTreeAsset));
			return;
		}
		ASSERT_THAT(IsTrue(AddVar(StateTreeAsset, TEXT("VarA"), FAnimNextParamType::GetType<bool>(), TEXT("false"))));
		ASSERT_THAT(IsTrue(AddVar(StateTreeAsset, TEXT("VarX"), FAnimNextParamType::GetType<bool>(), TEXT("false"))));

		UStateTreeEditorData* EditorData = StateTreeAsset->StateTree != nullptr ? Cast<UStateTreeEditorData>(StateTreeAsset->StateTree->EditorData) : nullptr;
		if (EditorData == nullptr)
		{
			ASSERT_THAT(IsNotNull(EditorData));
			return;
		}
		RootState = EditorData->SubTrees.Num() > 0 ? EditorData->SubTrees[0].Get() : &EditorData->AddRootState();
		if (RootState == nullptr)
		{
			ASSERT_THAT(IsNotNull(RootState));
			return;
		}

		// The Anim Tree declares the Input sub tree input, so its node gets a pose entry for it.
		UE::UAF::UUAFAnimTree* AnimTree = Track(Cast<UE::UAF::UUAFAnimTree>(UUAFTestBlueprintLibrary::CreateAsset(
			LoadClass<UFactory>(nullptr, TEXT("/Script/UAFAnimNodeEditor.UAFAnimTreeAssetFactory")), NAME_None)));
		if (AnimTree == nullptr)
		{
			ASSERT_THAT(IsNotNull(AnimTree));
			return;
		}
		const FAnimNextParamType SubTreeInputType(FAnimNextParamType::EValueType::Struct, FAnimNextParamType::EContainerType::None, UE::UAF::FUAFSubTreeInput::StaticStruct());
		ASSERT_THAT(IsTrue(AddVar(AnimTree, TEXT("Input"), SubTreeInputType, TEXT(""), EUAFVariableScope::Parameter)));
		UUAFRigVMAssetLibrary::RecompileVM(AnimTree);

		TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> TreeNodeStruct;
		TreeNodeStruct.InitializeAsScriptStruct(UE::UAF::FUAFAnimTreeNodeDesc::StaticStruct());
		UE::UAF::FUAFAnimTreeNodeDesc& TreeNode = TreeNodeStruct.GetMutable<UE::UAF::FUAFAnimTreeNodeDesc>();
		TreeNode.AnimTree = AnimTree;
		TreeNode.Parameters.Refresh(AnimTree);

		const UE::UAF::FUAFAnimNodeDescEx InnerBlend = UE::UAF::FUAFAnimNodeDescEx::Make(MakeBlendByBoolDesc(StateTreeAsset, TEXT("VarA"), UE::UAF::FUAFAnimNodeDescEx()), {});
		ASSERT_THAT(IsTrue(TreeNode.Parameters.SetSubTreeInput(InputName(), MakeBlendByBoolDesc(StateTreeAsset, TEXT("VarA"), InnerBlend))));

		FStateTreeEditorNode& TaskNode = RootState->Tasks.AddDefaulted_GetRef();
		TaskNode.InitializeAs(RootState, FUAFAnimationTask::StaticStruct());
		FUAFAnimationTask& Task = TaskNode.Node.GetMutable<FUAFAnimationTask>();
		Task.AnimNode.SetBase(TreeNodeStruct);
		Task.DefaultTransitionBlend = MakeLinearTransition(0.0f);
	}

	// Replacing VarA with VarX rewrites both bindings inside the authored sub tree.
	// A copy of the constant stands in for a running instance, and keeps the node it held before the replace.
	TEST_METHOD(ReplaceVariable_RewritesBindingsInsideSubTreeInput)
	{
		using namespace UE::UAF::Coverage::StateTreeSubTreeInputReplace;

		AuthorStateTree();

		const UE::UAF::FUAFAnimNodeDescEx* SubTree = FindAuthoredSubTree();
		if (SubTree == nullptr)
		{
			ASSERT_THAT(IsNotNull(SubTree));
			return;
		}
		ASSERT_THAT(IsTrue(GetBoundVariables(*SubTree) == TPair<FName, FName>(TEXT("VarA"), TEXT("VarA"))));

		const UE::UAF::FUAFSubTreeInput* Constant = FindAuthoredConstant();
		if (Constant == nullptr)
		{
			ASSERT_THAT(IsNotNull(Constant));
			return;
		}
		const UE::UAF::FUAFSubTreeInput Holder = *Constant;

		UUAFRigVMAssetEditorData* RigVMEditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData(StateTreeAsset);
		if (RigVMEditorData == nullptr)
		{
			ASSERT_THAT(IsNotNull(RigVMEditorData));
			return;
		}
		const FAnimNextSoftVariableReference Find = FAnimNextSoftVariableReference::FromName(TEXT("VarA"), FSoftObjectPath(StateTreeAsset));
		const FAnimNextSoftVariableReference Replace = FAnimNextSoftVariableReference::FromName(TEXT("VarX"), FSoftObjectPath(StateTreeAsset));
		UE::UAF::UncookedOnly::FUtils::ReplaceVariableReferences(RigVMEditorData, Find, Replace);

		SubTree = FindAuthoredSubTree();
		if (SubTree == nullptr)
		{
			ASSERT_THAT(IsNotNull(SubTree));
			return;
		}
		ASSERT_THAT(IsTrue(GetBoundVariables(*SubTree) == TPair<FName, FName>(TEXT("VarX"), TEXT("VarX"))));

		ASSERT_THAT(IsTrue(GetBoundVariables(Holder.GetSubTree()) == TPair<FName, FName>(TEXT("VarA"), TEXT("VarA"))));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
