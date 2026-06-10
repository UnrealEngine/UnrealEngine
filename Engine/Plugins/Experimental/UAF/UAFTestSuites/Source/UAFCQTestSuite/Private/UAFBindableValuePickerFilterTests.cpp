// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"

#include "AnimNode/UAFConditions/UAFEnumCompareCondition.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFBindableValueCustomization.h"
#include "Param/ParamType.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"

// Invariants exercised:
//  - ShouldApplyPickerTypeFilter returns false for Enum/Struct/Object bindables
//    with RequireBinding (so the variable picker isn't locked to the
//    currently-resolved type), and true otherwise.
//  - FUAFEnumCompareCondition::PostEditNodeChangeChainProperty syncs
//    CompareValue.EnumClass from Value.EnumClass on Value edits only.
TEST_CLASS(FBindableValuePickerFilterTests, "Animation.UAF.Editor.BindableValuePickerFilter")
{
	// -------------------------------------------------------------------------
	// ShouldApplyPickerTypeFilter predicate
	// -------------------------------------------------------------------------

	TEST_METHOD(ShouldApplyPickerTypeFilter_FixedTypes_AlwaysFilters)
	{
		// Fixed-type bindables always get filtered by their (compile-time) type.
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableBool::StaticStruct(), /*bRequireBinding=*/true)));
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableFloat::StaticStruct(), /*bRequireBinding=*/false)));
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableInt32::StaticStruct(), /*bRequireBinding=*/true)));
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableVector::StaticStruct(), /*bRequireBinding=*/true)));
	}

	TEST_METHOD(ShouldApplyPickerTypeFilter_Polymorphic_WithoutRequireBinding_Filters)
	{
		// Polymorphic bindables without RequireBinding keep the pre-existing
		// behavior: pre-filter by the currently-resolved type so only compatible
		// variables show.
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableEnum::StaticStruct(), /*bRequireBinding=*/false)));
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableStruct::StaticStruct(), /*bRequireBinding=*/false)));
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableObject::StaticStruct(), /*bRequireBinding=*/false)));
	}

	TEST_METHOD(ShouldApplyPickerTypeFilter_Polymorphic_WithRequireBinding_DoesNotFilter)
	{
		// The fix: RequireBinding polymorphic bindables must NOT be pre-filtered,
		// so the user can re-bind to a different enum/struct/object class without
		// first clearing (which is impossible when binding is required).
		ASSERT_THAT(IsFalse(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableEnum::StaticStruct(), /*bRequireBinding=*/true)));
		ASSERT_THAT(IsFalse(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableStruct::StaticStruct(), /*bRequireBinding=*/true)));
		ASSERT_THAT(IsFalse(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(
			FBindableObject::StaticStruct(), /*bRequireBinding=*/true)));
	}

	TEST_METHOD(ShouldApplyPickerTypeFilter_NullStruct_Filters)
	{
		// Null bindable struct is a degenerate case -- the caller should already
		// have rejected it, but the predicate must not deref.
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(nullptr, /*bRequireBinding=*/true)));
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::ShouldApplyPickerTypeFilter(nullptr, /*bRequireBinding=*/false)));
	}

	// -------------------------------------------------------------------------
	// IsEnumBindableCompatibleVariableType predicate
	// -------------------------------------------------------------------------

	TEST_METHOD(IsEnumBindableCompatibleVariableType_AcceptsEnum_RejectsOthers)
	{
		using UE::UAF::StateTree::EUAFEqualityOperator;
		using EValueType = FAnimNextParamType::EValueType;
		using EContainerType = FAnimNextParamType::EContainerType;

		UEnum* const EqualityOperatorEnum = StaticEnum<EUAFEqualityOperator>();
		ASSERT_THAT(IsNotNull(EqualityOperatorEnum));

		// Only Enum is acceptable -- any UEnum class, not only the one currently set
		// on the bindable. This lets RequireBinding enum fields switch enum classes freely
		// without letting Float/Int/Bool variables sneak in via type promotion.
		const FAnimNextParamType EnumType(EValueType::Enum, EContainerType::None, EqualityOperatorEnum);
		ASSERT_THAT(IsTrue(UE::UAF::Editor::FBindableValueCustomization::IsEnumBindableCompatibleVariableType(EnumType)));

		const FAnimNextParamType FloatType(EValueType::Float);
		ASSERT_THAT(IsFalse(UE::UAF::Editor::FBindableValueCustomization::IsEnumBindableCompatibleVariableType(FloatType)));

		const FAnimNextParamType Int32Type(EValueType::Int32);
		ASSERT_THAT(IsFalse(UE::UAF::Editor::FBindableValueCustomization::IsEnumBindableCompatibleVariableType(Int32Type)));

		const FAnimNextParamType BoolType(EValueType::Bool);
		ASSERT_THAT(IsFalse(UE::UAF::Editor::FBindableValueCustomization::IsEnumBindableCompatibleVariableType(BoolType)));

		// Raw Byte (EPropertyBagPropertyType::Byte) is an unsigned integer, NOT an enum --
		// enum-backed variables report EValueType::Enum. Bytes must be rejected so an
		// unsigned int can't masquerade as an enum via its underlying storage type.
		const FAnimNextParamType ByteType(EValueType::Byte);
		ASSERT_THAT(IsFalse(UE::UAF::Editor::FBindableValueCustomization::IsEnumBindableCompatibleVariableType(ByteType)));
	}

	// -------------------------------------------------------------------------
	// FUAFEnumCompareCondition sync behavior (PostEditNodeChangeChainProperty)
	// -------------------------------------------------------------------------

	TEST_METHOD(EnumCompareCondition_ValueEdit_SyncsCompareValueEnumClass)
	{
		using UE::UAF::StateTree::FUAFEnumCompareCondition;
		using UE::UAF::StateTree::EUAFEqualityOperator;

		UEnum* const EqualityOperatorEnum = StaticEnum<EUAFEqualityOperator>();
		ASSERT_THAT(IsNotNull(EqualityOperatorEnum));

		FUAFEnumCompareCondition Condition;

		// Simulate the user picking a variable: Value.EnumClass is now the picked enum.
		// CompareValue.EnumClass is still null -- it's the sync logic's job to align it.
		Condition.Value.SetEnumClass(EqualityOperatorEnum);
		ASSERT_THAT(IsNull(Condition.CompareValue.GetEnumClass()));

		FirePropertyChangeChain(&Condition, TEXT("Value"));

		ASSERT_THAT(IsTrue(Condition.CompareValue.GetEnumClass() == EqualityOperatorEnum));
	}

	TEST_METHOD(EnumCompareCondition_SwappingValueEnumClass_SwapsCompareValue)
	{
		using UE::UAF::StateTree::FUAFEnumCompareCondition;
		using UE::UAF::StateTree::EUAFEqualityOperator;
		using UE::UAF::StateTree::EUAFAngleUnit;

		UEnum* const EnumA = StaticEnum<EUAFEqualityOperator>();
		UEnum* const EnumB = StaticEnum<EUAFAngleUnit>();
		ASSERT_THAT(IsNotNull(EnumA));
		ASSERT_THAT(IsNotNull(EnumB));
		ASSERT_THAT(IsFalse(EnumA == EnumB));

		FUAFEnumCompareCondition Condition;

		// First pick: EnumA.
		Condition.Value.SetEnumClass(EnumA);
		FirePropertyChangeChain(&Condition, TEXT("Value"));
		ASSERT_THAT(IsTrue(Condition.CompareValue.GetEnumClass() == EnumA));

		// Second pick: EnumB. This is the scenario that the user reported as broken
		// -- the picker used to lock to EnumA; with the fix they can switch freely,
		// which is simulated here by setting Value.EnumClass to EnumB and re-firing.
		Condition.Value.SetEnumClass(EnumB);
		FirePropertyChangeChain(&Condition, TEXT("Value"));
		ASSERT_THAT(IsTrue(Condition.CompareValue.GetEnumClass() == EnumB));
	}

	TEST_METHOD(EnumCompareCondition_CompareValueEdit_DoesNotMutateValue)
	{
		using UE::UAF::StateTree::FUAFEnumCompareCondition;
		using UE::UAF::StateTree::EUAFEqualityOperator;
		using UE::UAF::StateTree::EUAFAngleUnit;

		UEnum* const EnumA = StaticEnum<EUAFEqualityOperator>();
		UEnum* const EnumB = StaticEnum<EUAFAngleUnit>();

		FUAFEnumCompareCondition Condition;
		Condition.Value.SetEnumClass(EnumA);
		Condition.CompareValue.SetEnumClass(EnumB); // simulate a stale / mismatched constant

		// Firing a change on CompareValue must not touch Value -- the sync is one-way
		// (Value -> CompareValue) and driven by Value edits only.
		FirePropertyChangeChain(&Condition, TEXT("CompareValue"));

		ASSERT_THAT(IsTrue(Condition.Value.GetEnumClass() == EnumA));
	}

protected:
	// Simulates a StateTree node chain property change event for a named member
	// property and dispatches it through FUAFEnumCompareCondition::PostEditNodeChangeChainProperty.
	void FirePropertyChangeChain(UE::UAF::StateTree::FUAFEnumCompareCondition* Condition, const TCHAR* MemberPropertyName)
	{
		FProperty* MemberProp = UE::UAF::StateTree::FUAFEnumCompareCondition::StaticStruct()->FindPropertyByName(FName(MemberPropertyName));
		ASSERT_THAT(IsNotNull(MemberProp));

		FPropertyChangedEvent ChangeEvent(MemberProp, EPropertyChangeType::ValueSet);

		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(MemberProp);

		FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangeEvent);

		// InstanceDataView is unused by FUAFEnumCompareCondition -- pass a default view.
		Condition->PostEditNodeChangeChainProperty(ChainEvent, FStateTreeDataView());
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS

