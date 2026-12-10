// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "MetaData/Tests/EntityMetaDataRecordValidations.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::EntityMetaData::Tests::RecordValidations
{

/** What SetExtraRecordedPropertyRules applies, and to which class (null: none). */
struct FExtraRecordedPropertyRulesState
{
	TWeakObjectPtr<const UClass> Class;
	UE::EntityMetaData::Rules::FComponentRecordRulesFactory BaseRules;
	FName Property;
};

static FExtraRecordedPropertyRulesState& GetExtraRecordedPropertyRulesState()
{
	static FExtraRecordedPropertyRulesState State;
	return State;
}

/**
 * Applies real record rules to InClass while InClass is set: the rules that applied to InClass before (copied; none for a class without rules)
 * plus the property named InProperty, so that a test changes what is recorded through the registry, as a component type would.
 *
 * The test rules win over the rules InClass had only when the test rules are nearer (FindComponentRecordRulesClass: the nearest registered
 * ancestor wins, the first one registered on a tie). So InClass must have no rules registered on itself: a subclass of a class with rules,
 * or a class without any.
 *
 * The test rules are registered by the first call with a class and unregistered by a call with a null InClass, which the test makes before
 * it ends: no validation and no later test sees them. Each call lets the metadata know that the rules changed
 * (Tests::Hooks::NotifyComponentRecordRulesChanged).
 */
static void SetExtraRecordedPropertyRules(const UClass* InClass, FName InProperty)
{
	using namespace UE::EntityMetaData;
	// A handle rather than a scope: the test rules are unregistered by the call with a null InClass, never at shutdown
	static Rules::FComponentRecordRulesHandle Registration;
	FExtraRecordedPropertyRulesState& State = GetExtraRecordedPropertyRulesState();
	// The test rules are inactive while the rules that apply to InClass without them are looked up
	State.Class = nullptr;
	State.BaseRules = nullptr;
	State.Property = NAME_None;
	if (InClass == nullptr)
	{
		Rules::UnregisterComponentRecordRules(Registration);
		Registration = Rules::FComponentRecordRulesHandle();
	}
	else
	{
		if (!Registration.IsValid())
		{
			Registration = Rules::RegisterComponentRecordRules([]() -> const UClass* { return GetExtraRecordedPropertyRulesState().Class.Get(); }, [](const UObject& Component)
			{
				const FExtraRecordedPropertyRulesState& Current = GetExtraRecordedPropertyRulesState();
				Rules::FComponentRecordRules RecordRules = Current.BaseRules ? Current.BaseRules(Component) : Rules::FComponentRecordRules();
				TFunction<bool(const UObject&, const FProperty&)> BaseShouldRecord = MoveTemp(RecordRules.ShouldRecord);
				RecordRules.ShouldRecord = [BaseShouldRecord = MoveTemp(BaseShouldRecord), Extra = Current.Property](const UObject& Object, const FProperty& Recorded)
				{
					return (BaseShouldRecord && BaseShouldRecord(Object, Recorded)) || (!Extra.IsNone() && Recorded.GetFName() == Extra);
				};
				return RecordRules;
			});
		}
		const Rules::FComponentRecordRulesFactory* BaseRules = nullptr;
		if (Rules::FindComponentRecordRulesClass(*InClass, &BaseRules) != nullptr && BaseRules != nullptr)
		{
			State.BaseRules = *BaseRules;
		}
		State.Class = InClass;
		State.Property = InProperty;
	}
	UE::EntityMetaData::Tests::Hooks::NotifyComponentRecordRulesChanged();
}

} // namespace UE::EntityMetaData::Tests::RecordValidations

/**
 * Every source-side drift check registered by a component type that writes override records passes: the properties
 * its record rule selects exist on the classes loaded now and can be held by a record.
 *
 * Automatic tier of the entity metadata tests (root name and flags written out: their definition, UE_ENTITY_METADATA_AUTOMATIC_TESTS in
 * EntityMetaDataTestUtils.h, is in a module this one cannot include).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityMetaDataRecordValidationsTest, "SceneGraph.EditorWorkflows.EntityMetaData.RecordValidations", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEntityMetaDataRecordValidationsTest::RunTest(const FString& Parameters)
{
	TMap<FName, TArray<FString>> ErrorsByValidation;
	UE::EntityMetaData::Rules::RunRecordValidations(ErrorsByValidation);

	UTEST_TRUE("The transform component's record rules registered their validation", ErrorsByValidation.Contains(UE::EntityMetaData::Rules::GetTransformComponentRecordValidationName()));
	UTEST_TRUE("The generated structs registered their validation", ErrorsByValidation.Contains(UE::EntityMetaData::Rules::GetGeneratedRecordStructsValidationName()));

	for (const TPair<FName, TArray<FString>>& Pair : ErrorsByValidation)
	{
		AddInfo(FString::Printf(TEXT("Validation '%s': %d error(s)."), *Pair.Key.ToString(), Pair.Value.Num()));
		// Mappings the payload mapping tests register for themselves (no record rules record their sources) are checked by those tests
		if (Pair.Key.ToString().StartsWith(TEXT("PayloadMappingTest.")))
		{
			continue;
		}
		for (const FString& Error : Pair.Value)
		{
			AddError(FString::Printf(TEXT("%s: %s"), *Pair.Key.ToString(), *Error));
		}
	}

	return true;
}

/**
 * A record rule that selects a hard reference to an object that is not a subobject fails the GeneratedRecordStructs validation: a record
 * would hold that object's path, which the record's package saves only as an import (CopyFieldValue).
 *
 * Shown with the TargetClass field of entity_metadata_test_hard_reference_component (ComponentTestSuite, EntityFrameworkTests plugin), a
 * mesh component class with no record rules of its own, so the rules of its parent class apply. The test records TargetClass through real
 * rules registered on that class (the rules that applied before plus TargetClass), which win as the nearer class (FindComponentRecordRulesClass).
 *
 * The class is found by path, since this module cannot depend on the test plugin: nothing to check where the plugin is not enabled; a
 * failure where the plugin is enabled and the class or its field is not found.
 *
 * Automatic tier of the entity metadata tests (root name and flags written out: their definition, UE_ENTITY_METADATA_AUTOMATIC_TESTS in
 * EntityMetaDataTestUtils.h, is in a module this one cannot include).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityMetaDataRecordValidationsHardReferenceTest, "SceneGraph.EditorWorkflows.EntityMetaData.RecordValidationsRejectHardReferences", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEntityMetaDataRecordValidationsHardReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityMetaData;

	if (!IPluginManager::Get().FindEnabledPlugin(TEXT("EntityFrameworkTests")).IsValid())
	{
		AddInfo(TEXT("The EntityFrameworkTests plugin is not enabled in this project: nothing to check."));
		return true;
	}
	const UClass* CandidateClass = FindObject<UClass>(nullptr, TEXT("/EntityFrameworkTests/_Verse/VNI/ComponentTestSuite.ComponentTestSuite_entity_metadata_test_hard_reference_component"));
	UTEST_NOT_NULL("entity_metadata_test_hard_reference_component (ComponentTestSuite)", CandidateClass);
	const FObjectPropertyBase* Property = CastField<FObjectPropertyBase>(Rules::FindPropertyByVerseName(*CandidateClass, TEXT("TargetClass")));
	UTEST_NOT_NULL("Its TargetClass field, a hard reference", Property);
	UTEST_TRUE("TargetClass is no soft reference and no subobject", CastField<FSoftObjectProperty>(Property) == nullptr && !Generated::IsSubObjectField(*CandidateClass, *Property));
	UTEST_TRUE("The class has record rules from an ancestor, none of its own", !Rules::GetComponentRecordRulesClasses().Contains(CandidateClass) && Rules::FindComponentRecordRulesClass(*CandidateClass) != nullptr);
	const FName Candidate = Property->GetFName();
	const FString Where = CandidateClass->GetName() + TEXT(".") + Property->GetName();

	UE::EntityMetaData::Tests::RecordValidations::SetExtraRecordedPropertyRules(CandidateClass, Candidate);
	ON_SCOPE_EXIT
	{
		UE::EntityMetaData::Tests::RecordValidations::SetExtraRecordedPropertyRules(nullptr, NAME_None);
	};
	TMap<FName, TArray<FString>> ErrorsByValidation;
	Rules::RunRecordValidations(ErrorsByValidation);
	const TArray<FString>* Errors = ErrorsByValidation.Find(Rules::GetGeneratedRecordStructsValidationName());
	const bool bRejected = Errors != nullptr && Errors->ContainsByPredicate([&Candidate](const FString& Error) { return Error.Contains(Candidate.ToString()) && Error.Contains(TEXT("not a subobject")); });
	TestTrue(FString::Printf(TEXT("Recording %s fails the GeneratedRecordStructs validation"), *Where), bRejected);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
