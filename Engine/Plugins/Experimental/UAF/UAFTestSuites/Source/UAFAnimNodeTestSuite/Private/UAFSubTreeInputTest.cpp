// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "BindableValue/UAFBindableTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAFAssetParameterOverrideEditorTestUtils.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::AnimNode::Tests
{
	namespace SubTreeInput
	{
		// The node tree that sub tree input InName of InBindings holds, or null when there is no such sub tree input.
		static const FUAFAnimTreeNodeDesc* FindTreeNode(const FUAFAssetParameterBindings& InBindings, FName InName)
		{
			const FUAFAnimNodeDescEx* SubTree = InBindings.FindSubTree(InName);
			return SubTree != nullptr && SubTree->IsValid() ? SubTree->Get().GetPtr<FUAFAnimTreeNodeDesc>() : nullptr;
		}

		// The constant of sub tree input InName of InBindings, or null when there is no such sub tree input.
		static const FUAFSubTreeInput* FindConstant(const FUAFAssetParameterBindings& InBindings, FName InName)
		{
			TValueOrError<FBindableStruct*, EPropertyBagResult> Entry = InBindings.Bindings.GetValueStruct<FBindableStruct>(InName);
			return Entry.HasValue() ? Entry.GetValue()->GetConstantValue().GetPtr<FUAFSubTreeInput>() : nullptr;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubTreeInput_MakeUniqueForEditCopiesOnlyASharedSubTree, "Animation.AnimNext.Editor.SubTreeInput.MakeUniqueForEditCopiesOnlyASharedSubTree", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSubTreeInput_MakeUniqueForEditCopiesOnlyASharedSubTree::RunTest(const FString& InParameters)
	{
		FUAFSharedAnimNodeDescEx Edited;
		Edited.Set(FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(), {}));
		const TSharedPtr<const FUAFAnimNodeDescEx> OldSubTree = Edited.GetShared();

		// Holder stands in for a running instance that holds the node.
		const FUAFSharedAnimNodeDescEx Holder = Edited;

		FUAFAnimNodeDescEx& Unique = Edited.MakeUniqueForEdit();
		TestTrue(TEXT("A shared node is copied"), Edited.GetShared() != OldSubTree);
		TestTrue(TEXT("The copy has the node's content"), FUAFAnimNodeDescEx::StaticStruct()->CompareScriptStruct(&Unique, OldSubTree.Get(), PPF_None));

		Unique.AddModifier(TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>());
		TestTrue(TEXT("A holder keeps the old node"), Holder.GetShared() == OldSubTree);
		TestEqual(TEXT("The old node is unchanged"), OldSubTree->GetModifiers().Num(), 0);

		TestTrue(TEXT("A node that the struct holds alone is not copied again"), &Edited.MakeUniqueForEdit() == &Unique);

		FUAFSharedAnimNodeDescEx Unset;
		Unset.MakeUniqueForEdit();
		TestTrue(TEXT("An unset node gets a node to edit"), Unset.GetShared().IsValid());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubTreeInput_RefreshParameterBindingsInKeepsAnUpToDateSubTree, "Animation.AnimNext.Editor.SubTreeInput.RefreshParameterBindingsInKeepsAnUpToDateSubTree", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSubTreeInput_RefreshParameterBindingsInKeepsAnUpToDateSubTree::RunTest(const FString& InParameters)
	{
		using AssetParameterOverride::FFixture;

		UUAFAnimTree* InnerTree = FFixture::CreateAsset<UUAFAnimTree>({ { TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter } });
		UUAFAnimTree* PoseTree = FFixture::CreateAsset<UUAFAnimTree>({ { TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() } });
		UUAFAnimTree* Owner = FFixture::CreateAsset<UUAFAnimTree>({});

		FUAFAnimTreeNodeDesc Inner;
		Inner.AnimTree = InnerTree;
		Inner.Parameters.Refresh(InnerTree);

		FUAFAnimTreeNodeDesc Outer;
		Outer.AnimTree = PoseTree;
		Outer.Parameters.Refresh(PoseTree);
		if (!TestTrue(TEXT("The outer node has a sub tree input"), Outer.Parameters.SetSubTreeInput(TEXT("Input"), TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(Inner))))
		{
			return false;
		}
		Owner->NodeDesc = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(Outer), {});

		// The first refresh may still bring other data up to date, so only the second refresh must find nothing to do.
		RefreshParameterBindingsIn(*Owner);

		const FUAFAnimTreeNodeDesc* StoredOuter = Owner->NodeDesc.Get().GetPtr<FUAFAnimTreeNodeDesc>();
		const FUAFSubTreeInput* Constant = StoredOuter != nullptr ? SubTreeInput::FindConstant(StoredOuter->Parameters, TEXT("Input")) : nullptr;
		if (!TestNotNull(TEXT("The owner holds the sub tree input"), Constant))
		{
			return false;
		}
		const TSharedPtr<const FUAFAnimNodeDescEx> OldSubTree = Constant->GetSharedSubTree();

		TestFalse(TEXT("A refresh with nothing to change reports no change"), RefreshParameterBindingsIn(*Owner));

		StoredOuter = Owner->NodeDesc.Get().GetPtr<FUAFAnimTreeNodeDesc>();
		Constant = StoredOuter != nullptr ? SubTreeInput::FindConstant(StoredOuter->Parameters, TEXT("Input")) : nullptr;
		TestTrue(TEXT("A refresh with nothing to change keeps the node"), Constant != nullptr && Constant->GetSharedSubTree() == OldSubTree);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubTreeInput_RefreshParameterBindingsInReplacesTheSubTree, "Animation.AnimNext.Editor.SubTreeInput.RefreshParameterBindingsInReplacesTheSubTree", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSubTreeInput_RefreshParameterBindingsInReplacesTheSubTree::RunTest(const FString& InParameters)
	{
		using AssetParameterOverride::FFixture;

		// The tree inside the sub tree has a Speed parameter that the node playing it doesn't mirror yet.
		UUAFAnimTree* InnerTree = FFixture::CreateAsset<UUAFAnimTree>({ { TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter } });
		UUAFAnimTree* PoseTree = FFixture::CreateAsset<UUAFAnimTree>({ { TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() } });
		UUAFAnimTree* Owner = FFixture::CreateAsset<UUAFAnimTree>({});

		FUAFAnimTreeNodeDesc Inner;
		Inner.AnimTree = InnerTree;

		FUAFAnimTreeNodeDesc Outer;
		Outer.AnimTree = PoseTree;
		Outer.Parameters.Refresh(PoseTree);
		if (!TestTrue(TEXT("The outer node has a sub tree input"), Outer.Parameters.SetSubTreeInput(TEXT("Input"), TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(Inner))))
		{
			return false;
		}
		Owner->NodeDesc = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(Outer), {});

		const FUAFAnimTreeNodeDesc* StoredOuter = Owner->NodeDesc.Get().GetPtr<FUAFAnimTreeNodeDesc>();
		const FUAFSubTreeInput* Constant = StoredOuter != nullptr ? SubTreeInput::FindConstant(StoredOuter->Parameters, TEXT("Input")) : nullptr;
		if (!TestNotNull(TEXT("The owner holds the sub tree input"), Constant))
		{
			return false;
		}

		// Holder stands in for a running instance that holds the node.
		const FUAFSubTreeInput Holder = *Constant;

		TestTrue(TEXT("The refresh reports a change"), RefreshParameterBindingsIn(*Owner));

		StoredOuter = Owner->NodeDesc.Get().GetPtr<FUAFAnimTreeNodeDesc>();
		const FUAFAnimTreeNodeDesc* RefreshedInner = StoredOuter != nullptr ? SubTreeInput::FindTreeNode(StoredOuter->Parameters, TEXT("Input")) : nullptr;
		if (!TestNotNull(TEXT("The owner still holds the inner node"), RefreshedInner))
		{
			return false;
		}
		TestNotNull(TEXT("The refresh mirrors the inner tree's parameter"), RefreshedInner->Parameters.Bindings.FindPropertyDescByName(TEXT("Speed")));

		const FUAFAnimTreeNodeDesc* HeldInner = Holder.GetSubTree().Get().GetPtr<FUAFAnimTreeNodeDesc>();
		TestTrue(TEXT("A holder keeps the node from before the refresh"), HeldInner != nullptr && HeldInner->Parameters.Bindings.FindPropertyDescByName(TEXT("Speed")) == nullptr);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
