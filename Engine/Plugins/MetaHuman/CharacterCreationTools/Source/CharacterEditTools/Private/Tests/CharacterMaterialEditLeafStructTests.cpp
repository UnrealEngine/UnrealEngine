// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/Color.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditLeafStructRegistry.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UE::CharacterEditTools::LeafStructTests
{
	/**
	 * A struct-valued input the way a plugin outside CCT would define one, made at run time as a property bag struct so
	 * this runtime module holds no reflected test type.
	 */
	FInstancedPropertyBag MakeTestValue(float InSlice, float InX)
	{
		FInstancedPropertyBag Value;
		Value.AddProperties({
			FPropertyBagPropertyDesc(TEXT("Slice"), EPropertyBagPropertyType::Float),
			FPropertyBagPropertyDesc(TEXT("X"), EPropertyBagPropertyType::Float) });
		Value.SetValueFloat(TEXT("Slice"), InSlice);
		Value.SetValueFloat(TEXT("X"), InX);
		return Value;
	}

	/** The float InName of InValue, a value of the test struct; 0 when it has none. */
	float ReadFloat(FConstStructView InValue, FName InName)
	{
		const FFloatProperty* Property = InValue.IsValid() ? CastField<FFloatProperty>(InValue.GetScriptStruct()->FindPropertyByName(InName)) : nullptr;
		return Property ? Property->GetPropertyValue_InContainer(InValue.GetMemory()) : 0.0f;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditLeafStructRegistryTest,
	"CharacterCreationTools.MaterialEdit.LeafStructRegistry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditLeafStructRegistryTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::LeafStructTests;

	FCharacterMaterialEditLeafStructRegistry& Registry = FCharacterMaterialEditLeafStructRegistry::Get();
	const FInstancedPropertyBag DefaultValue = MakeTestValue(0.0f, 0.0f);
	const UScriptStruct* TestStruct = DefaultValue.GetPropertyBagStruct();
	TestTrue(TEXT("FLinearColor is a seeded leaf"), Registry.IsLeafValueStruct(TBaseStructure<FLinearColor>::Get()));
	TestTrue(TEXT("Selection states are a seeded leaf"), Registry.IsLeafValueStruct(FCharacterMaterialEditTextureSelectionState::StaticStruct()));
	if (!TestFalse(TEXT("The test struct starts as a grouping struct"), Registry.IsLeafValueStruct(TestStruct)))
	{
		return false;
	}

	TStrongObjectPtr<UCharacterMaterialEditConfig> Config(NewObject<UCharacterMaterialEditConfig>());
	Config->CustomPropertiesStruct.AddProperties({
		FPropertyBagPropertyDesc(TEXT("Gloss"), EPropertyBagPropertyType::Float),
		FPropertyBagPropertyDesc(TEXT("Inputs"), EPropertyBagPropertyType::Struct, TestStruct) });

	TestTrue(TEXT("A grouping struct's floats are UV options"), Config->GetScalarFloatOptions().Contains(TEXT("Inputs.Slice")));
	TestTrue(TEXT("A grouping struct's floats are direct options"), Config->GetPropertyOptions().Contains(TEXT("Inputs.Slice")));

	FCharacterMaterialEditLeafStruct LeafStruct;
	LeafStruct.bDirectSource = false;
	Registry.Register(TestStruct, MoveTemp(LeafStruct));
	ON_SCOPE_EXIT
	{
		Registry.Unregister(TestStruct);
	};

	TestTrue(TEXT("A registered struct is a leaf"), UCharacterMaterialEditConfig::IsLeafValueStruct(TestStruct));
	TestEqual(TEXT("A leaf is not descended into for UV options"), Config->GetScalarFloatOptions(), TArray<FName>({ TEXT("Gloss") }));
	TestEqual(TEXT("A leaf that is not a direct source is no direct option"), Config->GetPropertyOptions(), TArray<FName>({ TEXT("Gloss") }));
	TestEqual(TEXT("A leaf is listed as one value of its type"), Config->GetStructPropertyOptions(TestStruct), TArray<FName>({ TEXT("Inputs") }));

	FInstancedPropertyBag State = Config->CustomPropertiesStruct;
	const FInstancedPropertyBag Value = MakeTestValue(0.5f, 0.25f);
	State.SetValueStruct(TEXT("Inputs"), Value.GetValue());
	TestFalse(TEXT("Reconciling a leaf without a hook changes nothing"), Config->ReconcileState(State));

	FCharacterMaterialEditApplyContext Context;
	Context.StateView = State.GetValue();
	const FConstStructView ReadValue = Context.TryReadStruct(TEXT("Inputs"), TestStruct);
	if (TestTrue(TEXT("TryReadStruct reads the value"), ReadValue.IsValid() && ReadValue.GetScriptStruct() == TestStruct))
	{
		TestEqual(TEXT("TryReadStruct reads the stored Slice"), ReadFloat(ReadValue, TEXT("Slice")), 0.5f);
		TestEqual(TEXT("TryReadStruct reads the stored X"), ReadFloat(ReadValue, TEXT("X")), 0.25f);
	}
	TestFalse(TEXT("TryReadStruct refuses another type"), Context.TryReadStruct(TEXT("Inputs"), TBaseStructure<FLinearColor>::Get()).IsValid());
	TestFalse(TEXT("TryReadStruct refuses a non-struct property"), Context.TryReadStruct(TEXT("Gloss"), TestStruct).IsValid());
	TestFalse(TEXT("TryReadStruct refuses a missing path"), Context.TryReadStruct(TEXT("Missing"), TestStruct).IsValid());
	return true;
}

#endif
