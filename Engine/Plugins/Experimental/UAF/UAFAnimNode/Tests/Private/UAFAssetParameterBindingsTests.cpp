// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHarness.h"

#include "AnimNextRigVMAsset.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "EngineLogs.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AssertionMacros.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAFAssetInstance.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Variables/AnimNextSharedVariables.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/UAFVariableScope.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests
{

// Friend of UUAFRigVMAsset that authors compiled variable data by hand, in place of the editor compiler.
// The Refresh tests live in the editor automation suite (UAFAssetParameterBindingsRefreshTest.cpp), because Refresh is editor-only and this target builds without WITH_EDITOR.
struct FAssetParameterBindingsTestFixture
{
	struct FVariable
	{
		FName Name;
		EPropertyBagPropertyType Type;
		EUAFVariableScope Scope;
	};

	static UUAFSharedVariables* CreateAsset(TConstArrayView<FVariable> InVariables)
	{
		UUAFSharedVariables* Asset = NewObject<UUAFSharedVariables>(GetTransientPackage());

		TArray<FPropertyBagPropertyDesc> Descs;
		for (const FVariable& Variable : InVariables)
		{
			Descs.Emplace(Variable.Name, Variable.Type);
			Asset->VariableScopes.Add(Variable.Name, Variable.Scope);
		}
		Asset->VariableDefaults.AddProperties(Descs);

		// PostLoad and the editor compiler build the name index, and an asset built by hand gets neither.
		Asset->RebuildVariableNameIndex();

		return Asset;
	}

	static FInstancedPropertyBag& GetVariableDefaults(UUAFRigVMAsset& InAsset)
	{
		return InAsset.VariableDefaults;
	}
};

namespace
{

using FFixture = FAssetParameterBindingsTestFixture;

// A Speed (float) and Count (int32) parameter, plus an Internal variable that must not be exposed.
UUAFSharedVariables* CreateParameterAsset()
{
	UUAFSharedVariables* Asset = FFixture::CreateAsset(
		{
			{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
			{ TEXT("Count"), EPropertyBagPropertyType::Int32, EUAFVariableScope::Parameter },
			{ TEXT("Hidden"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal },
		});

	FInstancedPropertyBag& Defaults = FFixture::GetVariableDefaults(*Asset);
	Defaults.SetValueFloat(TEXT("Speed"), 1.0f);
	Defaults.SetValueInt32(TEXT("Count"), 3);
	Defaults.SetValueFloat(TEXT("Hidden"), 2.0f);
	return Asset;
}

template<typename BindableType>
BindableType& AddBinding(FUAFAssetParameterBindings& InBindings, FName InName)
{
	InBindings.Bindings.AddProperty(InName, EPropertyBagPropertyType::Struct, BindableType::StaticStruct());
	TValueOrError<BindableType*, EPropertyBagResult> Bindable = InBindings.Bindings.GetValueStruct<BindableType>(InName);
	check(Bindable.HasValue());
	return *Bindable.GetValue();
}

template<typename ValueType>
ValueType GetVar(const FUAFAssetInstance& InInstance, const UObject* InAsset, FName InName)
{
	ValueType Value = ValueType(-1);
	InInstance.GetVariable(FAnimNextVariableReference::FromName(InName, InAsset), Value);
	return Value;
}

} // namespace

TEST_CASE("AssetParameterBindings::ConstantsAreWrittenPerInstance", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFSharedVariables* Asset = CreateParameterAsset();

	FUAFAssetParameterBindings BindingsA;
	AddBinding<FBindableFloat>(BindingsA, TEXT("Speed")).SetConstantValue(5.0f);

	FUAFAssetParameterBindings BindingsB;
	AddBinding<FBindableFloat>(BindingsB, TEXT("Speed")).SetConstantValue(7.0f);

	FUAFAssetInstance InstanceA(Asset, nullptr);
	FUAFAssetInstance InstanceB(Asset, nullptr);

	FAssetParameterBindingsInstance ApplyA;
	ApplyA.Initialize(BindingsA, InstanceA, nullptr);
	FAssetParameterBindingsInstance ApplyB;
	ApplyB.Initialize(BindingsB, InstanceB, nullptr);

	CHECK(GetVar<float>(InstanceA, Asset, TEXT("Speed")) == 5.0f);
	CHECK(GetVar<float>(InstanceB, Asset, TEXT("Speed")) == 7.0f);

	// A constant applies once, so Update leaves the value Initialize wrote.
	BindingsA.Bindings.GetValueStruct<FBindableFloat>(TEXT("Speed")).GetValue()->SetConstantValue(11.0f);
	ApplyA.Update(InstanceA, nullptr);
	CHECK(GetVar<float>(InstanceA, Asset, TEXT("Speed")) == 5.0f);
}

TEST_CASE("AssetParameterBindings::ParametersAreReadOnlyInsideUAF", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFSharedVariables* Asset = CreateParameterAsset();

	FUAFAssetParameterBindings Bindings;
	AddBinding<FBindableFloat>(Bindings, TEXT("Speed")).SetConstantValue(5.0f);

	FUAFAssetInstance Instance(Asset, nullptr);
	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Instance, nullptr);

	const FAnimNextVariableReference Speed = FAnimNextVariableReference::FromName(TEXT("Speed"), Asset);
	const FAnimNextVariableReference Hidden = FAnimNextVariableReference::FromName(TEXT("Hidden"), Asset);

	// Each refused write logs an expected warning.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogAnimation, ELogVerbosity::Error);

	SECTION("SetVariable rejects a Parameter")
	{
		CHECK(Instance.SetVariable(Speed, 9.0f) == EPropertyBagResult::PropertyNotFound);
		CHECK(GetVar<float>(Instance, Asset, TEXT("Speed")) == 5.0f);
	}

	SECTION("AccessVariable rejects a Parameter")
	{
		bool bCalled = false;
		CHECK(Instance.AccessVariable<float>(Speed, [&bCalled](float&) { bCalled = true; }) == EPropertyBagResult::PropertyNotFound);
		CHECK_FALSE(bCalled);
	}

	SECTION("WriteVariableProperty rejects a Parameter")
	{
		bool bCalled = false;
		CHECK(Instance.WriteVariableProperty(Speed, [&bCalled](const FProperty*, TArrayView<uint8>) { bCalled = true; }) == EPropertyBagResult::PropertyNotFound);
		CHECK_FALSE(bCalled);
	}

	SECTION("ReadVariable reads a Parameter in place")
	{
		float Value = 0.0f;
		CHECK(Instance.ReadVariable<float>(Speed, [&Value](const float& InValue) { Value = InValue; }) == EPropertyBagResult::Success);
		CHECK(Value == 5.0f);
	}

	SECTION("A Parameter stays readable")
	{
		float Value = 0.0f;
		CHECK(Instance.AccessVariableProperty(Speed, [&Value](const FProperty*, TArrayView<uint8> InData) { Value = *reinterpret_cast<const float*>(InData.GetData()); }) == EPropertyBagResult::Success);
		CHECK(Value == 5.0f);
	}

	SECTION("An Internal variable stays writable")
	{
		CHECK(Instance.SetVariable(Hidden, 9.0f) == EPropertyBagResult::Success);
		CHECK(GetVar<float>(Instance, Asset, TEXT("Hidden")) == 9.0f);

		CHECK(Instance.WriteVariableProperty(Hidden, [](const FProperty*, TArrayView<uint8> InData) { *reinterpret_cast<float*>(InData.GetData()) = 4.0f; }) == EPropertyBagResult::Success);
		CHECK(GetVar<float>(Instance, Asset, TEXT("Hidden")) == 4.0f);
	}
}

TEST_CASE("AssetParameterBindings::BoundEntriesTrackTheirSource", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFSharedVariables* Asset = CreateParameterAsset();
	UUAFSharedVariables* HostAsset = FFixture::CreateAsset({ { TEXT("HostSpeed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueFloat(TEXT("HostSpeed"), 10.0f);

	FUAFAssetInstance Host(HostAsset, nullptr);
	FUAFAssetInstance Target(Asset, &Host);

	FUAFAssetParameterBindings Bindings;
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = FAnimNextVariableReference::FromName(TEXT("HostSpeed"), HostAsset);
		AddBinding<FBindableFloat>(Bindings, TEXT("Speed")).SetBinding(MoveTemp(Binding));
	}

	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Target, &Host);
	CHECK(GetVar<float>(Target, Asset, TEXT("Speed")) == 10.0f);

	CHECK(Host.SetVariable(FAnimNextVariableReference::FromName(TEXT("HostSpeed"), HostAsset), 20.0f) == EPropertyBagResult::Success);
	CHECK(GetVar<float>(Target, Asset, TEXT("Speed")) == 10.0f);

	Apply.Update(Target, &Host);
	CHECK(GetVar<float>(Target, Asset, TEXT("Speed")) == 20.0f);
}

TEST_CASE("AssetParameterBindings::StaleEntriesAreSkipped", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFSharedVariables* Asset = CreateParameterAsset();

	FUAFAssetParameterBindings Bindings;
	// Hidden is not a Parameter.
	AddBinding<FBindableFloat>(Bindings, TEXT("Hidden")).SetConstantValue(50.0f);
	// Speed's type no longer matches the bindable.
	AddBinding<FBindableInt32>(Bindings, TEXT("Speed")).SetConstantValue(60);
	// The asset has no variable named Missing.
	AddBinding<FBindableFloat>(Bindings, TEXT("Missing")).SetConstantValue(70.0f);

	FUAFAssetInstance Instance(Asset, nullptr);
	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Instance, nullptr);

	CHECK(GetVar<float>(Instance, Asset, TEXT("Hidden")) == 2.0f);
	CHECK(GetVar<float>(Instance, Asset, TEXT("Speed")) == 1.0f);
}

TEST_CASE("AssetParameterBindings::UpdateHoldsValuesAfterTheBagChanges", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFSharedVariables* Asset = CreateParameterAsset();
	UUAFSharedVariables* HostAsset = FFixture::CreateAsset({ { TEXT("HostSpeed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueFloat(TEXT("HostSpeed"), 10.0f);

	FUAFAssetInstance Host(HostAsset, nullptr);
	FUAFAssetInstance Target(Asset, &Host);

	FUAFAssetParameterBindings Bindings;
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = FAnimNextVariableReference::FromName(TEXT("HostSpeed"), HostAsset);
		AddBinding<FBindableFloat>(Bindings, TEXT("Speed")).SetBinding(MoveTemp(Binding));
	}

	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Target, &Host);
	CHECK(GetVar<float>(Target, Asset, TEXT("Speed")) == 10.0f);

	// A new entry gives the bag a new layout, so the cached entries no longer address it.
	AddBinding<FBindableInt32>(Bindings, TEXT("Count"));
	CHECK(Host.SetVariable(FAnimNextVariableReference::FromName(TEXT("HostSpeed"), HostAsset), 20.0f) == EPropertyBagResult::Success);
	Apply.Update(Target, &Host);
	CHECK(GetVar<float>(Target, Asset, TEXT("Speed")) == 10.0f);

	// Initializing again picks up the new layout.
	Apply.Initialize(Bindings, Target, &Host);
	Apply.Update(Target, &Host);
	CHECK(GetVar<float>(Target, Asset, TEXT("Speed")) == 20.0f);
}

TEST_CASE("AssetParameterBindings::EmptyBagAppliesNothing", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFSharedVariables* Asset = CreateParameterAsset();

	FUAFAssetParameterBindings Bindings;
	FUAFAssetInstance Instance(Asset, nullptr);
	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Instance, nullptr);
	Apply.Update(Instance, nullptr);

	CHECK(GetVar<float>(Instance, Asset, TEXT("Speed")) == 1.0f);
	CHECK(GetVar<int32>(Instance, Asset, TEXT("Count")) == 3);
}

TEST_CASE("AssetParameterBindings::BoolParameterIsWritten", "[UAF][UAFAnimNode][unit][MustPass]")
{
	UUAFSharedVariables* Asset = FFixture::CreateAsset(
		{
			{ TEXT("Enabled"), EPropertyBagPropertyType::Bool, EUAFVariableScope::Parameter },
			{ TEXT("Visible"), EPropertyBagPropertyType::Bool, EUAFVariableScope::Parameter },
		});

	FUAFAssetParameterBindings Bindings;
	AddBinding<FBindableBool>(Bindings, TEXT("Enabled")).SetConstantValue(true);

	FUAFAssetInstance Instance(Asset, nullptr);
	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Instance, nullptr);

	CHECK(GetVar<bool>(Instance, Asset, TEXT("Enabled")));
	// GetVar returns true when the read fails, so this also checks that Visible exists.
	CHECK_FALSE(GetVar<bool>(Instance, Asset, TEXT("Visible")));
}

} // namespace UE::UAF::Tests
