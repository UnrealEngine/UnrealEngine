// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"

#include "AnimNextRigVMAsset.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFBindableUtils.h"
#include "Containers/Set.h"
#include "Misc/ScopeExit.h"
#include "Param/ParamType.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/NonNullPointer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAFAssetInstance.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"
#include "Variables/UAFVariableScope.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAssetParameterBindings)

namespace UE::UAF::Private
{
	// True if InDesc holds a single bindable, rather than a container of them or another type.
	static bool IsBindableEntry(const FPropertyBagPropertyDesc& InDesc)
	{
		const UScriptStruct* ValueStruct = Cast<UScriptStruct>(InDesc.ValueTypeObject);
		return InDesc.ValueType == EPropertyBagPropertyType::Struct
			&& InDesc.ContainerTypes.IsEmpty()
			&& ValueStruct != nullptr
			&& ValueStruct->IsChildOf(FBindableValueBase::StaticStruct());
	}

	// InBindable as a sub tree input entry: a struct bindable that holds a FUAFSubTreeInput.
	// Null for every other entry.
	static const FBindableStruct* AsPoseEntry(const UScriptStruct* InBindableStruct, const FBindableValueBase& InBindable)
	{
		if (InBindableStruct != FBindableStruct::StaticStruct())
		{
			return nullptr;
		}

		const FBindableStruct& Bindable = static_cast<const FBindableStruct&>(InBindable);
		return Bindable.GetStructClass() == FUAFSubTreeInput::StaticStruct() ? &Bindable : nullptr;
	}

#if WITH_EDITOR
	// Gives InBindable the constant that a new entry starts with.
	// A sub tree input starts with an empty sub tree, so the asset's own default plays, in the asset's scope, until a host sets a pose.
	// A copy of that default would go stale when the asset changes, and a Sub Tree Input node would resolve it against the host's variables.
	// Every other entry starts with a copy of the variable's default.
	static void SetInitialConstant(FBindableValueBase& InBindable, TNonNullPtr<const UScriptStruct> InBindableStruct, TNonNullPtr<const FProperty> InVariableProperty,
		TNonNullPtr<const uint8> InVariableDefaults)
	{
		if (AsPoseEntry(InBindableStruct, InBindable) != nullptr)
		{
			static_cast<FBindableStruct&>(InBindable).SetConstantValue(FInstancedStruct::Make(FUAFSubTreeInput()));
			return;
		}

		const uint8* DefaultValue = InVariableDefaults.Get() + InVariableProperty->GetOffset_ForInternal();
		BindableValue::SetBindableConstantFromMemory(InBindable, InBindableStruct, InVariableProperty, DefaultValue);
	}

	// The names of the entries in InBindings that have a binding.
	static TArray<FName> GetBoundNames(const FInstancedPropertyBag& InBindings)
	{
		TArray<FName> BoundNames;
		if (const UPropertyBag* BindingsStruct = InBindings.GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& BindingDesc : BindingsStruct->GetPropertyDescs())
			{
				TValueOrError<FBindableValueBase*, EPropertyBagResult> Bindable = InBindings.GetValueStruct<FBindableValueBase>(BindingDesc);
				if (Bindable.HasValue() && Bindable.GetValue()->HasBinding())
				{
					BoundNames.Add(BindingDesc.Name);
				}
			}
		}
		return BoundNames;
	}

	// True if InBindings holds exactly the entries of InDescs, in the same order.
	static bool HasSameEntries(const FInstancedPropertyBag& InBindings, TConstArrayView<FPropertyBagPropertyDesc> InDescs)
	{
		const UPropertyBag* BindingsStruct = InBindings.GetPropertyBagStruct();
		const TConstArrayView<FPropertyBagPropertyDesc> ExistingDescs = BindingsStruct != nullptr ? BindingsStruct->GetPropertyDescs() : TConstArrayView<FPropertyBagPropertyDesc>();
		if (ExistingDescs.Num() != InDescs.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < InDescs.Num(); ++Index)
		{
			if (ExistingDescs[Index].Name != InDescs[Index].Name)
			{
				return false;
			}
		}
		return true;
	}
#endif
}

#if WITH_EDITOR
bool FUAFAssetParameterBindings::Refresh(const UUAFRigVMAsset* InAsset, TArray<FName>* OutDroppedBindings)
{
	using namespace UE::UAF;

	const TArray<FName> BoundBefore = OutDroppedBindings != nullptr ? Private::GetBoundNames(Bindings) : TArray<FName>();
	ON_SCOPE_EXIT
	{
		if (OutDroppedBindings != nullptr)
		{
			const TArray<FName> BoundAfter = Private::GetBoundNames(Bindings);
			for (const FName BoundName : BoundBefore)
			{
				if (!BoundAfter.Contains(BoundName))
				{
					OutDroppedBindings->Add(BoundName);
				}
			}
		}
	};

	// No asset, or an asset with no variables, has no parameters
	const UPropertyBag* VariablesStruct = InAsset != nullptr ? InAsset->GetInternalVariableDefaults().GetPropertyBagStruct() : nullptr;
	if (VariablesStruct == nullptr)
	{
		const bool bChanged = Bindings.GetNumPropertiesInBag() > 0;
		Bindings.Reset();
		return bChanged;
	}

	const FInstancedPropertyBag& VariableDefaults = InAsset->GetInternalVariableDefaults();

	// Carry over existing entries that still match, so they keep their values.
	TArray<FPropertyBagPropertyDesc> NewDescs;
	TSet<FName> NewEntries;
	for (const FPropertyBagPropertyDesc& VariableDesc : VariablesStruct->GetPropertyDescs())
	{
		if (!IsParameter(InAsset->GetVariableScope(VariableDesc.Name)))
		{
			continue;
		}

		const UScriptStruct* BindableStruct = BindableValue::FindBindableStructForProperty(VariableDesc.CachedProperty);
		if (BindableStruct == nullptr)
		{
			continue;
		}

		const FPropertyBagPropertyDesc* ExistingDesc = Bindings.FindPropertyDescByName(VariableDesc.Name);
		if (ExistingDesc != nullptr && ExistingDesc->ValueTypeObject == BindableStruct && Private::IsBindableEntry(*ExistingDesc))
		{
			NewDescs.Add(*ExistingDesc);
		}
		else
		{
			NewDescs.Emplace(VariableDesc.Name, EPropertyBagPropertyType::Struct, BindableStruct);
			NewEntries.Add(VariableDesc.Name);
		}
	}

	if (NewDescs.IsEmpty())
	{
		const bool bChanged = Bindings.GetNumPropertiesInBag() > 0;
		Bindings.Reset();
		return bChanged;
	}

	// Rebuild the bag only when the layout changed, so a no-op refresh leaves the bag untouched.
	bool bChanged = !NewEntries.IsEmpty() || !Private::HasSameEntries(Bindings, NewDescs);
	if (bChanged)
	{
		FInstancedPropertyBag NewBindings;
		NewBindings.AddProperties(NewDescs);
		Bindings.MigrateToNewBagInstance(NewBindings);
	}

	for (const FPropertyBagPropertyDesc& VariableDesc : VariablesStruct->GetPropertyDescs())
	{
		const FPropertyBagPropertyDesc* BindingDesc = Bindings.FindPropertyDescByName(VariableDesc.Name);
		if (BindingDesc == nullptr)
		{
			continue;
		}

		TValueOrError<FBindableValueBase*, EPropertyBagResult> BindableResult = Bindings.GetValueStruct<FBindableValueBase>(*BindingDesc);
		if (!ensure(BindableResult.HasValue()))
		{
			continue;
		}

		FBindableValueBase& Bindable = *BindableResult.GetValue();
		const UScriptStruct* BindableStruct = CastChecked<UScriptStruct>(BindingDesc->ValueTypeObject);
		const bool bTypeChanged = BindableValue::ConfigureBindableForType(Bindable, BindableStruct, FAnimNextParamType::FromProperty(VariableDesc.CachedProperty));
		const bool bIsNewEntry = NewEntries.Contains(VariableDesc.Name);

		// A variable that changed to another enum, struct or object class keeps its bindable.
		// The bindable's constant was reset to the new type's zero value, and its binding reads the old type.
		if (bTypeChanged && !bIsNewEntry)
		{
			Bindable.ClearBinding();
			bChanged = true;
		}

		if (bTypeChanged || bIsNewEntry)
		{
			Private::SetInitialConstant(Bindable, BindableStruct, VariableDesc.CachedProperty, VariableDefaults.GetValue().GetMemory());
		}
	}

	return bChanged;
}

TInstancedStruct<FBindableValueBase> FUAFAssetParameterBindings::MakeDefaultEntry(const UUAFRigVMAsset* InAsset, FName InName)
{
	using namespace UE::UAF;

	const UPropertyBag* VariablesStruct = InAsset != nullptr ? InAsset->GetInternalVariableDefaults().GetPropertyBagStruct() : nullptr;
	const FPropertyBagPropertyDesc* VariableDesc = VariablesStruct != nullptr ? VariablesStruct->FindPropertyDescByName(InName) : nullptr;
	if (VariableDesc == nullptr || VariableDesc->CachedProperty == nullptr || !IsParameter(InAsset->GetVariableScope(InName)))
	{
		return TInstancedStruct<FBindableValueBase>();
	}

	const UScriptStruct* BindableStruct = BindableValue::FindBindableStructForProperty(VariableDesc->CachedProperty);
	if (BindableStruct == nullptr)
	{
		return TInstancedStruct<FBindableValueBase>();
	}

	TInstancedStruct<FBindableValueBase> Entry;
	Entry.InitializeAsScriptStruct(BindableStruct);
	BindableValue::ConfigureBindableForType(Entry.GetMutable(), BindableStruct, FAnimNextParamType::FromProperty(VariableDesc->CachedProperty));

	Private::SetInitialConstant(Entry.GetMutable(), BindableStruct, VariableDesc->CachedProperty, InAsset->GetInternalVariableDefaults().GetValue().GetMemory());
	return Entry;
}

bool FUAFAssetParameterBindings::IsSubTreeInput(FName InName) const
{
	return FindSubTreeInputEntry(InName) != nullptr;
}

bool FUAFAssetParameterBindings::IsSubTreeInputEntry(const FPropertyBagPropertyDesc& InDesc) const
{
	if (InDesc.ValueTypeObject != FBindableStruct::StaticStruct() || !InDesc.ContainerTypes.IsEmpty())
	{
		return false;
	}

	TValueOrError<FBindableStruct*, EPropertyBagResult> Bindable = Bindings.GetValueStruct<FBindableStruct>(InDesc);
	return Bindable.HasValue() && UE::UAF::Private::AsPoseEntry(FBindableStruct::StaticStruct(), *Bindable.GetValue()) != nullptr;
}

void FUAFAssetParameterBindings::GetSubTreeInputNames(TArray<FName>& OutNames) const
{
	OutNames.Reset();
	if (const UPropertyBag* BindingsStruct = Bindings.GetPropertyBagStruct())
	{
		for (const FPropertyBagPropertyDesc& BindingDesc : BindingsStruct->GetPropertyDescs())
		{
			if (IsSubTreeInputEntry(BindingDesc))
			{
				OutNames.Add(BindingDesc.Name);
			}
		}
	}
}

FBindableStruct* FUAFAssetParameterBindings::FindSubTreeInputEntry(FName InName) const
{
	const FPropertyBagPropertyDesc* BindingDesc = Bindings.FindPropertyDescByName(InName);
	if (BindingDesc == nullptr || !IsSubTreeInputEntry(*BindingDesc))
	{
		return nullptr;
	}
	return Bindings.GetValueStruct<FBindableStruct>(*BindingDesc).GetValue();
}

const UE::UAF::FUAFAnimNodeDescEx* FUAFAssetParameterBindings::FindSubTree(FName InName) const
{
	using namespace UE::UAF;

	const FBindableStruct* Bindable = FindSubTreeInputEntry(InName);
	const FUAFSubTreeInput* SubTreeInput = Bindable != nullptr ? Bindable->GetConstantValue().GetPtr<FUAFSubTreeInput>() : nullptr;
	return SubTreeInput != nullptr ? &SubTreeInput->GetSubTree() : nullptr;
}

bool FUAFAssetParameterBindings::SetSubTreeInput(FName InName, const TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>& InPose)
{
	return SetSubTree(InName, UE::UAF::FUAFAnimNodeDescEx::Make(InPose, {}));
}

bool FUAFAssetParameterBindings::SetSubTree(FName InName, const UE::UAF::FUAFAnimNodeDescEx& InSubTree)
{
	using namespace UE::UAF;

	FBindableStruct* Bindable = FindSubTreeInputEntry(InName);
	if (Bindable == nullptr)
	{
		return false;
	}

	// An empty sub tree rather than an empty constant, so the constant keeps the type the bindable expects.
	// The constant gets a new shared sub tree, so a running instance keeps the sub tree it already holds.
	FUAFSubTreeInput SubTreeInput;
	SubTreeInput.SetSubTree(FUAFAnimNodeDescEx(InSubTree));
	Bindable->SetConstantValue(FInstancedStruct::Make(MoveTemp(SubTreeInput)));

	// The pin is the only source of a sub tree input, and a binding would win over the constant at runtime.
	Bindable->ClearBinding();
	return true;
}

void FUAFAssetParameterBindings::ResetSubTreeInputs()
{
	TArray<FName> PoseNames;
	GetSubTreeInputNames(PoseNames);
	for (const FName PoseName : PoseNames)
	{
		SetSubTreeInput(PoseName, TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>());
	}
}
#endif // WITH_EDITOR

namespace UE::UAF
{

#if WITH_EDITOR
bool RefreshParameterBindingsForCompile(FUAFAnimNodeDesc& InDesc, TArray<FName>* OutDroppedBindings)
{
	IAnimNodeDescHasParameterBindings* ParameterBindings = Cast<IAnimNodeDescHasParameterBindings>(&InDesc);
	if (ParameterBindings == nullptr || ParameterBindings->GetParameterBindingsAsset() == nullptr)
	{
		return false;
	}

	return ParameterBindings->RefreshParameterBindings(OutDroppedBindings);
}

// Refreshes the parameter bindings of every desc that InMemory holds in an instanced struct, nested descs included.
// Calls Modify on InOwnerToModify, when set, once before the first change.
static bool RefreshParameterBindingsInStruct(const UStruct* InStruct, void* InMemory, TArray<FName>* OutDroppedBindings, UObject* InOwnerToModify)
{
	// The walk reports a desc before the descs nested in it, so refreshing in reverse handles a nested desc before the desc that holds it.
	// A refresh replaces the instanced struct's memory, and the reverse order keeps the nested pointers valid until they are used.
	TArray<FInstancedStruct*> DescStructs;
	TArray<FUAFSharedAnimNodeDescEx*> SharedDescs;
	InStruct->Visit(InMemory, [&DescStructs, &SharedDescs](const FPropertyVisitorContext& Context) -> EPropertyVisitorControlFlow
	{
		const FProperty* Property = Context.Path.Top().Property;
		if (CastField<FObjectPropertyBase>(Property) || CastField<FInterfaceProperty>(Property))
		{
			return EPropertyVisitorControlFlow::StepOver;
		}

		const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (StructProperty == nullptr || Context.Data.PropertyData == nullptr)
		{
			return EPropertyVisitorControlFlow::StepInto;
		}

		// Other structs and running instances can share the node, so the refresh works on a copy of the node.
		if (StructProperty->Struct == FUAFSharedAnimNodeDescEx::StaticStruct())
		{
			SharedDescs.Add(static_cast<FUAFSharedAnimNodeDescEx*>(const_cast<void*>(Context.Data.PropertyData)));
			return EPropertyVisitorControlFlow::StepOver;
		}

		if (StructProperty->Struct == TBaseStructure<FInstancedStruct>::Get())
		{
			FInstancedStruct* InstancedStruct = static_cast<FInstancedStruct*>(const_cast<void*>(Context.Data.PropertyData));
			const UScriptStruct* HeldStruct = InstancedStruct->GetScriptStruct();
			if (HeldStruct != nullptr && HeldStruct->IsChildOf(FUAFAnimNodeDesc::StaticStruct()))
			{
				DescStructs.Add(InstancedStruct);
			}
		}

		return EPropertyVisitorControlFlow::StepInto;
	});

	bool bChanged = false;
	auto NoteChange = [&bChanged, InOwnerToModify]()
	{
		if (!bChanged && InOwnerToModify != nullptr)
		{
			InOwnerToModify->Modify();
		}
		bChanged = true;
	};

	// A shared node can sit inside a desc that the loop below replaces, so the shared nodes go first, while their pointers are valid.
	for (FUAFSharedAnimNodeDescEx* SharedDesc : SharedDescs)
	{
		FUAFAnimNodeDescEx RefreshedDesc = SharedDesc->Get();
		if (RefreshParameterBindingsInStruct(FUAFAnimNodeDescEx::StaticStruct(), &RefreshedDesc, OutDroppedBindings, nullptr))
		{
			NoteChange();
			SharedDesc->Set(MoveTemp(RefreshedDesc));
		}
	}

	for (int32 Index = DescStructs.Num() - 1; Index >= 0; --Index)
	{
		// Refresh a copy, so Modify runs before the memory changes.
		FInstancedStruct RefreshedStruct = *DescStructs[Index];
		if (RefreshParameterBindingsForCompile(RefreshedStruct.GetMutable<FUAFAnimNodeDesc>(), OutDroppedBindings))
		{
			NoteChange();
			*DescStructs[Index] = MoveTemp(RefreshedStruct);
		}
	}

	return bChanged;
}

bool RefreshParameterBindingsIn(UObject& InOwner, TArray<FName>* OutDroppedBindings)
{
	return RefreshParameterBindingsInStruct(InOwner.GetClass(), &InOwner, OutDroppedBindings, &InOwner);
}
#endif // WITH_EDITOR

void FAssetParameterBindingsInstance::Initialize(const FUAFAssetParameterBindings& InBindings, FUAFAssetInstance& InTarget, FUAFAssetInstance* InSource,
	TConstArrayView<int32> InSkippedVariableIndices, TArray<int32>* OutAppliedVariableIndices)
{
	if (OutAppliedVariableIndices != nullptr)
	{
		OutAppliedVariableIndices->Reset();
	}

	const UPropertyBag* NewBindingsStruct = InBindings.Bindings.GetPropertyBagStruct();
	Bindings = &InBindings.Bindings;
	BindingsStruct = NewBindingsStruct;
	BoundEntries.Reset();
	BoundVariableIndices.Reset();

	const UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(InTarget.GetAssetObject());
	const UPropertyBag* VariablesStruct = Asset != nullptr ? Asset->GetInternalVariableDefaults().GetPropertyBagStruct() : nullptr;
	if (NewBindingsStruct == nullptr || VariablesStruct == nullptr)
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FAssetParameterBindingsInstance::Initialize);

	TArray<FBoundEntry, TInlineAllocator<8>> ApplyEntries;
	TArray<int32, TInlineAllocator<8>> ApplyVariableIndices;
	TArray<int32, TInlineAllocator<4>> PoseVariableIndices;

	TConstArrayView<FPropertyBagPropertyDesc> VariableDescs = VariablesStruct->GetPropertyDescs();
	TConstArrayView<FPropertyBagPropertyDesc> BindingDescs = NewBindingsStruct->GetPropertyDescs();
	const uint8* BindingsMemory = InBindings.Bindings.GetValue().GetMemory();

	for (const FPropertyBagPropertyDesc& BindingDesc : BindingDescs)
	{
		const int32 VariableIndex = Asset->GetVariableIndexByName(BindingDesc.Name);
		if (!VariableDescs.IsValidIndex(VariableIndex) || !IsParameter(Asset->GetVariableScope(BindingDesc.Name)) || !Private::IsBindableEntry(BindingDesc)
			|| InSkippedVariableIndices.Contains(VariableIndex))
		{
			continue;
		}

		const UScriptStruct* BindableStruct = CastChecked<UScriptStruct>(BindingDesc.ValueTypeObject);
		const BindableValue::FEvaluateBindableFn Evaluator = BindableValue::FindBindableEvaluator(BindableStruct);
		if (Evaluator == nullptr)
		{
			continue;
		}

		const FBindableValueBase& Bindable = *reinterpret_cast<const FBindableValueBase*>(BindingsMemory + BindingDesc.CachedProperty->GetOffset_ForInternal());
		const FAnimNextParamType VariableType = FAnimNextParamType::FromPropertyBagPropertyDesc(VariableDescs[VariableIndex]);
		if (FBindableValueBase::GetBindableValueType(BindableStruct, &Bindable) != VariableType)
		{
			// The variable's type changed since the bindings were authored.
			continue;
		}

		if (const FBindableStruct* PoseEntry = Private::AsPoseEntry(BindableStruct, Bindable))
		{
			// An unlinked pose input holds an empty sub tree, and the asset's own default plays instead.
			const FUAFSubTreeInput* SubTreeInput = PoseEntry->GetConstantValue().GetPtr<FUAFSubTreeInput>();
			if (!PoseEntry->HasBinding() && (SubTreeInput == nullptr || !SubTreeInput->HasSubTree()))
			{
				continue;
			}

			// An Input Pose reads its pose once, when it is created, so re-applying the pose every update would write a value that nothing reads.
			ApplyEntries.Add({ BindingDesc.CachedProperty, Evaluator });
			ApplyVariableIndices.Add(VariableIndex);
			PoseVariableIndices.Add(VariableIndex);
			continue;
		}

		ApplyEntries.Add({ BindingDesc.CachedProperty, Evaluator });
		ApplyVariableIndices.Add(VariableIndex);

		if (Bindable.HasBinding())
		{
			if (BoundEntries.IsEmpty())
			{
				BoundEntries.Reserve(BindingDescs.Num());
				BoundVariableIndices.Reserve(BindingDescs.Num());
			}
			BoundEntries.Add({ BindingDesc.CachedProperty, Evaluator });
			BoundVariableIndices.Add(VariableIndex);
		}
	}

	Apply(BindingsMemory, ApplyEntries, ApplyVariableIndices, InTarget, InSource);

	if (OutAppliedVariableIndices != nullptr)
	{
		OutAppliedVariableIndices->Append(ApplyVariableIndices);
	}

	// The host authored these poses, so a Sub Tree Input node resolves them against the host's variables.
	if (!PoseVariableIndices.IsEmpty())
	{
		InTarget.GetVariables().AccessVariablePropertiesByIndex(PoseVariableIndices, [](int32, const FProperty*, TArrayView<uint8> InData)
		{
			reinterpret_cast<FUAFSubTreeInput*>(InData.GetData())->bSuppliedByHost = true;
		});
	}
}

void FAssetParameterBindingsInstance::Update(FUAFAssetInstance& InTarget, FUAFAssetInstance* InSource) const
{
	if (BoundEntries.IsEmpty())
	{
		return;
	}

	// Only an editor refresh changes the bag layout.
	// Until the owning node is rebuilt, the cached entries no longer address the bag, so hold the last applied values.
	const UPropertyBag* CurrentBindingsStruct = Bindings->GetPropertyBagStruct();
	if (CurrentBindingsStruct == nullptr || CurrentBindingsStruct != BindingsStruct.Get())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FAssetParameterBindingsInstance::Update);

	Apply(Bindings->GetValue().GetMemory(), BoundEntries, BoundVariableIndices, InTarget, InSource);
}

void FAssetParameterBindingsInstance::Apply(const uint8* InBindingsMemory, TConstArrayView<FBoundEntry> InEntries, TConstArrayView<int32> InVariableIndices, FUAFAssetInstance& InTarget,
	FUAFAssetInstance* InSource)
{
	InTarget.GetVariables().AccessVariablePropertiesByIndex(InVariableIndices, [InBindingsMemory, InEntries, InSource](int32 InPosition, const FProperty* InProperty, TArrayView<uint8> InData)
	{
		const FBoundEntry& Entry = InEntries[InPosition];
		const FBindableValueBase& Bindable = *reinterpret_cast<const FBindableValueBase*>(InBindingsMemory + Entry.BindableProperty->GetOffset_ForInternal());
		Entry.Evaluator(Bindable, InSource, InProperty, InData.GetData());
	});
}

} // namespace UE::UAF
