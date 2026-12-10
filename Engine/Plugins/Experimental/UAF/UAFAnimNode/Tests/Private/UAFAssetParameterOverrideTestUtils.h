// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Fixture and helpers for the tests of the Asset Parameter Override and of the descs that build one.

#include "AnimNextRigVMAsset.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Misc/AssertionMacros.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimNodeFactory.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFAssetParameterOverrideNode.h"
#include "UAF/AnimNodes/UAFAssetPlayerNode.h"
#include "UAF/AnimNodes/UAFModifierInputNode.h"
#include "UAF/AnimNodes/UAFModifierTreeNode.h"
#include "UAFAssetInstance.h"
#include "UAFModifierTreeNodeTestTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Variables/AnimNextSharedVariables.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Tests
{

// Friend of UUAFRigVMAsset that authors compiled variable data by hand, in place of the editor compiler.
struct FAssetParameterOverrideTestFixture
{
	struct FVariable
	{
		FName Name;
		EPropertyBagPropertyType Type;
		EUAFVariableScope Scope;

		// The struct, enum or class of the variable, for the types that have one.
		const UObject* TypeObject = nullptr;
	};

	template<typename AssetType>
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

namespace AssetParameterOverrideTests
{

using FFixture = FAssetParameterOverrideTestFixture;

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

inline FUAFPropertyBinding MakeVariableBinding(const UObject* InAsset, FName InName)
{
	FUAFPropertyBinding Binding;
	Binding.SourceType = EUAFBindingSourceType::Variable;
	Binding.SourceVariable = FAnimNextVariableReference::FromName(InName, InAsset);
	return Binding;
}

// A leaf that records the variables owner it is built and updated with, under InTag.
inline TInstancedStruct<FUAFAnimNodeDesc> MakeProbe(ModifierTreeTests::FObservationLog& InLog, int32 InTag)
{
	FUAFModifierTreeTestLeafDesc Leaf;
	Leaf.Tag = InTag;
	Leaf.Log = &InLog;
	return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFModifierTreeTestLeafDesc>(Leaf);
}

inline TInstancedStruct<FUAFAnimNodeDesc> MakeAssetPlayer(UObject* InAsset)
{
	FUAFAssetPlayerNodeDesc Player;
	Player.Asset.SetConstantValue(InAsset);
	return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetPlayerNodeDesc>(Player);
}

// An override node that wraps InInput, with a constant Speed of InSpeed.
inline TInstancedStruct<FUAFAnimNodeDesc> MakeOverride(const TInstancedStruct<FUAFAnimNodeDesc>& InInput, float InSpeed)
{
	FUAFAssetParameterOverrideNodeDesc Override;
	AddBinding<FBindableFloat>(Override.Parameters, TEXT("Speed")).SetConstantValue(InSpeed);
	Override.Input = InInput;
	return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetParameterOverrideNodeDesc>(Override);
}

// The test target loads only the UAF module, so the factory can lack the Anim Tree registration that the UAFAnimNode module makes.
// When the registration is missing, this object makes it as that module does and removes it on destruction.
struct FScopedAnimTreeFactory
{
	FScopedAnimTreeFactory()
	{
		if (!FUAFAnimNodeFactory::IsAssetRegistered(UUAFAnimTree::StaticClass()))
		{
			RegisteredPath = FUAFAnimNodeFactory::RegisterAsset(UUAFAnimTree::StaticClass(), [](UObject* Object, FUAFAnimGraphUpdateContext& Context)
			{
				return MakeAnimNode<FUAFAnimTreeNode>(Context, CastChecked<UUAFAnimTree>(Object));
			});
		}
	}

	~FScopedAnimTreeFactory()
	{
		if (RegisteredPath.IsValid())
		{
			FUAFAnimNodeFactory::UnregisterAsset(RegisteredPath);
		}
	}

	UE_NONCOPYABLE(FScopedAnimTreeFactory);

	FTopLevelAssetPath RegisteredPath;
};

// Builds and updates a desc under a host variables owner of its own.
// Anim nodes must be destroyed inside a live update context, so the destructor makes one.
struct FOverrideTestGraph
{
	FScopedAnimTreeFactory Factory;
	ModifierTreeTests::FObservationLog Log;
	TArray<TStrongObjectPtr<UUAFRigVMAsset>> Assets;
	FUAFAssetInstance Host;
	FUAFAnimNodeReferenceCollector GCReferences;
	TInstancedStruct<FUAFAnimNodeDesc> RootDesc;
	FUAFAnimNodePtr Root;

	~FOverrideTestGraph()
	{
		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		Root = nullptr;
	}

	// An Anim Tree with a Speed (float, default 1) and a Count (int32, default 3) parameter, whose root is a probe with InTag.
	// The probe records the instance of the tree as its variables owner.
	UUAFAnimTree* MakeTree(int32 InTag)
	{
		return MakeTree(MakeProbe(Log, InTag));
	}

	UUAFAnimTree* MakeTree(const TInstancedStruct<FUAFAnimNodeDesc>& InRoot, EUAFAnimTreeInputKind InInputKind = EUAFAnimTreeInputKind::Standalone)
	{
		UUAFAnimTree* Tree = FFixture::CreateAsset<UUAFAnimTree>(
			{
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("Count"), EPropertyBagPropertyType::Int32, EUAFVariableScope::Parameter },
			});
		FFixture::GetVariableDefaults(*Tree).SetValueFloat(TEXT("Speed"), 1.0f);
		FFixture::GetVariableDefaults(*Tree).SetValueInt32(TEXT("Count"), 3);
		Tree->NodeDesc = FUAFAnimNodeDescEx::Make(InRoot, {});
		Tree->InputKind = InInputKind;
		Assets.Emplace(Tree);
		return Tree;
	}

	// Creates an asset with InVariables for the host.
	// The caller initializes Host from it.
	UUAFSharedVariables* MakeHost(TConstArrayView<FFixture::FVariable> InVariables)
	{
		UUAFSharedVariables* HostAsset = FFixture::CreateAsset<UUAFSharedVariables>(InVariables);
		Assets.Emplace(HostAsset);
		return HostAsset;
	}

	void Build()
	{
		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		Root = RootDesc.Get().CreateInstance(Context);
	}

	void Update()
	{
		Log.ResetUpdates();
		FUAFAnimGraphUpdateContext Context(nullptr, &Host, GCReferences, 0.0f);
		UpdateGraph(Context, *Root);
	}

	// The instance that the probe with InTag was last built in, or null if it was not built.
	const FUAFAssetInstance* GetBuildOwner(int32 InTag) const
	{
		return Log.ConstructionVariablesOwners.FindRef(InTag);
	}
};

} // namespace AssetParameterOverrideTests

} // namespace UE::UAF::Tests

