// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"

#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "AnimNodes/UAFLayerStackAnimNode.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Internationalization/Text.h"
#include "Layers/UAFExternalPoseProvider.h"
#include "Layers/UAFLayer.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/UAFModifierTreeNode.h"
#include "UAF/AnimNodes/UAFWritePoseToCacheNode.h"
#include "UAFLayerStack.h"
#include "UAFLayerStack_EditorData.h"
#include "UAFLayerStackFactory.h"
#include "UAFTestsUtilities.h"
#include "UncookedOnlyUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Variables/UAFInputVariableReference.h"

namespace UE::UAF::Tests
{

// Stack modifiers wrap the output pose of a whole layer stack.
// The editor data owns the authored list, and each compile writes it into the runtime StackModifierChain.
// Editor only: a commandlet has a GEditor but no transaction buffer.
TEST_CLASS_WITH_FLAGS(FUAFLayerStackModifierEditorDataTests, "Animation.UAF.Layering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TStrongObjectPtr<UUAFLayerStack> LayerStack;
	UUAFLayerStack_EditorData* EditorData = nullptr;

	BEFORE_EACH()
	{
		ASSERT_THAT(IsNotNull(GEditor));
		ASSERT_THAT(IsNotNull(GEditor->Trans));

		LayerStack = TStrongObjectPtr<UUAFLayerStack>(Cast<UUAFLayerStack>(UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFLayerStackFactory>(GetTransientPackage()), UUAFLayerStack::StaticClass(),
			*FString::Printf(TEXT("LayerStackModifierTest_%s"), *FGuid::NewGuid().ToString()))));
		ASSERT_THAT(IsTrue(LayerStack.IsValid()));

		EditorData = Cast<UUAFLayerStack_EditorData>(UncookedOnly::FUtils::GetEditorData(LayerStack.Get()));
		ASSERT_THAT(IsNotNull(EditorData));
		ASSERT_THAT(IsTrue(EditorData->GetStackModifiers().IsEmpty()));
	}

	AFTER_EACH()
	{
		// Runs even when BEFORE_EACH failed its GEditor assertion.
		if (GEditor != nullptr && GEditor->Trans != nullptr)
		{
			// The transactions recorded here root the test asset, and the buffer cannot drop the entries of one object.
			GEditor->ResetTransaction(FText::FromString(TEXT("UAF layer stack modifier test")));
		}

		// The factory makes the asset standalone, which would keep it alive for the rest of the session.
		if (LayerStack.IsValid())
		{
			LayerStack->ClearFlags(RF_Standalone);
		}
		EditorData = nullptr;
		LayerStack.Reset();
	}

	FString TopTransactionTitle() const
	{
		const int32 QueueLength = GEditor->Trans->GetQueueLength();
		const FTransaction* Transaction = QueueLength > 0 ? GEditor->Trans->GetTransaction(QueueLength - 1) : nullptr;
		// The source string, so the assertions hold under a culture that translates the titles.
		return Transaction != nullptr ? FTextInspector::GetSourceStringRef(Transaction->GetTitle()) : FString();
	}

	const UScriptStruct* GetStackModifierType(int32 Index) const
	{
		const TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>& Modifiers = EditorData->GetStackModifiers();
		return Modifiers.IsValidIndex(Index) ? Modifiers[Index].GetScriptStruct() : nullptr;
	}

	// Adds a Write Pose To Cache modifier at index 0 and a Modifier Tree modifier at index 1.
	void AddTwoStackModifiers()
	{
		ASSERT_THAT(AreEqual(0, EditorData->AddStackModifier(FUAFWritePoseToCacheNodeDesc::StaticStruct())));
		ASSERT_THAT(AreEqual(1, EditorData->AddStackModifier(FUAFModifierTreeNodeDesc::StaticStruct())));
	}

	TEST_METHOD(AddStackModifier_RefusesBaseAndNonModifierStructs)
	{
		const int32 QueueLength = GEditor->Trans->GetQueueLength();

		ASSERT_THAT(AreEqual(int32(INDEX_NONE), EditorData->AddStackModifier(FUAFModifierAnimNodeDesc::StaticStruct()), TEXT("The abstract modifier base is not a modifier an author can use")));
		ASSERT_THAT(AreEqual(int32(INDEX_NONE), EditorData->AddStackModifier(TBaseStructure<FVector>::Get()), TEXT("A struct that is not a modifier must be refused")));

		ASSERT_THAT(IsTrue(EditorData->GetStackModifiers().IsEmpty()));
		ASSERT_THAT(AreEqual(QueueLength, GEditor->Trans->GetQueueLength(), TEXT("A refused add must not record a transaction")));
	}

	TEST_METHOD(AddStackModifier_IsOneUndoStep)
	{
		ASSERT_THAT(AreEqual(0, EditorData->AddStackModifier(FUAFModifierTreeNodeDesc::StaticStruct())));
		ASSERT_THAT(IsTrue(GetStackModifierType(0) == FUAFModifierTreeNodeDesc::StaticStruct()));
		ASSERT_THAT(AreEqual(FString(TEXT("Add Stack Modifier")), TopTransactionTitle(), TEXT("Adding a stack modifier is one undo step")));

		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsTrue(EditorData->GetStackModifiers().IsEmpty(), TEXT("Undo must remove the added modifier")));

		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(IsTrue(GetStackModifierType(0) == FUAFModifierTreeNodeDesc::StaticStruct(), TEXT("Redo must add the modifier again")));
	}

	TEST_METHOD(MoveStackModifierUp_OnFirstIsNotAnEdit)
	{
		AddTwoStackModifiers();
		const int32 QueueLength = GEditor->Trans->GetQueueLength();

		EditorData->MoveStackModifierUp(0);

		ASSERT_THAT(IsTrue(GetStackModifierType(0) == FUAFWritePoseToCacheNodeDesc::StaticStruct()));
		ASSERT_THAT(IsTrue(GetStackModifierType(1) == FUAFModifierTreeNodeDesc::StaticStruct()));
		ASSERT_THAT(AreEqual(QueueLength, GEditor->Trans->GetQueueLength(), TEXT("Moving the first modifier up must not record a transaction")));
	}

	TEST_METHOD(MoveStackModifierDown_OnLastIsNotAnEdit)
	{
		AddTwoStackModifiers();
		const int32 QueueLength = GEditor->Trans->GetQueueLength();

		EditorData->MoveStackModifierDown(1);

		ASSERT_THAT(IsTrue(GetStackModifierType(0) == FUAFWritePoseToCacheNodeDesc::StaticStruct()));
		ASSERT_THAT(IsTrue(GetStackModifierType(1) == FUAFModifierTreeNodeDesc::StaticStruct()));
		ASSERT_THAT(AreEqual(QueueLength, GEditor->Trans->GetQueueLength(), TEXT("Moving the last modifier down must not record a transaction")));
	}

	TEST_METHOD(MoveStackModifierUp_SwapsWithThePreviousModifier)
	{
		AddTwoStackModifiers();

		EditorData->MoveStackModifierUp(1);

		ASSERT_THAT(IsTrue(GetStackModifierType(0) == FUAFModifierTreeNodeDesc::StaticStruct()));
		ASSERT_THAT(IsTrue(GetStackModifierType(1) == FUAFWritePoseToCacheNodeDesc::StaticStruct()));
		ASSERT_THAT(AreEqual(FString(TEXT("Move Stack Modifier Up")), TopTransactionTitle(), TEXT("Moving a stack modifier is one undo step")));
	}

	TEST_METHOD(RemoveStackModifier_InvalidIndexIsNotAnEdit)
	{
		AddTwoStackModifiers();
		const int32 QueueLength = GEditor->Trans->GetQueueLength();

		EditorData->RemoveStackModifier(2);
		EditorData->RemoveStackModifier(INDEX_NONE);

		ASSERT_THAT(AreEqual(2, EditorData->GetStackModifiers().Num()));
		ASSERT_THAT(AreEqual(QueueLength, GEditor->Trans->GetQueueLength(), TEXT("Removing an out of range index must not record a transaction")));
	}

	// The base layer of a new layer stack has no content, so a compile writes no AnimNode data.
	// An External Pose base layer compiles to a Use External Pose node.
	// The base layer is private to the editor data, so the test reaches it through reflection.
	void GiveBaseLayerAnimNodeContent()
	{
		const FObjectProperty* BaseLayerProperty = CastField<FObjectProperty>(UUAFLayerStack_EditorData::StaticClass()->FindPropertyByName(TEXT("BaseLayer")));
		ASSERT_THAT(IsNotNull(BaseLayerProperty));
		UUAFLayer* BaseLayer = Cast<UUAFLayer>(BaseLayerProperty->GetObjectPropertyValue_InContainer(EditorData));
		ASSERT_THAT(IsNotNull(BaseLayer));

		TInstancedStruct<FUAFLayerContentProviderBase> Provider;
		Provider.InitializeAsScriptStruct(FUAFExternalPoseProvider::StaticStruct());
		const FProperty* ExternalPoseProperty = FUAFExternalPoseProvider::StaticStruct()->FindPropertyByName(TEXT("ExternalPose"));
		ASSERT_THAT(IsNotNull(ExternalPoseProperty));
		*ExternalPoseProperty->ContainerPtrToValuePtr<FUAFInputVariableReference>(Provider.GetMutableMemory()) = FUAFRunAnimNodeData::GetInputPoseVariableReference();
		BaseLayer->SetLayerContentProvider(Provider);
	}

	// Each edit recompiles the layer stack, so the runtime chain follows the authored list.
	TEST_METHOD(AnimNodeDesc_StackModifiersWrapTheLayerStackInAuthoredOrder)
	{
		GiveBaseLayerAnimNodeContent();
		AddTwoStackModifiers();

		const Layering::FUAFLayerConfig& LayerConfig = LayerStack->AnimNodeLayerConfig;
		ASSERT_THAT(IsTrue(LayerConfig.BaseNodeDesc.IsValid(), TEXT("An External Pose base layer must compile to AnimNode data")));
		ASSERT_THAT(IsTrue(LayerConfig.HasStackModifiers(), TEXT("A compile must write the stack modifiers into the runtime chain")));

		const TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>& ChainModifiers = LayerConfig.StackModifierChain.GetModifiers();
		ASSERT_THAT(AreEqual(2, ChainModifiers.Num()));
		ASSERT_THAT(IsTrue(ChainModifiers[0].GetScriptStruct() == FUAFWritePoseToCacheNodeDesc::StaticStruct(), TEXT("Index 0 wraps the layer stack output")));
		ASSERT_THAT(IsTrue(ChainModifiers[1].GetScriptStruct() == FUAFModifierTreeNodeDesc::StaticStruct(), TEXT("Index 1 wraps index 0")));
		ASSERT_THAT(IsTrue(LayerConfig.StackModifierChain.GetBase().GetScriptStruct() == Layering::FUAFLayerHostDesc::StaticStruct(), TEXT("The chain wraps the layers of the stack")));
	}

	TEST_METHOD(AnimNodeDesc_RemovingLastStackModifierClearsTheChain)
	{
		GiveBaseLayerAnimNodeContent();
		AddTwoStackModifiers();
		ASSERT_THAT(IsTrue(LayerStack->AnimNodeLayerConfig.HasStackModifiers()));

		EditorData->RemoveStackModifier(1);
		EditorData->RemoveStackModifier(0);

		ASSERT_THAT(IsTrue(EditorData->GetStackModifiers().IsEmpty()));
		ASSERT_THAT(IsFalse(LayerStack->AnimNodeLayerConfig.HasStackModifiers(), TEXT("A stack with no modifiers must keep the flat layer hierarchy")));
	}
};

}

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
