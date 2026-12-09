// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"

#include "AlphaBlend.h"
#include "AnimNextStateTree.h"
#include "AnimNextStateTreeFactory.h"
#include "AnimNode/UAFConditions/UAFEnumCompareCondition.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "IDetailPropertyRow.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorNode.h"
#include "StateTreeState.h"
#include "Tasks/UAFAnimationTask.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimNodes/UAFBlendProfileTransitionNode.h"
#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"
#include "UAF/BlendProfile/UAFBlendProfile.h"
#include "UAFBindableResetTestTypes.h"
#include "UAFTestsUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Variables/AnimNextVariableReference.h"

// Reset to Default on bindables in a UAF State Tree node and on UObjects, done through the details row as the reset button does it.
TEST_CLASS(FBindableValueResetToDefaultTests, "Animation.UAF.Editor.BindableValueResetToDefault")
{
	UAnimNextStateTree* Asset = nullptr;
	UStateTreeState* Root = nullptr;
	TStrongObjectPtr<UUAFBindableResetTestObject> TestObject;
	TStrongObjectPtr<UUAFBindableResetTestObject> OtherTestObject;
	TStrongObjectPtr<UUAFBindableResetTestStructsObject> StructsObject;
	TSharedPtr<IPropertyRowGenerator> RowGenerator;

	BEFORE_EACH()
	{
		Asset = Cast<UAnimNextStateTree>(UAFTestsUtilities::CreateFactoryObject(NewObject<UAnimNextStateTreeFactory>(GetTransientPackage()), UAnimNextStateTree::StaticClass()));
		ASSERT_THAT(IsNotNull(Asset));
		ASSERT_THAT(IsNotNull(Asset->StateTree.Get()));

		const UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(Asset->StateTree->EditorData);
		ASSERT_THAT(IsNotNull(EditorData));
		ASSERT_THAT(IsFalse(EditorData->SubTrees.IsEmpty()));
		Root = EditorData->SubTrees[0];
		ASSERT_THAT(IsNotNull(Root));
	}

	AFTER_EACH()
	{
		RowGenerator.Reset();
		TestObject.Reset();
		OtherTestObject.Reset();
		StructsObject.Reset();
	}

	// -------------------------------------------------------------------------
	// Bindables in a UAF State Tree node
	// -------------------------------------------------------------------------

	TEST_METHOD(Transition_UntouchedShowsNoResetOnAnyBindable)
	{
		AddAnimationTask();

		GenerateRows();
		ASSERT_THAT(IsNotNull(FindNode(BlendOptionProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(DurationProperty())));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(BlendOptionProperty())));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(PhaseSyncProperty())));
	}

	TEST_METHOD(TransitionBlendOption_ResetGivesTheTransitionDefault)
	{
		const int32 TaskIndex = AddAnimationTask();

		UEnum* const BlendOptionEnum = StaticEnum<EAlphaBlendOption>();
		ASSERT_THAT(IsTrue(GetSimpleTransition(TaskIndex).BlendOption.GetEnumClass() == BlendOptionEnum));
		GetSimpleTransition(TaskIndex).BlendOption.SetBinding(MakeVariableBinding(TEXT("BlendOptionVariable")));

		GenerateRows();
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(BlendOptionProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset BlendOption"), [this]()
			{
				ClickResetToDefault(BlendOptionProperty());
			})
			.Until(TEXT("BlendOption has no binding"), [this, TaskIndex]()
			{
				return !GetSimpleTransition(TaskIndex).BlendOption.HasBinding();
			})
			.Then(TEXT("BlendOption has the transition's default"), [this, TaskIndex, BlendOptionEnum]()
			{
				const FBindableEnum& BlendOption = GetSimpleTransition(TaskIndex).BlendOption;
				ASSERT_THAT(IsTrue(BlendOption.GetEnumClass() == BlendOptionEnum));
				ASSERT_THAT(AreEqual(static_cast<int32>(UE::UAF::DefaultTransitionBlendOption), BlendOption.GetConstantValue()));
			})
			.Until(TEXT("The BlendOption reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(BlendOptionProperty());
			});
	}

	TEST_METHOD(TransitionDuration_ResetGivesTheTransitionDefault)
	{
		const int32 TaskIndex = AddAnimationTask();
		GetSimpleTransition(TaskIndex).Duration.SetConstantValue(0.7f);

		GenerateRows();
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(DurationProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset Duration"), [this]()
			{
				ClickResetToDefault(DurationProperty());
			})
			.Until(TEXT("Duration changes"), [this, TaskIndex]()
			{
				return GetSimpleTransition(TaskIndex).Duration.GetConstantValue() != 0.7f;
			})
			.Then(TEXT("Duration has the transition's default"), [this, TaskIndex]()
			{
				ASSERT_THAT(IsTrue(GetSimpleTransition(TaskIndex).Duration.GetConstantValue() == UE::UAF::DefaultTransitionDuration));
			})
			.Until(TEXT("The Duration reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(DurationProperty());
			});
	}

	TEST_METHOD(TransitionBlendOption_UndoRestoresTheBinding)
	{
		const int32 TaskIndex = AddAnimationTask();
		GetSimpleTransition(TaskIndex).BlendOption.SetBinding(MakeVariableBinding(TEXT("BlendOptionVariable")));

		GenerateRows();

		TestCommandBuilder
			.Do(TEXT("Reset BlendOption"), [this]()
			{
				ClickResetToDefault(BlendOptionProperty());
			})
			.Until(TEXT("BlendOption has no binding"), [this, TaskIndex]()
			{
				return !GetSimpleTransition(TaskIndex).BlendOption.HasBinding();
			})
			.Then(TEXT("Undo the reset"), [this, TaskIndex]()
			{
				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				ASSERT_THAT(IsTrue(GetSimpleTransition(TaskIndex).BlendOption.HasBinding()));
			});
	}

	TEST_METHOD(BlendProfileTransition_ResetKeepsTheBlendProfileClass)
	{
		using UE::UAF::FUAFBlendProfileTransitionDesc;

		const int32 TaskIndex = AddAnimationTask();
		Root->Tasks[TaskIndex].Node.GetMutable<FUAFAnimationTask>().DefaultTransitionBlend.InitializeAsScriptStruct(FUAFBlendProfileTransitionDesc::StaticStruct());

		GenerateRows();
		ASSERT_THAT(IsNotNull(FindNode(BlendProfileProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(BlendProfileProperty())));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(BlendOptionProperty())));

		GetBlendProfileTransition(TaskIndex).BlendProfile.SetBinding(MakeVariableBinding(TEXT("BlendProfileVariable")));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(BlendProfileProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset BlendProfile"), [this]()
			{
				ClickResetToDefault(BlendProfileProperty());
			})
			.Until(TEXT("BlendProfile has no binding"), [this, TaskIndex]()
			{
				return !GetBlendProfileTransition(TaskIndex).BlendProfile.HasBinding();
			})
			.Then(TEXT("BlendProfile keeps its class"), [this, TaskIndex]()
			{
				ASSERT_THAT(IsTrue(GetBlendProfileTransition(TaskIndex).BlendProfile.GetObjectClass() == UUAFBlendProfile::StaticClass()));
			})
			.Until(TEXT("The BlendProfile reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(BlendProfileProperty());
			});
	}

	// -------------------------------------------------------------------------
	// Enum Compare condition
	// -------------------------------------------------------------------------

	TEST_METHOD(EnumCompareCondition_UntouchedSyncedCompareValueShowsNoReset)
	{
		using UE::UAF::StateTree::EUAFEqualityOperator;

		// The condition gives an unbound CompareValue the enum of Value, which the declared default does not have.
		const int32 ConditionIndex = AddBoundEnumCompareCondition();
		FBindableEnum& CompareValue = GetCompareCondition(ConditionIndex).CompareValue;
		CompareValue = FBindableEnum(StaticEnum<EUAFEqualityOperator>());

		GenerateRows();
		ASSERT_THAT(IsNotNull(FindNode(CompareValueProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(CompareValueProperty())));

		GetCompareCondition(ConditionIndex).CompareValue.SetConstantValue(EUAFEqualityOperator::NotEqual);
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(CompareValueProperty())));
	}

	TEST_METHOD(EnumCompareCondition_ResetCompareValueTakesTheEnumOfValue)
	{
		using UE::UAF::StateTree::EUAFEqualityOperator;

		UEnum* const ValueEnum = StaticEnum<EUAFEqualityOperator>();
		const int32 ConditionIndex = AddBoundEnumCompareCondition();
		GetCompareCondition(ConditionIndex).CompareValue.SetBinding(MakeVariableBinding(TEXT("CompareVariable")));

		GenerateRows();
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(CompareValueProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset CompareValue"), [this]()
			{
				ClickResetToDefault(CompareValueProperty());
			})
			.Until(TEXT("CompareValue has no binding"), [this, ConditionIndex]()
			{
				return !GetCompareCondition(ConditionIndex).CompareValue.HasBinding();
			})
			.Then(TEXT("CompareValue has the enum of the bound Value"), [this, ConditionIndex, ValueEnum]()
			{
				const UE::UAF::StateTree::FUAFEnumCompareCondition& Condition = GetCompareCondition(ConditionIndex);
				ASSERT_THAT(IsTrue(Condition.CompareValue.GetEnumClass() == ValueEnum));
				ASSERT_THAT(AreEqual(0, Condition.CompareValue.GetConstantValue()));
				ASSERT_THAT(IsTrue(Condition.Value.GetEnumClass() == ValueEnum));
				ASSERT_THAT(IsTrue(Condition.Value.HasBinding()));
			})
			.Until(TEXT("The CompareValue reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(CompareValueProperty());
			});
	}

	TEST_METHOD(EnumCompareCondition_ResetValueGivesANewCondition)
	{
		using UE::UAF::StateTree::FUAFEnumCompareCondition;

		const int32 ConditionIndex = AddBoundEnumCompareCondition();

		GenerateRows();
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(ValueProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset Value"), [this]()
			{
				ClickResetToDefault(ValueProperty());
			})
			.Until(TEXT("Value has no binding"), [this, ConditionIndex]()
			{
				return !GetCompareCondition(ConditionIndex).Value.HasBinding();
			})
			.Then(TEXT("Value and CompareValue are those of a new condition"), [this, ConditionIndex]()
			{
				const FUAFEnumCompareCondition& Condition = GetCompareCondition(ConditionIndex);
				ASSERT_THAT(IsNull(Condition.Value.GetEnumClass()));
				ASSERT_THAT(IsNull(Condition.CompareValue.GetEnumClass()));
				ASSERT_THAT(AreEqual(0, Condition.CompareValue.GetConstantValue()));

				const FUAFEnumCompareCondition NewCondition;
				ASSERT_THAT(IsTrue(FBindableEnum::StaticStruct()->CompareScriptStruct(&Condition.Value, &NewCondition.Value, PPF_None)));
				ASSERT_THAT(IsTrue(FBindableEnum::StaticStruct()->CompareScriptStruct(&Condition.CompareValue, &NewCondition.CompareValue, PPF_None)));
			})
			.Until(TEXT("The Value reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(ValueProperty());
			});
	}

	TEST_METHOD(EnumCompareCondition_ResetValueKeepsTheCompareValueBinding)
	{
		const int32 ConditionIndex = AddBoundEnumCompareCondition();
		GetCompareCondition(ConditionIndex).CompareValue.SetBinding(MakeVariableBinding(TEXT("CompareVariable")));

		GenerateRows();

		TestCommandBuilder
			.Do(TEXT("Reset Value"), [this]()
			{
				ClickResetToDefault(ValueProperty());
			})
			.Until(TEXT("Value has no binding"), [this, ConditionIndex]()
			{
				return !GetCompareCondition(ConditionIndex).Value.HasBinding();
			})
			.Then(TEXT("CompareValue keeps its binding and loses its enum and constant"), [this, ConditionIndex]()
			{
				const UE::UAF::StateTree::FUAFEnumCompareCondition& Condition = GetCompareCondition(ConditionIndex);
				ASSERT_THAT(IsTrue(Condition.CompareValue.HasBinding()));
				ASSERT_THAT(IsNull(Condition.CompareValue.GetEnumClass()));
				ASSERT_THAT(AreEqual(0, Condition.CompareValue.GetConstantValue()));
			});
	}

	TEST_METHOD(EnumCompareCondition_RemoveBindingThenResetValueGivesANewCondition)
	{
		using UE::UAF::StateTree::FUAFEnumCompareCondition;

		// Remove Binding keeps the enum that the binding gave Value, which Value requires a binding for.
		const int32 ConditionIndex = AddBoundEnumCompareCondition();
		GetCompareCondition(ConditionIndex).Value.ClearBinding();
		ASSERT_THAT(IsNotNull(GetCompareCondition(ConditionIndex).Value.GetEnumClass()));

		GenerateRows();
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(ValueProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset Value"), [this]()
			{
				ClickResetToDefault(ValueProperty());
			})
			.Until(TEXT("Value loses its enum"), [this, ConditionIndex]()
			{
				return GetCompareCondition(ConditionIndex).Value.GetEnumClass() == nullptr;
			})
			.Then(TEXT("Value and CompareValue are those of a new condition"), [this, ConditionIndex]()
			{
				const FUAFEnumCompareCondition& Condition = GetCompareCondition(ConditionIndex);
				const FUAFEnumCompareCondition NewCondition;
				ASSERT_THAT(IsTrue(FBindableEnum::StaticStruct()->CompareScriptStruct(&Condition.Value, &NewCondition.Value, PPF_None)));
				ASSERT_THAT(IsTrue(FBindableEnum::StaticStruct()->CompareScriptStruct(&Condition.CompareValue, &NewCondition.CompareValue, PPF_None)));
			})
			.Until(TEXT("The Value reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(ValueProperty());
			});
	}

	// -------------------------------------------------------------------------
	// Bindables that a class declares
	// -------------------------------------------------------------------------

	TEST_METHOD(ClassMember_ResetGivesTheArchetypeValue)
	{
		TestObject.Reset(NewTestObject());

		GenerateRows(TestObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(WeightProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(WeightProperty())));

		TestObject->Weight.SetConstantValue(2.0f);
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(WeightProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset Weight"), [this]()
			{
				ClickResetToDefault(WeightProperty());
			})
			.Until(TEXT("Weight changes"), [this]()
			{
				return TestObject->Weight.GetConstantValue() != 2.0f;
			})
			.Then(TEXT("Weight has the archetype value"), [this]()
			{
				ASSERT_THAT(IsTrue(TestObject->Weight.GetConstantValue() == 0.5f));
			})
			.Until(TEXT("The Weight reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(WeightProperty());
			});
	}

	TEST_METHOD(ClassDefaultObject_ComparesAgainstTheTypeDefault)
	{
		// The archetype of a class default object is the superclass's default object, which does not hold Weight.
		GenerateRows(GetMutableDefault<UUAFBindableResetTestObject>());
		ASSERT_THAT(IsNotNull(FindNode(WeightProperty()).Get()));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(WeightProperty())));
	}

	TEST_METHOD(MultipleObjects_ResetGivesEachObjectItsDefault)
	{
		TestObject.Reset(NewTestObject());
		OtherTestObject.Reset(NewTestObject());

		GenerateRows({ TestObject.Get(), OtherTestObject.Get() });
		ASSERT_THAT(IsNotNull(FindNode(WeightProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(WeightProperty())));

		OtherTestObject->Weight.SetConstantValue(2.0f);
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(WeightProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset Weight"), [this]()
			{
				ClickResetToDefault(WeightProperty());
			})
			.Until(TEXT("The second object's Weight changes"), [this]()
			{
				return OtherTestObject->Weight.GetConstantValue() != 2.0f;
			})
			.Then(TEXT("Both objects have the archetype value"), [this]()
			{
				ASSERT_THAT(IsTrue(TestObject->Weight.GetConstantValue() == 0.5f));
				ASSERT_THAT(IsTrue(OtherTestObject->Weight.GetConstantValue() == 0.5f));
			})
			.Until(TEXT("The Weight reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(WeightProperty());
			});
	}

	TEST_METHOD(StaticArrayElement_ResetGivesTheArchetypeElement)
	{
		TestObject.Reset(NewTestObject());
		TestObject->Fixed[1].SetConstantValue(5.0f);

		GenerateRows(TestObject.Get());
		ASSERT_THAT(IsNotNull(FindNode({ FixedProperty(), 1 }).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible({ FixedProperty(), 0 })));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible({ FixedProperty(), 1 })));

		TestCommandBuilder
			.Do(TEXT("Reset Fixed[1]"), [this]()
			{
				ClickResetToDefault({ FixedProperty(), 1 });
			})
			.Until(TEXT("Fixed[1] changes"), [this]()
			{
				return TestObject->Fixed[1].GetConstantValue() != 5.0f;
			})
			.Then(TEXT("Fixed[1] has its archetype element and Fixed[0] is unchanged"), [this]()
			{
				ASSERT_THAT(IsTrue(TestObject->Fixed[1].GetConstantValue() == 2.0f));
				ASSERT_THAT(IsTrue(TestObject->Fixed[0].GetConstantValue() == 1.0f));
			});
	}

	TEST_METHOD(EditConst_ShowsNoReset)
	{
		TestObject.Reset(NewTestObject());
		TestObject->ReadOnly.SetConstantValue(2.0f);

		GenerateRows(TestObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(ReadOnlyProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(ReadOnlyProperty())));
	}

	TEST_METHOD(NoResetToDefault_KeepsTheEngineReset)
	{
		TestObject.Reset(NewTestObject());
		TestObject->NoReset.SetConstantValue(2.0f);

		GenerateRows(TestObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(NoResetProperty()).Get()));
		ASSERT_THAT(IsFalse(HasCustomResetToDefault(NoResetProperty())));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(NoResetProperty())));
	}

	TEST_METHOD(ClassContainerElement_KeepsTheEngineReset)
	{
		TestObject.Reset(NewTestObject());
		TestObject->Weights.Add(2.0f);

		GenerateRows(TestObject.Get());
		const FRow ElementRow(CastFieldChecked<FArrayProperty>(WeightsProperty())->Inner, 0);
		ASSERT_THAT(IsNotNull(FindNode(ElementRow).Get()));
		ASSERT_THAT(IsFalse(HasCustomResetToDefault(ElementRow)));
	}

	TEST_METHOD(StructContainerElement_ResetGivesTheTypeDefault)
	{
		TestObject.Reset(NewTestObject());
		TestObject->Arrays.Values.Add(2.0f);

		GenerateRows(TestObject.Get());
		const FRow ElementRow(CastFieldChecked<FArrayProperty>(ArrayValuesProperty())->Inner, 0);
		ASSERT_THAT(IsNotNull(FindNode(ElementRow).Get()));
		ASSERT_THAT(IsTrue(HasCustomResetToDefault(ElementRow)));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(ElementRow)));

		TestCommandBuilder
			.Do(TEXT("Reset Values[0]"), [this, ElementRow]()
			{
				ClickResetToDefault(ElementRow);
			})
			.Until(TEXT("Values[0] changes"), [this]()
			{
				return TestObject->Arrays.Values[0].GetConstantValue() != 2.0f;
			})
			.Then(TEXT("Values[0] has the bindable type's default"), [this]()
			{
				ASSERT_THAT(IsTrue(TestObject->Arrays.Values[0].GetConstantValue() == 0.0f));
			})
			.Until(TEXT("The Values[0] reset hides"), [this, ElementRow]()
			{
				return !IsResetToDefaultVisible(ElementRow);
			});
	}

	TEST_METHOD(PropertyBag_KeepsTheEngineReset)
	{
		static const FName BagValueName(TEXT("BagValue"));

		TestObject.Reset(NewTestObject());
		ASSERT_THAT(IsTrue(TestObject->Bag.AddProperty(BagValueName, EPropertyBagPropertyType::Struct, FBindableFloat::StaticStruct()) == EPropertyBagAlterationResult::Success));
		const FProperty* BagValueProperty = TestObject->Bag.GetPropertyBagStruct()->FindPropertyByName(BagValueName);
		ASSERT_THAT(IsNotNull(BagValueProperty));

		GenerateRows(TestObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(BagValueProperty).Get()));
		ASSERT_THAT(IsFalse(HasCustomResetToDefault(BagValueProperty)));
	}

	// -------------------------------------------------------------------------
	// Types from meta tags, and defaults from the struct that holds the bindable
	// -------------------------------------------------------------------------

	TEST_METHOD(TaggedStruct_ResetKeepsTheTagType)
	{
		StructsObject.Reset(NewStructsObject());

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(TaggedStructProperty()).Get()));
		const UScriptStruct* TagType = StructsObject->TaggedStruct.GetStructClass();
		ASSERT_THAT(IsNotNull(TagType));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(TaggedStructProperty())));

		StructsObject->TaggedStruct.SetBinding(MakeVariableBinding(TEXT("TrajectoryVariable")));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(TaggedStructProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset TaggedStruct"), [this]()
			{
				ClickResetToDefault(TaggedStructProperty());
			})
			.Until(TEXT("TaggedStruct has no binding"), [this]()
			{
				return !StructsObject->TaggedStruct.HasBinding();
			})
			.Then(TEXT("TaggedStruct keeps the tag type"), [this, TagType]()
			{
				ASSERT_THAT(IsTrue(StructsObject->TaggedStruct.GetStructClass() == TagType));
			})
			.Until(TEXT("The TaggedStruct reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(TaggedStructProperty());
			});
	}

	TEST_METHOD(TaggedObject_ResetKeepsTheTagClass)
	{
		StructsObject.Reset(NewStructsObject());

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(TaggedObjectProperty()).Get()));
		ASSERT_THAT(IsTrue(StructsObject->TaggedObject.GetObjectClass() == AActor::StaticClass()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(TaggedObjectProperty())));

		StructsObject->TaggedObject.SetBinding(MakeVariableBinding(TEXT("ActorVariable")));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(TaggedObjectProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset TaggedObject"), [this]()
			{
				ClickResetToDefault(TaggedObjectProperty());
			})
			.Until(TEXT("TaggedObject has no binding"), [this]()
			{
				return !StructsObject->TaggedObject.HasBinding();
			})
			.Then(TEXT("TaggedObject keeps the tag class"), [this]()
			{
				ASSERT_THAT(IsTrue(StructsObject->TaggedObject.GetObjectClass() == AActor::StaticClass()));
			})
			.Until(TEXT("The TaggedObject reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(TaggedObjectProperty());
			});
	}

	TEST_METHOD(InheritedMember_UntouchedShowsNoReset)
	{
		StructsObject.Reset(NewStructsObject());
		ASSERT_THAT(IsTrue(StructsObject->Derived.Alpha.GetConstantValue() == 0.5f));

		GenerateRows(StructsObject.Get());
		const FRow AlphaRow(AlphaProperty(), INDEX_NONE, DerivedProperty());
		ASSERT_THAT(IsNotNull(FindNode(AlphaRow).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(AlphaRow)));
	}

	TEST_METHOD(InheritedMemberInInstancedStruct_UntouchedShowsNoReset)
	{
		StructsObject.Reset(NewStructsObject());
		ASSERT_THAT(IsTrue(StructsObject->InstancedDerived.Get().Alpha.GetConstantValue() == 0.5f));

		GenerateRows(StructsObject.Get());
		const FRow AlphaRow(AlphaProperty(), INDEX_NONE, InstancedDerivedProperty());
		ASSERT_THAT(IsNotNull(FindNode(AlphaRow).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(AlphaRow)));
	}

	// -------------------------------------------------------------------------
	// Struct and object bindables, whose type is like an enum bindable's
	// -------------------------------------------------------------------------

	TEST_METHOD(TypedStruct_ResetGivesTheDeclaredValue)
	{
		StructsObject.Reset(NewStructsObject());
		const FRow LocationRow(LocationProperty(), INDEX_NONE, TypedProperty());

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(LocationRow).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(LocationRow)));

		StructsObject->Typed.Location.SetConstantValue(FInstancedStruct::Make(FVector(9.0, 9.0, 9.0)));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(LocationRow)));

		TestCommandBuilder
			.Do(TEXT("Reset Location"), [this, LocationRow]()
			{
				ClickResetToDefault(LocationRow);
			})
			.Until(TEXT("Location changes"), [this]()
			{
				return StructsObject->Typed.Location.GetConstantValue().Get<FVector>() != FVector(9.0, 9.0, 9.0);
			})
			.Then(TEXT("Location has its declared type and value"), [this]()
			{
				const FBindableStruct& Location = StructsObject->Typed.Location;
				ASSERT_THAT(IsTrue(Location.GetStructClass() == TBaseStructure<FVector>::Get()));
				ASSERT_THAT(IsTrue(Location.GetConstantValue().Get<FVector>() == FVector(1.0, 2.0, 3.0)));
			})
			.Until(TEXT("The Location reset hides"), [this, LocationRow]()
			{
				return !IsResetToDefaultVisible(LocationRow);
			});
	}

	TEST_METHOD(TypedObject_ResetKeepsTheDeclaredClass)
	{
		StructsObject.Reset(NewStructsObject());
		const FRow TargetRow(TargetProperty(), INDEX_NONE, TypedProperty());

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(TargetRow).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(TargetRow)));

		StructsObject->Typed.Target.SetBinding(MakeVariableBinding(TEXT("ActorVariable")));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(TargetRow)));

		TestCommandBuilder
			.Do(TEXT("Reset Target"), [this, TargetRow]()
			{
				ClickResetToDefault(TargetRow);
			})
			.Until(TEXT("Target has no binding"), [this]()
			{
				return !StructsObject->Typed.Target.HasBinding();
			})
			.Then(TEXT("Target keeps its declared class"), [this]()
			{
				ASSERT_THAT(IsTrue(StructsObject->Typed.Target.GetObjectClass() == AActor::StaticClass()));
			});
	}

	TEST_METHOD(UntypedStruct_UnboundResetKeepsTheTypeItWasGiven)
	{
		// The type that a binding gave the struct, which Remove Binding keeps, as the Chooser does.
		StructsObject.Reset(NewStructsObject());
		StructsObject->UntypedStruct.SetStructClass(TBaseStructure<FVector>::Get());

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(UntypedStructProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(UntypedStructProperty())));

		StructsObject->UntypedStruct.SetConstantValue(FInstancedStruct::Make(FVector(9.0, 9.0, 9.0)));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(UntypedStructProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset UntypedStruct"), [this]()
			{
				ClickResetToDefault(UntypedStructProperty());
			})
			.Until(TEXT("UntypedStruct changes"), [this]()
			{
				return StructsObject->UntypedStruct.GetConstantValue().Get<FVector>() != FVector(9.0, 9.0, 9.0);
			})
			.Then(TEXT("UntypedStruct keeps its type with the type's default value"), [this]()
			{
				ASSERT_THAT(IsTrue(StructsObject->UntypedStruct.GetStructClass() == TBaseStructure<FVector>::Get()));
				ASSERT_THAT(IsTrue(StructsObject->UntypedStruct.GetConstantValue().Get<FVector>() == FVector::ZeroVector));
			})
			.Until(TEXT("The UntypedStruct reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(UntypedStructProperty());
			});
	}

	TEST_METHOD(UntypedStruct_BoundResetDropsTheTypeItWasGiven)
	{
		StructsObject.Reset(NewStructsObject());
		StructsObject->UntypedStruct.SetStructClass(TBaseStructure<FVector>::Get());
		StructsObject->UntypedStruct.SetBinding(MakeVariableBinding(TEXT("VectorVariable")));

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(UntypedStructProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset UntypedStruct"), [this]()
			{
				ClickResetToDefault(UntypedStructProperty());
			})
			.Until(TEXT("UntypedStruct has no binding"), [this]()
			{
				return !StructsObject->UntypedStruct.HasBinding();
			})
			.Then(TEXT("UntypedStruct is untyped again"), [this]()
			{
				ASSERT_THAT(IsNull(StructsObject->UntypedStruct.GetStructClass()));
				ASSERT_THAT(IsFalse(StructsObject->UntypedStruct.GetConstantValue().IsValid()));
			})
			.Until(TEXT("The UntypedStruct reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(UntypedStructProperty());
			});
	}

	TEST_METHOD(UntypedObject_UnboundResetKeepsTheClassItWasGiven)
	{
		StructsObject.Reset(NewStructsObject());
		StructsObject->UntypedObject.SetObjectClass(AActor::StaticClass());

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(UntypedObjectProperty()).Get()));
		ASSERT_THAT(IsFalse(IsResetToDefaultVisible(UntypedObjectProperty())));
	}

	TEST_METHOD(UntypedObject_BoundResetDropsTheClassItWasGiven)
	{
		StructsObject.Reset(NewStructsObject());
		StructsObject->UntypedObject.SetObjectClass(AActor::StaticClass());
		StructsObject->UntypedObject.SetBinding(MakeVariableBinding(TEXT("ActorVariable")));

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(UntypedObjectProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset UntypedObject"), [this]()
			{
				ClickResetToDefault(UntypedObjectProperty());
			})
			.Until(TEXT("UntypedObject has no binding"), [this]()
			{
				return !StructsObject->UntypedObject.HasBinding();
			})
			.Then(TEXT("UntypedObject has no class again"), [this]()
			{
				ASSERT_THAT(IsNull(StructsObject->UntypedObject.GetObjectClass()));
			})
			.Until(TEXT("The UntypedObject reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(UntypedObjectProperty());
			});
	}

	TEST_METHOD(RequiredStruct_ResetDropsTheTypeItWasGiven)
	{
		// Only a binding gives a RequireBinding struct its type, so an unbound one with a type still resets to none.
		StructsObject.Reset(NewStructsObject());
		StructsObject->RequiredStruct.SetStructClass(TBaseStructure<FVector>::Get());

		GenerateRows(StructsObject.Get());
		ASSERT_THAT(IsNotNull(FindNode(RequiredStructProperty()).Get()));
		ASSERT_THAT(IsTrue(IsResetToDefaultVisible(RequiredStructProperty())));

		TestCommandBuilder
			.Do(TEXT("Reset RequiredStruct"), [this]()
			{
				ClickResetToDefault(RequiredStructProperty());
			})
			.Until(TEXT("RequiredStruct loses its type"), [this]()
			{
				return StructsObject->RequiredStruct.GetStructClass() == nullptr;
			})
			.Until(TEXT("The RequiredStruct reset hides"), [this]()
			{
				return !IsResetToDefaultVisible(RequiredStructProperty());
			});
	}

protected:
	static const FProperty* TypedProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, Typed));
	}

	static const FProperty* LocationProperty()
	{
		return FindMemberProperty<FUAFBindableResetTestTyped>(GET_MEMBER_NAME_CHECKED(FUAFBindableResetTestTyped, Location));
	}

	static const FProperty* TargetProperty()
	{
		return FindMemberProperty<FUAFBindableResetTestTyped>(GET_MEMBER_NAME_CHECKED(FUAFBindableResetTestTyped, Target));
	}

	static const FProperty* UntypedStructProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, UntypedStruct));
	}

	static const FProperty* UntypedObjectProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, UntypedObject));
	}

	static const FProperty* RequiredStructProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, RequiredStruct));
	}

	// One details row: the row of Property, at ArrayIndex in a static array or container, under the row of UnderProperty.
	struct FRow
	{
		FRow(const FProperty* InProperty, int32 InArrayIndex = INDEX_NONE, const FProperty* InUnderProperty = nullptr)
			: Property(InProperty)
			, ArrayIndex(InArrayIndex)
			, UnderProperty(InUnderProperty)
		{
		}

		const FProperty* Property = nullptr;
		int32 ArrayIndex = INDEX_NONE;
		const FProperty* UnderProperty = nullptr;
	};

	template<typename TOwner>
	static const FProperty* FindMemberProperty(FName InName)
	{
		if constexpr (std::is_base_of_v<UObject, TOwner>)
		{
			return TOwner::StaticClass()->FindPropertyByName(InName);
		}
		else
		{
			return TOwner::StaticStruct()->FindPropertyByName(InName);
		}
	}

	static const FProperty* WeightProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestObject, Weight));
	}

	static const FProperty* FixedProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestObject, Fixed));
	}

	static const FProperty* ReadOnlyProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestObject, ReadOnly));
	}

	static const FProperty* NoResetProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestObject, NoReset));
	}

	static const FProperty* WeightsProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestObject, Weights));
	}

	static const FProperty* ArrayValuesProperty()
	{
		return FindMemberProperty<FUAFBindableResetTestArrays>(GET_MEMBER_NAME_CHECKED(FUAFBindableResetTestArrays, Values));
	}

	static const FProperty* TaggedStructProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, TaggedStruct));
	}

	static const FProperty* TaggedObjectProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, TaggedObject));
	}

	static const FProperty* DerivedProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, Derived));
	}

	static const FProperty* InstancedDerivedProperty()
	{
		return FindMemberProperty<UUAFBindableResetTestStructsObject>(GET_MEMBER_NAME_CHECKED(UUAFBindableResetTestStructsObject, InstancedDerived));
	}

	static const FProperty* AlphaProperty()
	{
		return FindMemberProperty<FUAFBindableResetTestBase>(GET_MEMBER_NAME_CHECKED(FUAFBindableResetTestBase, Alpha));
	}

	static const FProperty* DurationProperty()
	{
		return FindMemberProperty<UE::UAF::FUAFSimpleTransitionDesc>(GET_MEMBER_NAME_CHECKED(UE::UAF::FUAFSimpleTransitionDesc, Duration));
	}

	static const FProperty* BlendOptionProperty()
	{
		return FindMemberProperty<UE::UAF::FUAFSimpleTransitionDesc>(GET_MEMBER_NAME_CHECKED(UE::UAF::FUAFSimpleTransitionDesc, BlendOption));
	}

	static const FProperty* PhaseSyncProperty()
	{
		return FindMemberProperty<UE::UAF::FUAFSimpleTransitionDesc>(GET_MEMBER_NAME_CHECKED(UE::UAF::FUAFSimpleTransitionDesc, PhaseSync));
	}

	static const FProperty* BlendProfileProperty()
	{
		return FindMemberProperty<UE::UAF::FUAFBlendProfileTransitionDesc>(GET_MEMBER_NAME_CHECKED(UE::UAF::FUAFBlendProfileTransitionDesc, BlendProfile));
	}

	static const FProperty* ValueProperty()
	{
		return FindMemberProperty<UE::UAF::StateTree::FUAFEnumCompareCondition>(GET_MEMBER_NAME_CHECKED(UE::UAF::StateTree::FUAFEnumCompareCondition, Value));
	}

	static const FProperty* CompareValueProperty()
	{
		return FindMemberProperty<UE::UAF::StateTree::FUAFEnumCompareCondition>(GET_MEMBER_NAME_CHECKED(UE::UAF::StateTree::FUAFEnumCompareCondition, CompareValue));
	}


	static UUAFBindableResetTestObject* NewTestObject()
	{
		return NewObject<UUAFBindableResetTestObject>(GetTransientPackage(), NAME_None, RF_Transient);
	}

	static UUAFBindableResetTestStructsObject* NewStructsObject()
	{
		return NewObject<UUAFBindableResetTestStructsObject>(GetTransientPackage(), NAME_None, RF_Transient);
	}

	FUAFPropertyBinding MakeVariableBinding(FName InVariableName) const
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = FAnimNextVariableReference::FromNameUnqualified(InVariableName, Asset);
		return Binding;
	}

	// Adds a UAF Animation task, whose default transition is a Simple Transition.
	int32 AddAnimationTask() const
	{
		FStateTreeEditorNode& TaskNode = Root->Tasks.AddDefaulted_GetRef();
		TaskNode.InitializeAs(Root, FUAFAnimationTask::StaticStruct());
		return Root->Tasks.Num() - 1;
	}

	UE::UAF::FUAFSimpleTransitionDesc& GetSimpleTransition(int32 InTaskIndex) const
	{
		return Root->Tasks[InTaskIndex].Node.GetMutable<FUAFAnimationTask>().DefaultTransitionBlend.GetMutable<UE::UAF::FUAFSimpleTransitionDesc>();
	}

	UE::UAF::FUAFBlendProfileTransitionDesc& GetBlendProfileTransition(int32 InTaskIndex) const
	{
		return Root->Tasks[InTaskIndex].Node.GetMutable<FUAFAnimationTask>().DefaultTransitionBlend.GetMutable<UE::UAF::FUAFBlendProfileTransitionDesc>();
	}

	// Adds an Enum Compare condition whose Value is bound to an EUAFEqualityOperator variable, as the binding picker leaves it.
	// CompareValue holds a constant of the same enum.
	int32 AddBoundEnumCompareCondition() const
	{
		using UE::UAF::StateTree::EUAFEqualityOperator;
		using UE::UAF::StateTree::FUAFEnumCompareCondition;

		FStateTreeEditorNode& ConditionNode = Root->EnterConditions.AddDefaulted_GetRef();
		ConditionNode.InitializeAs(Root, FUAFEnumCompareCondition::StaticStruct());

		FUAFEnumCompareCondition& Condition = ConditionNode.Node.GetMutable<FUAFEnumCompareCondition>();
		Condition.Value.SetEnumClass(StaticEnum<EUAFEqualityOperator>());
		Condition.Value.SetBinding(MakeVariableBinding(TEXT("ValueVariable")));
		Condition.CompareValue = FBindableEnum(EUAFEqualityOperator::NotEqual);
		return Root->EnterConditions.Num() - 1;
	}

	UE::UAF::StateTree::FUAFEnumCompareCondition& GetCompareCondition(int32 InConditionIndex) const
	{
		return Root->EnterConditions[InConditionIndex].Node.GetMutable<UE::UAF::StateTree::FUAFEnumCompareCondition>();
	}

	// The rows that the details panel of the State Tree editor shows for the selected state.
	void GenerateRows()
	{
		GenerateRows(Root);
	}

	// The rows that a details panel shows for InObject.
	void GenerateRows(UObject* InObject)
	{
		GenerateRows(TArray<UObject*>{ InObject });
	}

	// The rows that a details panel shows for InObjects.
	void GenerateRows(const TArray<UObject*>& InObjects)
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
		RowGenerator->SetObjects(InObjects);
	}

	TSharedPtr<IDetailTreeNode> FindNode(const FRow& InRow) const
	{
		if (!RowGenerator.IsValid())
		{
			return nullptr;
		}

		TArray<TSharedRef<IDetailTreeNode>> Nodes = RowGenerator->GetRootTreeNodes();
		if (InRow.UnderProperty != nullptr)
		{
			const TSharedPtr<IDetailTreeNode> UnderNode = FindNode(Nodes, InRow.UnderProperty, INDEX_NONE);
			if (!UnderNode.IsValid())
			{
				return nullptr;
			}

			Nodes.Reset();
			UnderNode->GetChildren(Nodes, /*bInIgnoreVisibility=*/true);
		}

		return FindNode(Nodes, InRow.Property, InRow.ArrayIndex);
	}

	// The first row, depth first, that shows InProperty, at InArrayIndex unless that is INDEX_NONE.
	static TSharedPtr<IDetailTreeNode> FindNode(const TArray<TSharedRef<IDetailTreeNode>>& InNodes, const FProperty* InProperty, int32 InArrayIndex)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : InNodes)
		{
			const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
			if (Handle.IsValid() && Handle->GetProperty() == InProperty && (InArrayIndex == INDEX_NONE || Handle->GetArrayIndex() == InArrayIndex))
			{
				return Node;
			}

			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children, /*bInIgnoreVisibility=*/true);
			if (TSharedPtr<IDetailTreeNode> Found = FindNode(Children, InProperty, InArrayIndex))
			{
				return Found;
			}
		}

		return nullptr;
	}

	// The reset override of the row, as the details panel reads it when it builds the row's widgets.
	static TOptional<FResetToDefaultOverride> GetCustomResetToDefault(const IDetailTreeNode& InNode)
	{
		const TSharedPtr<IDetailPropertyRow> Row = InNode.GetRow();
		if (!Row.IsValid())
		{
			return {};
		}

		FDetailWidgetRow WidgetRow;
		TSharedPtr<SWidget> NameWidget;
		TSharedPtr<SWidget> ValueWidget;
		Row->GetDefaultWidgets(NameWidget, ValueWidget, WidgetRow);
		return WidgetRow.GetCustomResetToDefault();
	}

	// Whether the row resets through an override rather than the engine's reset.
	bool HasCustomResetToDefault(const FRow& InRow) const
	{
		const TSharedPtr<IDetailTreeNode> Node = FindNode(InRow);
		return Node.IsValid() && GetCustomResetToDefault(*Node).IsSet();
	}

	// Whether the row shows its reset button, as SDetailSingleItemRow decides it.
	// False when no row shows the property.
	bool IsResetToDefaultVisible(const FRow& InRow) const
	{
		const TSharedPtr<IDetailTreeNode> Node = FindNode(InRow);
		if (!Node.IsValid())
		{
			return false;
		}

		const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
		if (const TOptional<FResetToDefaultOverride> Override = GetCustomResetToDefault(*Node))
		{
			return Override->IsResetToDefaultVisible(Handle);
		}

		return !Handle->HasMetaData(TEXT("NoResetToDefault")) && Handle->CanResetToDefault();
	}

	// What the reset button of the row does when clicked, as SDetailSingleItemRow does it.
	// The row's own reset runs on the row generator's next tick.
	void ClickResetToDefault(const FRow& InRow)
	{
		const TSharedPtr<IDetailTreeNode> Node = FindNode(InRow);
		ASSERT_THAT(IsNotNull(Node.Get()));
		const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();

		const TOptional<FResetToDefaultOverride> Override = GetCustomResetToDefault(*Node);
		if (Override.IsSet())
		{
			Override->OnResetToDefaultClicked(Handle);
		}
		else
		{
			Handle->ResetToDefault();
		}
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
