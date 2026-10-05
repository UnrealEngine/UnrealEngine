// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeTest.h"
#include "StateTreeTestBase.h"
#include "StateTreeTestTypes.h"

#include "PropertyBindingPath.h"
#include "PropertyBindingTypes.h"
#include "StateTreeBindingQuery.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorResult.h"
#include "StateTreeState.h"
#include "UObject/Object.h"
#include "UObject/UnrealType.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::StateTree::Tests
{

namespace
{

const FProperty* FindProperty(const UStruct& InStruct, const FName InName)
{
	return InStruct.FindPropertyByName(InName);
}

} // namespace

struct FStateTreeTest_BindingQuery_PropertyCompatibility : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		using namespace UE::PropertyBinding;

		const UStruct& Data = *FTestTask_PrintValueInstanceData::StaticStruct();
		const FProperty* Int = FindProperty(Data, TEXT("Value"));
		const FProperty* OutputInt = FindProperty(Data, TEXT("OutputValue"));
		const FProperty* IntArray = FindProperty(Data, TEXT("ArrayValue"));
		const FProperty* Enum = FindProperty(Data, TEXT("EnterStateRunStatus"));

		AITEST_NOT_NULL(TEXT("Value should exist"), Int);
		AITEST_NOT_NULL(TEXT("OutputValue should exist"), OutputInt);
		AITEST_NOT_NULL(TEXT("ArrayValue should exist"), IntArray);
		AITEST_NOT_NULL(TEXT("EnterStateRunStatus should exist"), Enum);

		auto Compatibility = [](const FProperty* InSource, const FProperty* InTarget)
		{
			return Editor::Bindings::GetPropertyCompatibility(*InSource, *InTarget, nullptr, nullptr);
		};

		AITEST_TRUE(TEXT("An int should be exactly compatible with an int"),
			Compatibility(Int, OutputInt) == EPropertyCompatibility::Compatible);

		AITEST_TRUE(TEXT("An int should not be compatible with an array of ints"),
			Compatibility(Int, IntArray) == EPropertyCompatibility::Incompatible);

		AITEST_TRUE(TEXT("An enum should be promotable to an int, not exactly compatible"),
			Compatibility(Enum, Int) == EPropertyCompatibility::Promotable);

		AITEST_TRUE(TEXT("An int should not be compatible with an enum, which takes only the same enum"),
			Compatibility(Int, Enum) == EPropertyCompatibility::Incompatible);

		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingQuery_PropertyCompatibility, "System.StateTree.BindingQuery.PropertyCompatibility");

struct FStateTreeTest_BindingQuery_OutputPropertyCompatibility : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		using namespace UE::PropertyBinding;

		const UStruct& Data = *FTestTask_OutputBindingsTaskInstanceData::StaticStruct();
		const FProperty* OutputInt = FindProperty(Data, TEXT("OutputInt"));
		const FProperty* InputIntA = FindProperty(Data, TEXT("InputIntA"));
		const FProperty* OutputWrapper = FindProperty(Data, TEXT("OutputIntWrapper"));

		AITEST_NOT_NULL(TEXT("OutputInt should exist"), OutputInt);
		AITEST_NOT_NULL(TEXT("InputIntA should exist"), InputIntA);
		AITEST_NOT_NULL(TEXT("OutputIntWrapper should exist"), OutputWrapper);

		AITEST_TRUE(TEXT("An int output should be compatible with an int destination"),
			Editor::Bindings::GetOutputPropertyCompatibility(*OutputInt, *InputIntA) == EPropertyCompatibility::Compatible);

		AITEST_TRUE(TEXT("A struct output should not be compatible with an int destination"),
			Editor::Bindings::GetOutputPropertyCompatibility(*OutputWrapper, *InputIntA) == EPropertyCompatibility::Incompatible);

		const FProperty* IntArray = FindProperty(*FTestTask_PrintValueInstanceData::StaticStruct(), TEXT("ArrayValue"));
		AITEST_NOT_NULL(TEXT("ArrayValue should exist"), IntArray);
		AITEST_TRUE(TEXT("An int output should not be compatible with an array destination"),
			Editor::Bindings::GetOutputPropertyCompatibility(*OutputInt, *IntArray) == EPropertyCompatibility::Incompatible);

		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingQuery_OutputPropertyCompatibility, "System.StateTree.BindingQuery.OutputPropertyCompatibility");

struct FStateTreeTest_BindingQuery_StructCompatibility : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		const UStruct& Data = *FTestTask_OutputBindingsTaskInstanceData::StaticStruct();
		const FProperty* Wrapper = FindProperty(Data, TEXT("OutputIntWrapper"));
		const FProperty* Int = FindProperty(Data, TEXT("OutputInt"));

		AITEST_NOT_NULL(TEXT("OutputIntWrapper should exist"), Wrapper);
		AITEST_NOT_NULL(TEXT("OutputInt should exist"), Int);

		AITEST_TRUE(TEXT("A struct should be compatible with a property of that struct"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(FIntWrapper::StaticStruct(), Wrapper));

		AITEST_FALSE(TEXT("A struct should not be compatible with a property of another struct"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(FTestTask_PrintValueInstanceData::StaticStruct(), Wrapper));

		AITEST_FALSE(TEXT("A struct should not be compatible with an int property"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(FIntWrapper::StaticStruct(), Int));

		AITEST_FALSE(TEXT("A null struct should not be compatible with anything"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(nullptr, Wrapper));

		const FObjectProperty* Object = FindFProperty<FObjectProperty>(UStateTreeTest_PropertyObject::StaticClass(), FName("InstancedObject"));
		AITEST_NOT_NULL(TEXT("InstancedObject should be an object property"), Object);

		AITEST_TRUE(TEXT("An object property accepts its exact class"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(UStateTreeTest_PropertyObjectInstanced::StaticClass(), Object));

		AITEST_TRUE(TEXT("An object property accepts a derived source class"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(UStateTreeTest_PropertyObjectInstancedWithB::StaticClass(), Object));

		AITEST_FALSE(TEXT("An object property rejects a source superclass"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(UObject::StaticClass(), Object));

		AITEST_FALSE(TEXT("An object property rejects an unrelated source class"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(UStateTreeTest_PropertyObject2::StaticClass(), Object));

		AITEST_FALSE(TEXT("An object property rejects a null source class"),
			UE::PropertyBinding::IsStructCompatibleWithProperty(nullptr, Object));

		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingQuery_StructCompatibility, "System.StateTree.BindingQuery.StructCompatibility");

struct FStateTreeTest_BindingQuery_CanBeBindingTarget : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData& EditorData = *Cast<UStateTreeEditorData>(StateTree.EditorData);

		UStateTreeState* State = EditorData.K2_AddSubTree(FName("State"), EStateTreeStateType::State);
		AITEST_NOT_NULL(TEXT("State should be added"), State);

		const FGuid TaskID = State->K2_AddTask(FTestTask_PrintValue::StaticStruct());
		AITEST_TRUE(TEXT("Task should be added"), TaskID.IsValid());

		auto CanBind = [&EditorData](const FGuid InOwnerID, const FName InPropertyName)
		{
			return Editor::Bindings::CanBeBindingTarget(EditorData, FPropertyBindingPath(InOwnerID, InPropertyName)).bSuccess;
		};

		AITEST_TRUE(TEXT("A Parameter property should be a binding target"), CanBind(TaskID, TEXT("Value")));
		AITEST_TRUE(TEXT("An Output property should be a binding target"), CanBind(TaskID, TEXT("OutputValue")));

		AITEST_FALSE(TEXT("A property that does not exist should not be a binding target"),
			CanBind(TaskID, TEXT("NoSuchProperty")));

		const FStateTreeEditorResult Refused = Editor::Bindings::CanBeBindingTarget(EditorData, FPropertyBindingPath(FGuid(), TEXT("Value")));
		AITEST_FALSE(TEXT("An unresolvable owner should fail"), Refused.bSuccess);
		AITEST_TRUE(TEXT("A refusal should carry a message"), Refused.Messages.Num() > 0);

		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingQuery_CanBeBindingTarget, "System.StateTree.BindingQuery.CanBeBindingTarget");

} // namespace UE::StateTree::Tests

UE_ENABLE_OPTIMIZATION_SHIP
