// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "AnimNextRigVMAsset.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "EngineLogs.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AssertionMacros.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFSubTreeInputNode.h"
#include "UAFAssetInstance.h"
#include "UAFModifierTreeNodeTestTypes.h"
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

		// The struct, enum or class of the variable, for the types that have one.
		const UObject* TypeObject = nullptr;
	};

	template<typename AssetType = UUAFSharedVariables>
	static AssetType* CreateAsset(TConstArrayView<FVariable> InVariables)
	{
		AssetType* Asset = NewObject<AssetType>(GetTransientPackage());

		TArray<FPropertyBagPropertyDesc> Descs;
		for (const FVariable& Variable : InVariables)
		{
			Descs.Emplace(Variable.Name, Variable.Type, Variable.TypeObject);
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

namespace
{

// A sub tree input that plays InDesc.
FUAFSubTreeInput MakeSubTree(const TInstancedStruct<FUAFAnimNodeDesc>& InDesc)
{
	FUAFSubTreeInput SubTreeInput;
	SubTreeInput.SetSubTree(FUAFAnimNodeDescEx::Make(InDesc, {}));
	return SubTreeInput;
}

// A leaf that records the variables owner it is built and updated with, under InTag.
TInstancedStruct<FUAFAnimNodeDesc> MakeProbe(ModifierTreeTests::FObservationLog& InLog, int32 InTag)
{
	FUAFModifierTreeTestLeafDesc Leaf;
	Leaf.Tag = InTag;
	Leaf.Log = &InLog;
	return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierTreeTestLeafDesc>(Leaf);
}

// Gives InBindings a sub tree input entry named InName whose constant is InValue.
FBindableStruct& AddPoseBinding(FUAFAssetParameterBindings& InBindings, FName InName, const FUAFSubTreeInput& InValue)
{
	FBindableStruct& Bindable = AddBinding<FBindableStruct>(InBindings, InName);
	Bindable.SetStructClass(FUAFSubTreeInput::StaticStruct());
	Bindable.SetConstantValue(FInstancedStruct::Make(InValue));
	return Bindable;
}

FUAFSubTreeInput GetSubTreeVar(const FUAFAssetInstance& InInstance, const UObject* InAsset, FName InName)
{
	FUAFSubTreeInput Value;
	InInstance.GetVariable(FAnimNextVariableReference::FromName(InName, InAsset), Value);
	return Value;
}

// An Anim Tree with a sub tree input named Input, whose root is a Sub Tree Input node bound to Input.
UUAFAnimTree* CreateInputPoseTree()
{
	UUAFAnimTree* Tree = FFixture::CreateAsset<UUAFAnimTree>({ { TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() } });

	FUAFPropertyBinding Binding;
	Binding.SourceType = EUAFBindingSourceType::Variable;
	Binding.SourceVariable = FAnimNextVariableReference::FromName(TEXT("Input"), Tree);

	FUAFSubTreeInputNodeDesc InputPose;
	InputPose.Input.SetBinding(MoveTemp(Binding));
	Tree->NodeDesc = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSubTreeInputNodeDesc>(InputPose), {});
	return Tree;
}

// Builds and updates an Anim Tree node desc under a host variables owner of its own.
// Anim nodes must be destroyed inside a live update context, so the destructor makes one.
struct FInputPoseTestGraph
{
	ModifierTreeTests::FObservationLog Log;
	FUAFAssetInstance Host;
	FUAFAnimNodeReferenceCollector GCReferences;
	FUAFAnimNodePtr Root;

	~FInputPoseTestGraph()
	{
		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		Root = nullptr;
	}

	void BuildAndUpdate(const FUAFAnimTreeNodeDesc& InTreeDesc)
	{
		{
			FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
			Root = InTreeDesc.CreateInstance(Context);
		}

		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		UpdateGraph(Context, *Root);
	}

	// The variables owner the probe with InTag was built with, or null if it was not built.
	FUAFAssetInstance* GetBuildOwner(int32 InTag) const
	{
		return Log.ConstructionVariablesOwners.FindRef(InTag);
	}

	// The variables owner the probe with InTag was last updated with, or null if it was not updated.
	FUAFAssetInstance* GetUpdateOwner(int32 InTag) const
	{
		const ModifierTreeTests::FNodeObservation* Update = Log.FindUpdate(InTag);
		return Update != nullptr ? Update->VariablesOwner : nullptr;
	}
};

} // namespace

TEST_CASE("AssetParameterBindings::SubTreeInputIsAppliedOnceAndMarkedAsFromTheHost", "[UAF][UAFAnimNode][unit][MustPass]")
{
	ModifierTreeTests::FObservationLog Log;
	UUAFSharedVariables* Asset = FFixture::CreateAsset({ { TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() } });
	UUAFSharedVariables* HostAsset = FFixture::CreateAsset({ { TEXT("HostPose"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Internal, FUAFSubTreeInput::StaticStruct() } });
	FFixture::GetVariableDefaults(*HostAsset).SetValueStruct(TEXT("HostPose"), FConstStructView::Make(MakeSubTree(MakeProbe(Log, 1))));

	FUAFAssetInstance Host(HostAsset, nullptr);
	FUAFAssetInstance Target(Asset, &Host);

	FUAFAssetParameterBindings Bindings;
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::Variable;
		Binding.SourceVariable = FAnimNextVariableReference::FromName(TEXT("HostPose"), HostAsset);
		AddPoseBinding(Bindings, TEXT("Input"), FUAFSubTreeInput()).SetBinding(MoveTemp(Binding));
	}

	CHECK_FALSE(GetSubTreeVar(Target, Asset, TEXT("Input")).IsSuppliedByHost());

	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Target, &Host);
	const FUAFSubTreeInput Applied = GetSubTreeVar(Target, Asset, TEXT("Input"));
	CHECK(Applied.HasSubTree());
	CHECK(Applied.IsSuppliedByHost());

	// An Input Pose reads its pose once, so an update does not copy the pose again.
	CHECK(Host.SetVariable(FAnimNextVariableReference::FromName(TEXT("HostPose"), HostAsset), FUAFSubTreeInput()) == EPropertyBagResult::Success);
	Apply.Update(Target, &Host);
	CHECK(GetSubTreeVar(Target, Asset, TEXT("Input")).HasSubTree());
}

TEST_CASE("AssetParameterBindings::EmptySubTreeInputKeepsTheDefault", "[UAF][UAFAnimNode][unit][MustPass]")
{
	ModifierTreeTests::FObservationLog Log;
	UUAFSharedVariables* Asset = FFixture::CreateAsset({ { TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() } });
	FFixture::GetVariableDefaults(*Asset).SetValueStruct(TEXT("Input"), FConstStructView::Make(MakeSubTree(MakeProbe(Log, 1))));

	FUAFAssetParameterBindings Bindings;
	AddPoseBinding(Bindings, TEXT("Input"), FUAFSubTreeInput());

	FUAFAssetInstance Instance(Asset, nullptr);
	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Instance, nullptr);

	const FUAFSubTreeInput Value = GetSubTreeVar(Instance, Asset, TEXT("Input"));
	CHECK(Value.HasSubTree());
	CHECK_FALSE(Value.IsSuppliedByHost());
}

TEST_CASE("AssetParameterBindings::SubTreeInputSharesTheConstantSubTreeWithTheVariable", "[UAF][UAFAnimNode][unit][MustPass]")
{
	ModifierTreeTests::FObservationLog Log;
	UUAFSharedVariables* Asset = FFixture::CreateAsset({ { TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() } });

	FUAFAssetParameterBindings Bindings;
	const FBindableStruct& Bindable = AddPoseBinding(Bindings, TEXT("Input"), MakeSubTree(MakeProbe(Log, 1)));
	const FUAFSubTreeInput* Constant = Bindable.GetConstantValue().GetPtr<FUAFSubTreeInput>();
	REQUIRE(Constant != nullptr);
	REQUIRE(Constant->HasSubTree());

	FUAFAssetInstance Instance(Asset, nullptr);
	FAssetParameterBindingsInstance Apply;
	Apply.Initialize(Bindings, Instance, nullptr);

	// Applying the constant copies the pointer, not the node tree.
	CHECK(GetSubTreeVar(Instance, Asset, TEXT("Input")).GetSharedSubTree() == Constant->GetSharedSubTree());
}

TEST_CASE("FUAFSubTreeInputNode.HostSuppliedPoseUsesTheHostVariables", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FInputPoseTestGraph Graph;
	UUAFAnimTree* Tree = CreateInputPoseTree();

	FUAFAnimTreeNodeDesc TreeDesc;
	TreeDesc.AnimTree = Tree;
	AddPoseBinding(TreeDesc.Parameters, TEXT("Input"), MakeSubTree(MakeProbe(Graph.Log, 1)));
	Graph.BuildAndUpdate(TreeDesc);

	// The host authored the pose, so the pose reads the host's variables.
	CHECK(Graph.GetBuildOwner(1) == &Graph.Host);
	CHECK(Graph.GetUpdateOwner(1) == &Graph.Host);
}

TEST_CASE("FUAFSubTreeInputNode.DefaultPoseUsesTheTreeVariables", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FInputPoseTestGraph Graph;
	UUAFAnimTree* Tree = CreateInputPoseTree();
	FFixture::GetVariableDefaults(*Tree).SetValueStruct(TEXT("Input"), FConstStructView::Make(MakeSubTree(MakeProbe(Graph.Log, 1))));

	// No entry for Input, as when an Asset Player plays the tree.
	FUAFAnimTreeNodeDesc TreeDesc;
	TreeDesc.AnimTree = Tree;
	Graph.BuildAndUpdate(TreeDesc);

	// The tree authored its own default, so the default reads the tree's variables.
	const FUAFAssetInstance* BuildOwner = Graph.GetBuildOwner(1);
	REQUIRE(BuildOwner != nullptr);
	CHECK(BuildOwner != &Graph.Host);
	CHECK(BuildOwner->GetAssetObject() == Tree);
	CHECK(Graph.GetUpdateOwner(1) == BuildOwner);
}

TEST_CASE("FUAFSubTreeInputNode.UnlinkedPoseInputPlaysTheDefault", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FInputPoseTestGraph Graph;
	UUAFAnimTree* Tree = CreateInputPoseTree();
	FFixture::GetVariableDefaults(*Tree).SetValueStruct(TEXT("Input"), FConstStructView::Make(MakeSubTree(MakeProbe(Graph.Log, 1))));

	// An unlinked pose input compiles to an entry that holds an empty sub tree.
	FUAFAnimTreeNodeDesc TreeDesc;
	TreeDesc.AnimTree = Tree;
	AddPoseBinding(TreeDesc.Parameters, TEXT("Input"), FUAFSubTreeInput());
	Graph.BuildAndUpdate(TreeDesc);

	CHECK(Graph.Log.CountConstructed(1) == 1);
	const FUAFAssetInstance* BuildOwner = Graph.GetBuildOwner(1);
	CHECK((BuildOwner != nullptr && BuildOwner->GetAssetObject() == Tree));
}

} // namespace UE::UAF::Tests
