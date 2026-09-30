// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFBindableTypes.h"

#include "Misc/AsciiSet.h"
#include "Misc/NotNull.h"
#include "Misc/OutputDeviceNull.h"
#include "UAFAssetInstance.h"
#include "Misc/Parse.h"
#include "Param/ParamType.h"
#include "PropertyBindingDataView.h"
#include "PropertyBindingPath.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"
#include "Variables/UAFVariableTypeConversion.h"

#include <type_traits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBindableTypes)

//------------------------------------------------------------------------------
// Private helpers
//------------------------------------------------------------------------------

namespace UE::UAF::Private
{
	/**
	 * Resolves a SubProperty binding into OutMem (slow path), converting the leaf into TargetProp's type the same way
	 * variable and function bindings convert (CopyPropertyValueCoerced). Returns false if the leaf can't convert.
	 */
	static bool ResolveSubPropertyToMem(
		const FUAFPropertyBinding& Binding,
		const FProperty*           TargetProp,
		void*                      OutMem,
		FUAFAssetInstance&         Instance)
	{
		if (!ensure(TargetProp != nullptr))
		{
			return false;
		}

		const FProperty*       SourceProp      = Binding.SourceVariable.ResolveProperty();
		const FStructProperty* SourceStructProp = SourceProp ? CastField<FStructProperty>(SourceProp) : nullptr;
		if (!SourceStructProp || !SourceStructProp->Struct)
		{
			return false;
		}

		const int32 StructSize = SourceStructProp->Struct->GetStructureSize();
		TArray<uint8, TInlineAllocator<128>> StructBuf;
		StructBuf.SetNumUninitialized(StructSize);
		SourceStructProp->Struct->InitializeStruct(StructBuf.GetData());

		const FAnimNextParamType StructParamType(
			EPropertyBagPropertyType::Struct,
			EPropertyBagContainerType::None,
			SourceStructProp->Struct);

		const EPropertyBagResult GetResult = Instance.GetVariable(
			Binding.SourceVariable,
			StructParamType,
			TArrayView<uint8>(StructBuf.GetData(), StructSize));

		if (GetResult != EPropertyBagResult::Success)
		{
			SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
			return false;
		}

		TArray<FPropertyBindingPathIndirection, TInlineAllocator<16>> Indirections;
		const FPropertyBindingDataView DataView(SourceStructProp->Struct, StructBuf.GetData());

		if (!Binding.SubPropertyPath.ResolveIndirectionsWithValue(DataView, Indirections) || Indirections.IsEmpty())
		{
			SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
			return false;
		}

		const FPropertyBindingPathIndirection& Leaf     = Indirections.Last();
		const FProperty*                       LeafProp = Leaf.GetProperty();
		if (!LeafProp || !Leaf.GetPropertyAddress())
		{
			SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
			return false;
		}

		// Copies the leaf, converting it exactly as variable and function bindings do
		const bool bCopied = CopyPropertyValueCoerced(LeafProp, Leaf.GetPropertyAddress(), TargetProp, OutMem);
		if (!bCopied)
		{
			UE_LOGF(LogAnimation, Warning,
				"ResolveSubPropertyToMem: sub-property leaf '%ls' (%ls) can't convert to target '%ls' (%ls); binding ignored.",
				*LeafProp->GetName(), *LeafProp->GetClass()->GetName(),
				*TargetProp->GetName(), *TargetProp->GetClass()->GetName());
		}

		SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
		return bCopied;
	}

	static bool ResolveSubStructPropertyToMem(
		const FUAFPropertyBinding& Binding,
		const UScriptStruct*       ExpectedStruct,
		void*                      OutMem,
		FUAFAssetInstance&         Instance)
	{
		const FProperty*       SourceProp      = Binding.SourceVariable.ResolveProperty();
		const FStructProperty* SourceStructProp = SourceProp ? CastField<FStructProperty>(SourceProp) : nullptr;
		if (!SourceStructProp || !SourceStructProp->Struct)
		{
			return false;
		}

		const int32 StructSize = SourceStructProp->Struct->GetStructureSize();
		TArray<uint8> StructBuf;
		StructBuf.SetNumUninitialized(StructSize);
		SourceStructProp->Struct->InitializeStruct(StructBuf.GetData());

		const FAnimNextParamType SourceParamType(
			EPropertyBagPropertyType::Struct, EPropertyBagContainerType::None,
			SourceStructProp->Struct);

		const EPropertyBagResult GetResult = Instance.GetVariable(
			Binding.SourceVariable, SourceParamType,
			TArrayView<uint8>(StructBuf.GetData(), StructSize));

		if (GetResult != EPropertyBagResult::Success)
		{
			SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
			return false;
		}

		TArray<FPropertyBindingPathIndirection, TInlineAllocator<16>> Indirections;
		const FPropertyBindingDataView DataView(SourceStructProp->Struct, StructBuf.GetData());

		if (!Binding.SubPropertyPath.ResolveIndirectionsWithValue(DataView, Indirections) || Indirections.IsEmpty())
		{
			SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
			return false;
		}

		const FPropertyBindingPathIndirection& Leaf          = Indirections.Last();
		const FStructProperty*                 LeafStructProp = CastField<FStructProperty>(Leaf.GetProperty());
		if (!LeafStructProp || !LeafStructProp->Struct || !Leaf.GetPropertyAddress())
		{
			SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
			return false;
		}

		if (!ensureMsgf(LeafStructProp->Struct == ExpectedStruct,
			TEXT("FBindableStruct SubProperty type mismatch: expected %s, leaf is %s"),
			*ExpectedStruct->GetName(), *LeafStructProp->Struct->GetName()))
		{
			SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
			return false;
		}

		LeafStructProp->CopySingleValue(OutMem, Leaf.GetPropertyAddress());
		SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
		return true;
	}

	/**
	 * Reads a variable into OutMem, which must hold an already-constructed value of TargetParamType:
	 * the value is copied (deep for containers) into it, converting on type mismatch. TargetProp, when
	 * provided, describes OutMem and spares container conversions from building one from the type.
	 */
	static bool ResolveVariableToMem(
		const FAnimNextVariableReference& SourceVariable,
		const FAnimNextParamType&          TargetParamType,
		void*                              OutMem,
		FUAFAssetInstance&                 Instance,
		const FProperty*                   TargetProp = nullptr)
	{
		const EPropertyBagResult Result = Instance.GetVariable(
			SourceVariable,
			TargetParamType,
			TArrayView<uint8>(static_cast<uint8*>(OutMem), static_cast<int32>(TargetParamType.GetSize())),
			TargetProp);
		return Result == EPropertyBagResult::Success;
	}

	/**
	 * Executes a parameterless function binding, using FProperty or explicitly provided memory size, and writes the return value into OutMem.
	 * Returns true if successful, false if the function couldn't be called.
	 */
	static bool ResolveFunctionBindingToMem(
		const FUAFPropertyBinding& Binding,
		const FProperty*           TargetProp,
		void*                      OutMem,
		int32                      OutMemSize,
		FUAFAssetInstance&         Instance)
	{
		if (Binding.SourceFunction.IsNone())
		{
			UE_LOGF(LogAnimation, Warning, "ResolveFunctionBindingToMem: binding has no source function.");
			return false;
		}
		
		if (TargetProp == nullptr && OutMemSize < 0)
		{
			UE_LOGF(LogAnimation, Warning, "ResolveFunctionBindingToMem: expecting either valid target property or explicit memory size.");
			return false;
		}

		FUAFScriptComponent* ScriptComponent = Instance.TryGetComponent<FUAFScriptComponent>();
		if (ScriptComponent == nullptr)
		{
			UE_LOGF(LogAnimation, Warning, "ResolveFunctionBindingToMem: instance has no script component to dispatch '%ls'.", *Binding.SourceFunction.GetDebugName());
			return false;
		}

		FFunctionArg ReturnValueArg = TargetProp ? FFunctionArg::TypedReturnValue(TargetProp, OutMem) : FFunctionArg::ReturnValue(OutMem, OutMemSize);
		return ScriptComponent->CallFunction(FFunctionCall::ReturnValueFunctionCall(Binding.SourceFunction, ReturnValueArg));
	}

	/**
	 * Shared resolution logic for all simple FBindableXxx types (scalars and math structs).
	 * Handles Variable, SubProperty and Function binding modes, falling back to ConstantValue.
	 * ConstantValue's type is used to support numeric conversion & general type safety checks.
	 */
	template<typename T, typename BindableType>
	static T ResolveBindableValue(const BindableType& Bindable, FUAFAssetInstance* Instance)
	{
		const auto ConstantValue = Bindable.GetConstantValue();

		if (!Bindable.HasBinding() || !Instance)
		{
			return ConstantValue;
		}
		const FUAFPropertyBinding* Binding = Bindable.GetBinding();
		if (!Binding)
		{
			return ConstantValue;
		}

		// ConstantValue's property is the typed target for every binding source
		static const FProperty* CachedProp = BindableType::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(BindableType, ConstantValue));

		switch (Binding->SourceType)
		{
		case EUAFBindingSourceType::Variable:
			{
				if (Binding->SourceVariable.IsNone())
				{
					return ConstantValue;
				}

				T Out{};
				if (!ResolveVariableToMem(Binding->SourceVariable, FAnimNextParamType::GetType<T>(), &Out, *Instance, CachedProp))
				{
					return ConstantValue;
				}
				return Out;
			}
		case EUAFBindingSourceType::SubProperty:
			{
				T Out{};
				if (!ResolveSubPropertyToMem(*Binding, CachedProp, &Out, *Instance))
				{
					return ConstantValue;
				}
				return Out;
			}
		case EUAFBindingSourceType::Function:
			{
				if (Binding->SourceFunction.IsNone())
				{
					return ConstantValue;
				}

				// Zero-init: the function return type may be smaller than T (e.g. uint8 enum → int32).
				T Out{};
				if (!ResolveFunctionBindingToMem(*Binding, CachedProp, &Out, sizeof(T), *Instance))
				{
					return ConstantValue;
				}
				return Out;
			}
		default:
			checkNoEntry();	// Unsupported binding type
		}
		
		return ConstantValue;
	}
	
#if WITH_SERIALIZE_FROM_MISMATCHED_TAG
	/** Resolve a UObject-derived type (UEnum, UScriptStruct, UClass) from a FPropertyTag type parameter. */
	template<typename T>
	T* ResolveTypeFromPropertyTag(const FPropertyTag& Tag)
	{
		const FName TypeName = Tag.GetType().GetParameterName(0);
		if (TypeName.IsNone())
		{
			return nullptr;
		}
		return FindFirstObject<T>(*WriteToString<64>(TypeName), EFindFirstObjectOptions::NativeFirst);
	}
#endif //  WITH_SERIALIZE_FROM_MISMATCHED_TAG

} // namespace UE::UAF::Private

//------------------------------------------------------------------------------
// Simple bindable type GetValue implementations
//------------------------------------------------------------------------------

bool FBindableBool::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<bool>(*this, Instance);
}

float FBindableFloat::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<float>(*this, Instance);
}

double FBindableDouble::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<double>(*this, Instance);
}

int32 FBindableInt32::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<int32>(*this, Instance);
}

int64 FBindableInt64::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<int64>(*this, Instance);
}

uint8 FBindableByte::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<uint8>(*this, Instance);
}

FName FBindableName::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<FName>(*this, Instance);
}

FVector FBindableVector::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<FVector>(*this, Instance);
}

FQuat FBindableQuat::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<FQuat>(*this, Instance);
}

FTransform FBindableTransform::GetValue(FUAFAssetInstance* Instance) const
{
	return UE::UAF::Private::ResolveBindableValue<FTransform>(*this, Instance);
}

//------------------------------------------------------------------------------
// FBindableEnum
//------------------------------------------------------------------------------

int32 FBindableEnum::GetValue(FUAFAssetInstance* Instance) const
{
	if (!Binding.IsValid() || !Instance)
	{
		return ConstantValue;
	}
	const FUAFPropertyBinding& ResolvedBinding = *Binding;

	// ConstantValue's property is the typed target for the sub-property and function sources
	static const FProperty* CachedProp = FBindableEnum::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FBindableEnum, ConstantValue));
	switch (ResolvedBinding.SourceType)
	{
	case EUAFBindingSourceType::Variable:
		{
			if (ResolvedBinding.SourceVariable.IsNone())
			{
				return ConstantValue;
			}

			const FAnimNextParamType ParamType = GetEnumClass()
				? FAnimNextParamType(EPropertyBagPropertyType::Enum, EPropertyBagContainerType::None, GetEnumClass())
				: FAnimNextParamType(EPropertyBagPropertyType::Byte);

			// The read copies the source enum's underlying value into the int32 below, so it must fit.
			// FByteProperty (uint8 enum) has ElementSize 1; FEnumProperty wraps a numeric property.
			const FProperty* SourceProp = ResolvedBinding.SourceVariable.ResolveProperty();
			if (const FEnumProperty* EnumProp = SourceProp ? CastField<FEnumProperty>(SourceProp) : nullptr)
			{
				if (!ensureMsgf(EnumProp->GetElementSize() <= sizeof(int32),
					TEXT("FBindableEnum: enum '%s' has underlying size %u which exceeds int32; binding ignored"),
					*EnumProp->GetName(), static_cast<uint32>(EnumProp->GetElementSize())))
				{
					return ConstantValue;
				}
			}

			// Zero-init before writing — the source may be smaller than int32 (e.g. uint8 enum)
			// and we must not leave upper bytes as garbage from ConstantValue.
			int32 Out = 0;
			if (!UE::UAF::Private::ResolveVariableToMem(ResolvedBinding.SourceVariable, ParamType, &Out, *Instance))
			{
				return ConstantValue;
			}
			return Out;
		}
	case EUAFBindingSourceType::SubProperty:
		{
			if (ResolvedBinding.SourceVariable.IsNone())
			{
				return ConstantValue;
			}
			int32 Out = 0;
			if (!UE::UAF::Private::ResolveSubPropertyToMem(ResolvedBinding, CachedProp, &Out, *Instance))
			{
				return ConstantValue;
			}
			return Out;
		}
	case EUAFBindingSourceType::Function:
		{
			if (ResolvedBinding.SourceFunction.IsNone())
			{
				return ConstantValue;
			}
			int32 Out = 0;
			if (!UE::UAF::Private::ResolveFunctionBindingToMem(ResolvedBinding, CachedProp, &Out, sizeof(int32), *Instance))
			{
				return ConstantValue;
			}
			return Out;
		}
	default:
		checkNoEntry();
	}

	return ConstantValue;
}

//------------------------------------------------------------------------------
// FBindableStruct
//------------------------------------------------------------------------------

void FBindableStruct::GetValueToMem(
	FUAFAssetInstance*   Instance,
	const UScriptStruct* ExpectedStruct,
	void*                OutMem) const
{
	// No binding or null instance: copy ConstantValue
	if (!Binding.IsValid() || !Instance)
	{
		if (ensureMsgf(!ConstantValue.IsValid() || ConstantValue.GetScriptStruct() == ExpectedStruct,
			TEXT("FBindableStruct::GetValue type mismatch: expected %s, ConstantValue is %s"),
			*ExpectedStruct->GetName(),
			ConstantValue.IsValid() ? *ConstantValue.GetScriptStruct()->GetName() : TEXT("(empty)")))
		{
			if (ConstantValue.IsValid())
			{
				ExpectedStruct->CopyScriptStruct(OutMem, ConstantValue.GetMemory());
			}
			else
			{
				ExpectedStruct->InitializeStruct(OutMem);
			}
		}
		return;
	}

	const FUAFPropertyBinding& ResolvedBinding = *Binding;

	// Helper: fall back to ConstantValue or zero-init
	auto CopyConstantOrInit = [this, ExpectedStruct, OutMem]()
	{
		if (ConstantValue.IsValid())
		{
			ExpectedStruct->CopyScriptStruct(OutMem, ConstantValue.GetMemory());
		}
		else
		{
			ExpectedStruct->InitializeStruct(OutMem);
		}
	};

	switch (ResolvedBinding.SourceType)
	{
	case EUAFBindingSourceType::Variable:
		{
			if (ResolvedBinding.SourceVariable.IsNone())
			{
				CopyConstantOrInit();
				return;
			}

			const FProperty*       SourceProp      = ResolvedBinding.SourceVariable.ResolveProperty();
			const FStructProperty* SourceStructProp = SourceProp ? CastField<FStructProperty>(SourceProp) : nullptr;
			if (!SourceStructProp || !SourceStructProp->Struct)
			{
				return;
			}

			ensureMsgf(SourceStructProp->Struct == ExpectedStruct,
				TEXT("FBindableStruct::GetValue type mismatch: expected %s, source variable is %s"),
				*ExpectedStruct->GetName(), *SourceStructProp->Struct->GetName());

			const FAnimNextParamType ParamType(
				EPropertyBagPropertyType::Struct, EPropertyBagContainerType::None,
				SourceStructProp->Struct);

			Instance->GetVariable(
				ResolvedBinding.SourceVariable, ParamType,
				TArrayView<uint8>(static_cast<uint8*>(OutMem), ExpectedStruct->GetStructureSize()));
			return;
		}
	case EUAFBindingSourceType::SubProperty:
		{
			if (ResolvedBinding.SourceVariable.IsNone())
			{
				CopyConstantOrInit();
				return;
			}
			UE::UAF::Private::ResolveSubStructPropertyToMem(ResolvedBinding, ExpectedStruct, OutMem, *Instance);
			return;
		}
	case EUAFBindingSourceType::Function:
		{
			if (!ResolvedBinding.SourceFunction.IsNone() &&
				UE::UAF::Private::ResolveFunctionBindingToMem(ResolvedBinding, nullptr, OutMem, ExpectedStruct->GetStructureSize(), *Instance))
			{
				return;
			}
			CopyConstantOrInit();
			return;
		}
	default:
		checkNoEntry();
	}
}

//------------------------------------------------------------------------------
// FBindableObject
//------------------------------------------------------------------------------

UObject* FBindableObject::GetValue(FUAFAssetInstance* Instance) const
{
	if (!HasBinding() || !Instance)
	{
		return ConstantValue;
	}
	const FUAFPropertyBinding* OptBinding = GetBinding();
	if (!OptBinding)
	{
		return ConstantValue;
	}

	// ConstantValue's property is the typed target for the sub-property and function sources
	static const FProperty* CachedProp = FBindableObject::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FBindableObject, ConstantValue));
	switch (OptBinding->SourceType)
	{
	case EUAFBindingSourceType::Variable:
		{
			if (OptBinding->SourceVariable.IsNone())
			{
				return ConstantValue;
			}
			const UClass* ResolvedClass = ObjectClass ? ObjectClass.Get() : UObject::StaticClass();
			const FAnimNextParamType ParamType(
				EPropertyBagPropertyType::Object,
				EPropertyBagContainerType::None,
				ResolvedClass);
			TObjectPtr<UObject> Out = nullptr;
			if (!UE::UAF::Private::ResolveVariableToMem(
				OptBinding->SourceVariable, ParamType,
				&Out, *Instance))
			{
				return ConstantValue;
			}
			return Out;
		}
	case EUAFBindingSourceType::SubProperty:
		{
			if (OptBinding->SourceVariable.IsNone())
			{
				return ConstantValue;
			}
			TObjectPtr<UObject> Out = ConstantValue;
			UE::UAF::Private::ResolveSubPropertyToMem(
				*OptBinding, CachedProp, &Out, *Instance);
			return Out;
		}
	case EUAFBindingSourceType::Function:
		{
			if (OptBinding->SourceFunction.IsNone())
			{
				return ConstantValue;
			}
			TObjectPtr<UObject> Out = ConstantValue;
			UE::UAF::Private::ResolveFunctionBindingToMem(
				*OptBinding, CachedProp, &Out, sizeof(TObjectPtr<UObject>), *Instance);
			return Out;
		}
	default:
		checkNoEntry();
	}

	return ConstantValue;
}

//------------------------------------------------------------------------------
// FBindableContainer
//------------------------------------------------------------------------------

namespace UE::UAF::Private
{
	static const FName BindableContainerValueName(TEXT("Value"));

	// The container's one value desc in InBag, whatever its type; null if the bag doesn't hold exactly one value
	static const FPropertyBagPropertyDesc* FindContainerValueDesc(const FInstancedPropertyBag& InBag)
	{
		return InBag.GetNumPropertiesInBag() == 1 ? InBag.FindPropertyDescByName(BindableContainerValueName) : nullptr;
	}
}

FBindableContainer::FBindableContainer(const FAnimNextParamType& InType)
	: ContainerType(InType.GetContainerType())
	, ValueType(InType.GetValueType())
	, ValueTypeObject(InType.GetValueTypeObject())
{
	// @TODO: This is designed to support maps / sets. But we lack the backing. There is no current test case so future work.
	ensureMsgf(ContainerType == EPropertyBagContainerType::Array, TEXT("FBindableContainer currently only supports array types, got %s"), *InType.ToString());
	ResetConstantValue();
}

bool FBindableContainer::Serialize(FArchive& Ar)
{
	// Tagged serialization loads the type fields and the bag independently, so remember the declared type to restore it afterwards
	if (Ar.IsLoading())
	{
		TypeBeforeLoad = GetValueType();
	}
	return FBindableValueBase::Serialize(Ar);
}

void FBindableContainer::PostSerialize(const FArchive& Ar)
{
	if (!Ar.IsLoading())
	{
		return;
	}

	// The type declared in code (e.g. by Make<>) wins over the saved one. A container with no declared type keeps what it loaded.
	if (TypeBeforeLoad.IsValid())
	{
		SetValueType(TypeBeforeLoad);
		if (GetValueProperty() == nullptr && !TryConvertConstantValue())
		{
			UE_LOGF(LogAnimation, Warning, "FBindableContainer: the loaded constant can't convert to the declared type %ls; it was reset.",
				*TypeBeforeLoad.ToString());
		}
	}
	TypeBeforeLoad = FAnimNextParamType();
}

FAnimNextParamType FBindableContainer::GetValueType() const
{
	return ContainerType != EPropertyBagContainerType::None
		? FAnimNextParamType(ValueType, ContainerType, ValueTypeObject)
		: FAnimNextParamType();
}

void FBindableContainer::SetValueType(const FAnimNextParamType& InType)
{
	ContainerType = InType.GetContainerType();
	ValueType = InType.GetValueType();
	ValueTypeObject = InType.GetValueTypeObject();
}

const FProperty* FBindableContainer::GetValueProperty() const
{
	const FPropertyBagPropertyDesc* Desc = UE::UAF::Private::FindContainerValueDesc(ConstantValue);
	return Desc && FAnimNextParamType::FromPropertyBagPropertyDesc(*Desc) == GetValueType() ? Desc->CachedProperty : nullptr;
}

const void* FBindableContainer::GetConstantValueMemory() const
{
	const FProperty* ValueProperty = GetValueProperty();
	return ValueProperty ? ValueProperty->ContainerPtrToValuePtr<void>(ConstantValue.GetValue().GetMemory()) : nullptr;
}

void* FBindableContainer::GetMutableConstantValueMemory()
{
	const FProperty* ValueProperty = GetValueProperty();
	return ValueProperty ? ValueProperty->ContainerPtrToValuePtr<void>(ConstantValue.GetMutableValue().GetMemory()) : nullptr;
}

void FBindableContainer::ResetConstantValue()
{
	ConstantValue.Reset();
	if (ContainerType != EPropertyBagContainerType::None)
	{
		ConstantValue.AddProperties({ FPropertyBagPropertyDesc(UE::UAF::Private::BindableContainerValueName, ContainerType, ValueType, ValueTypeObject) });
	}
}

bool FBindableContainer::TryConvertConstantValue()
{
	// Keep the stored value aside while the constant is rebuilt for the container's type
	const FInstancedPropertyBag StoredValue = MoveTemp(ConstantValue);
	ResetConstantValue();

	const FPropertyBagPropertyDesc* StoredDesc = UE::UAF::Private::FindContainerValueDesc(StoredValue);
	if (StoredDesc == nullptr || StoredDesc->CachedProperty == nullptr)
	{
		// Nothing was stored, so nothing is lost
		return true;
	}

	const FProperty* ValueProperty = GetValueProperty();
	const void* StoredMemory = StoredDesc->CachedProperty->ContainerPtrToValuePtr<void>(StoredValue.GetValue().GetMemory());
	if (ValueProperty != nullptr
		&& UE::UAF::Private::CopyPropertyValueCoerced(StoredDesc->CachedProperty, StoredMemory, ValueProperty, GetMutableConstantValueMemory()))
	{
		return true;
	}

	// A failed conversion may have written part of the value
	ResetConstantValue();
	return false;
}

namespace UE::UAF::Private
{
	// Whether a value of InRightHandType can be assigned to InLeftHandType (Left = Right): the same type, or object-like elements
	// whose class is InLeftHandType's element class or a subclass of it. Object-like elements are pointers (or soft paths) of
	// identical layout, so only the class relationship matters.
	static bool CanAssignValueType(const FAnimNextParamType& InLeftHandType, const FAnimNextParamType& InRightHandType)
	{
		if (!InLeftHandType.IsValid() || !InRightHandType.IsValid()
			|| InLeftHandType.GetContainerType() != InRightHandType.GetContainerType()
			|| InLeftHandType.GetValueType() != InRightHandType.GetValueType())
		{
			return false;
		}

		if (InLeftHandType.GetValueTypeObject() == InRightHandType.GetValueTypeObject())
		{
			return true;
		}

		switch (InLeftHandType.GetValueType())
		{
		case EPropertyBagPropertyType::Object:
		case EPropertyBagPropertyType::Class:
		case EPropertyBagPropertyType::SoftObject:
		case EPropertyBagPropertyType::SoftClass:
			{
				const UClass* LeftHandClass = Cast<UClass>(InLeftHandType.GetValueTypeObject());
				const UClass* RightHandClass = Cast<UClass>(InRightHandType.GetValueTypeObject());
				return LeftHandClass && RightHandClass && RightHandClass->IsChildOf(LeftHandClass);
			}
		default:
			return false;
		}
	}
}

bool FBindableContainer::IsReadCompatibleType(const FAnimNextParamType& InType) const
{
	// Reading assigns the held value to InType
	return UE::UAF::Private::CanAssignValueType(InType, GetValueType());
}

bool FBindableContainer::IsWriteCompatibleType(const FAnimNextParamType& InType) const
{
	// Writing assigns a value of InType to the declared type
	return UE::UAF::Private::CanAssignValueType(GetValueType(), InType);
}

void FBindableContainer::GetValueToMem(FUAFAssetInstance* Instance, void* OutMem) const
{
	const FProperty* ValueProperty = GetValueProperty();
	if (ValueProperty == nullptr || OutMem == nullptr)
	{
		return;
	}

	// Every path copies into OutMem through the value property. Ex: So OutMem can never point to an unstable array.
	const FUAFPropertyBinding* OptBinding = GetBinding();
	if (OptBinding && Instance)
	{
		bool bResolved = false;
		switch (OptBinding->SourceType)
		{
		case EUAFBindingSourceType::Variable:
			bResolved = !OptBinding->SourceVariable.IsNone()
				&& UE::UAF::Private::ResolveVariableToMem(OptBinding->SourceVariable, GetValueType(), OutMem, *Instance, ValueProperty);
			break;
		case EUAFBindingSourceType::SubProperty:
			bResolved = !OptBinding->SourceVariable.IsNone()
				&& UE::UAF::Private::ResolveSubPropertyToMem(*OptBinding, ValueProperty, OutMem, *Instance);
			break;
		case EUAFBindingSourceType::Function:
			bResolved = !OptBinding->SourceFunction.IsNone()
				&& UE::UAF::Private::ResolveFunctionBindingToMem(*OptBinding, ValueProperty, OutMem, /*OutMemSize*/ -1, *Instance);
			break;
		default:
			checkNoEntry();
		}

		if (bResolved)
		{
			return;
		}
	}

	ValueProperty->CopyCompleteValue(OutMem, GetConstantValueMemory());
}

namespace UE::UAF::Private
{
	// If InBindableStruct is TBindable's struct, sets OutType from its ConstantValue getter and return true
	template<typename TBindable>
	bool TryResolveBindableType(const UScriptStruct* InBindableStruct, FAnimNextParamType& OutType)
	{
		static_assert(std::is_base_of_v<FBindableValueBase, TBindable>, "TryResolveBindableType only resolves FBindableValueBase-derived bindables");

		if (InBindableStruct == TBindable::StaticStruct())
		{
			OutType = FAnimNextParamType::GetType<std::decay_t<decltype(DeclVal<TBindable>().GetConstantValue())>>();
			return true;
		}

		return false;
	}

	// Returns the param type of whichever pack bindable matches InBindableStruct (|| fold stops at the first returning true); invalid if none match
	template<typename... TBindables>
	FAnimNextParamType ResolveBindableType(const UScriptStruct* InBindableStruct)
	{
		static_assert((std::is_base_of_v<FBindableValueBase, TBindables> && ...), "ResolveBindableType only resolves FBindableValueBase-derived bindables");

		FAnimNextParamType Result;
		(TryResolveBindableType<TBindables>(InBindableStruct, Result) || ...);
		return Result;
	}
}

FAnimNextParamType FBindableValueBase::GetBindableValueType(const UScriptStruct* InBindableStruct, const FBindableValueBase* InBindableInstance)
{
	using EValueType = EPropertyBagPropertyType;
	using EContainerType = EPropertyBagContainerType;

	// Reject non-bindable-base types
	if (InBindableStruct == nullptr || !InBindableStruct->IsChildOf(FBindableValueBase::StaticStruct()))
	{
		return FAnimNextParamType();
	}

	// For most POD types deduce type from the ConstantValue getter (no per-type mapping). Enum/Struct/Object need extra handling to retrieve polymorphic type from the actual bindable instance
	const FAnimNextParamType SimpleType = UE::UAF::Private::ResolveBindableType<
			FBindableBool, FBindableFloat, FBindableDouble, FBindableInt32, FBindableInt64,
			FBindableByte, FBindableName, FBindableVector, FBindableQuat, FBindableTransform>(InBindableStruct);

	if (SimpleType.IsValid())
	{
		return SimpleType;
	}

	if (InBindableStruct == FBindableEnum::StaticStruct())
	{
		if (const FBindableEnum* Bindable = static_cast<const FBindableEnum*>(InBindableInstance))
		{
			if (UEnum* EnumClass = Bindable->GetEnumClass())
			{
				return FAnimNextParamType(EValueType::Enum, EContainerType::None, EnumClass);
			}
		}
	}

	if (InBindableStruct == FBindableStruct::StaticStruct())
	{
		if (const FBindableStruct* Bindable = static_cast<const FBindableStruct*>(InBindableInstance))
		{
			UScriptStruct* InnerStruct = Bindable->GetStructClass();
			if (InnerStruct == nullptr)
			{
				InnerStruct = const_cast<UScriptStruct*>(Bindable->GetConstantValue().GetScriptStruct());
			}

			if (InnerStruct != nullptr)
			{
				return FAnimNextParamType(EValueType::Struct, EContainerType::None, InnerStruct);
			}
		}
	}

	if (InBindableStruct == FBindableObject::StaticStruct())
	{
		UClass* ObjClass = nullptr;
		if (const FBindableObject* Bindable = static_cast<const FBindableObject*>(InBindableInstance))
		{
			ObjClass = Bindable->GetObjectClass();
		}

		return FAnimNextParamType(EValueType::Object, EContainerType::None, ObjClass != nullptr ? ObjClass : UObject::StaticClass());
	}

	if (InBindableStruct == FBindableContainer::StaticStruct())
	{
		const FBindableContainer* Bindable = static_cast<const FBindableContainer*>(InBindableInstance);
		return Bindable ? Bindable->GetValueType() : FAnimNextParamType();
	}

	return FAnimNextParamType();
}

//------------------------------------------------------------------------------
// FBindableValueBase — custom serialization
//------------------------------------------------------------------------------

bool FBindableValueBase::Serialize(FArchive& Ar)
{
	bool bHasBinding = Binding.IsValid();
	Ar << bHasBinding;

	if (bHasBinding)
	{
		if (Ar.IsLoading())
		{
			Binding = MakeUnique<FUAFPropertyBinding>();
		}
		FUAFPropertyBinding::StaticStruct()->SerializeItem(Ar, Binding.Get(), nullptr);
	}
	else if (Ar.IsLoading())
	{
		Binding.Reset();
	}

	return false; // returning false tells UE to continue with default property serialization for remaining members
}

//------------------------------------------------------------------------------
// FBindableValueBase — text export/import helpers
//------------------------------------------------------------------------------

static const TCHAR* BindingPropertyName = TEXT("__Binding");

// IMPORTANT: __Binding must ALWAYS be exported, even when no binding is set.
//
// The RigVM controller's SetPinDefaultValue (RigVMController.cpp) compares the new text
// against the pin's stored default value. For FBindable types with native import/export,
// the pin has no sub-pins and the comparison happens on the full struct text. When the
// editor customization modifies a binding (via direct raw data mutation + NotifyPostChange),
// the notification chain exports the struct to text and calls SetPinDefaultValue. The
// exported text must DIFFER from the pin's stored text so the controller detects the change:
//     if(InPin->GetDefaultValue() != ClampedDefaultValue)  // RigVMController.cpp
//
// Without __Binding=(), clearing a binding produces the same text as the stored (pre-binding)
// value, and the change is silently lost -- the pin default is never updated.
//
// DO NOT remove this always-export behavior without updating the editor binding customization
// (UAFBindableValueCustomization.cpp) to use a different change-detection mechanism.
void FBindableValueBase::ExportBindingText(FString& ValueStr, const FUAFPropertyBinding* InBinding, int32 PortFlags)
{
	FString BindingText;
	if (InBinding)
	{
		FUAFPropertyBinding::StaticStruct()->ExportText(BindingText, InBinding, nullptr, nullptr, PortFlags, nullptr, true);
	}
	else
	{
		BindingText = TEXT("()");
	}

	// Insert __Binding=(...) or __Binding=() before the closing )
	if (ValueStr.Len() > 0 && ValueStr[ValueStr.Len() - 1] == TCHAR(')'))
	{
		// Only add comma separator if there are existing properties between the parens (more than just "()")
		const bool bHasExistingContent = ValueStr.Len() > 2;
		ValueStr.InsertAt(ValueStr.Len() - 1, FString::Printf(TEXT("%s%s=%s"),
			bHasExistingContent ? TEXT(",") : TEXT(""),
			BindingPropertyName, *BindingText));
	}
}

namespace UE::UAF::Private
{
	// Index of the closing quote of the quoted string that opens at QuoteIndex, or INDEX_NONE if it is unterminated.
	static int32 FindClosingQuote(const TCHAR* Text, int32 QuoteIndex)
	{
		FString ParsedString;
		int32 NumCharsRead = 0;
		return FParse::QuotedString(Text + QuoteIndex, ParsedString, &NumCharsRead) ? QuoteIndex + NumCharsRead - 1 : INDEX_NONE;
	}

	// Length of the struct text "(...)" at the start of Buffer, including its closing ')'. Parentheses inside quoted strings
	// don't count. Returns the rest of the buffer's length if Buffer doesn't start with '(' or the text is unterminated.
	static int32 GetStructTextLength(const TCHAR* Buffer)
	{
		if (*Buffer == TCHAR('('))
		{
			int32 Depth = 0;
			for (int32 Index = 0; Buffer[Index]; ++Index)
			{
				const TCHAR Character = Buffer[Index];
				if (Character == TCHAR('"'))
				{
					Index = FindClosingQuote(Buffer, Index);
					if (Index == INDEX_NONE)
					{
						break;
					}
				}
				else if (Character == TCHAR('('))
				{
					++Depth;
				}
				else if (Character == TCHAR(')') && --Depth == 0)
				{
					// Index is the position of the matching ')', and the length counts it too
					return Index + 1;
				}
			}
		}
		return FCString::Strlen(Buffer);
	}

	/**
	 * Removes the top-level `FieldName=<value>` entry from struct text "(A=..,FieldName=..,B=..)" and returns its value.
	 * Nested parentheses and quoted strings inside values are skipped over.
	 */
	static bool ExtractTopLevelField(FString& Text, const TCHAR* FieldName, FString& OutValue)
	{
		const int32 FieldNameLength = FCString::Strlen(FieldName);
		int32 Depth = 0;
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			const TCHAR Character = Text[Index];
			if (Character == TCHAR('"'))
			{
				Index = FindClosingQuote(*Text, Index);
				if (Index == INDEX_NONE)
				{
					return false;
				}
				continue;
			}
			if (Character == TCHAR('('))
			{
				++Depth;
				continue;
			}
			if (Character == TCHAR(')'))
			{
				--Depth;
				continue;
			}

			if (Depth != 1)
			{
				continue;
			}

			// A field name starts a top-level entry: right after the struct's '(' or a ',' separating entries. Depth 1
			// means a '(' was already seen, so Index - 1 is valid.
			const TCHAR PreviousCharacter = Text[Index - 1];
			const bool bStartsEntry = PreviousCharacter == TCHAR('(') || PreviousCharacter == TCHAR(',');
			const bool bMatchesField = bStartsEntry && FCString::Strncmp(*Text + Index, FieldName, FieldNameLength) == 0
				&& Index + FieldNameLength < Text.Len() && Text[Index + FieldNameLength] == TCHAR('=');
			if (!bMatchesField)
			{
				continue;
			}

			// The value starts after the '=' and ends at the entry's ',' or the struct's ')'
			const int32 ValueStart = Index + FieldNameLength + 1;
			int32 ValueEnd = ValueStart;
			int32 ValueDepth = 0;
			for (; ValueEnd < Text.Len(); ++ValueEnd)
			{
				const TCHAR ValueCharacter = Text[ValueEnd];
				if (ValueCharacter == TCHAR('"'))
				{
					ValueEnd = FindClosingQuote(*Text, ValueEnd);
					if (ValueEnd == INDEX_NONE)
					{
						return false;
					}
				}
				else if (ValueCharacter == TCHAR('('))
				{
					++ValueDepth;
				}
				else if (ValueCharacter == TCHAR(')'))
				{
					if (ValueDepth == 0)
					{
						break;
					}
					--ValueDepth;
				}
				else if (ValueCharacter == TCHAR(',') && ValueDepth == 0)
				{
					break;
				}
			}
			OutValue = Text.Mid(ValueStart, ValueEnd - ValueStart);

			// Remove the entry with one separator: the ',' before it, or, for the first entry, the ',' after it
			const bool bIsFirstEntry = PreviousCharacter == TCHAR('(');
			const int32 RemoveStart = bIsFirstEntry ? Index : Index - 1;
			const bool bHasFollowingSeparator = ValueEnd < Text.Len() && Text[ValueEnd] == TCHAR(',');
			const int32 RemoveEnd = (bIsFirstEntry && bHasFollowingSeparator) ? ValueEnd + 1 : ValueEnd;
			Text.RemoveAt(RemoveStart, RemoveEnd - RemoveStart);
			return true;
		}
		return false;
	}
}

/** 
 *  Creates a copy of THIS struct's text (up to its matching ')') with its own top-level __Binding=(...) stripped out.
 *  The Buffer may contain text for sibling properties — only the first (...) is copied. 
 */
static FString RemoveBindingFromText(const TCHAR* Buffer)
{
	FString Text = FString::ConstructFromPtrSize(Buffer, UE::UAF::Private::GetStructTextLength(Buffer));
	FString Unused;
	UE::UAF::Private::ExtractTopLevelField(Text, BindingPropertyName, Unused);
	return Text;
}

/** Advances Buffer past the outermost (...) struct text. */
static void AdvancePastStructText(const TCHAR*& Buffer)
{
	Buffer += UE::UAF::Private::GetStructTextLength(Buffer);
}

static constexpr FAsciiSet WhitespaceCharacters(" \t\r\n\v\f");

// Returns true if Buffer holds a plain value that was saved before the property became a bindable.
// For example a float saved as "0.2" that is now loaded into an FBindableFloat.
// Bindable text is always "(Field=...)" where Field is one of the bindable's own properties.
// Anything else is a plain value.
static bool IsPlainValueText(TNotNull<const UScriptStruct*> BindableStruct, const TCHAR* Buffer)
{
	Buffer = FAsciiSet::Skip(Buffer, WhitespaceCharacters);
	if (*Buffer == TCHAR('\0') || *Buffer == TCHAR(')') || *Buffer == TCHAR(','))
	{
		return false;
	}

	// Text without brackets, like "0.2" or "ValueC", can only be a plain value.
	if (*Buffer != TCHAR('('))
	{
		return true;
	}

	// Text in brackets is a plain struct value if its first field is not one of the bindable's properties.
	// A plain struct whose first field has the same name as a bindable property, such as ConstantValue, is read as bindable text.
	const TCHAR* FieldNameStart = FAsciiSet::Skip(Buffer + 1, WhitespaceCharacters);
	TStringBuilder<64> FieldNameText;
	const TCHAR* FieldNameEnd = FPropertyHelpers::ReadToken(FieldNameStart, FieldNameText);
	if (FieldNameEnd == nullptr || FieldNameEnd == FieldNameStart || FieldNameText.ToView() == BindingPropertyName)
	{
		return false;
	}

	const FName FieldName(FieldNameText.ToView(), FNAME_Find);
	return FieldName.IsNone() || BindableStruct->FindPropertyByName(FieldName) == nullptr;
}

// Imports a plain value straight into the bindable's ConstantValue property.
// Returns the text after the value, or nullptr on failure.
static const TCHAR* ImportPlainValueText(FBindableValueBase& Bindable, TNotNull<const FProperty*> ConstantValueProperty,
	const TCHAR* Buffer, UObject* Parent, int32 PortFlags, TNotNull<FOutputDevice*> ErrorText)
{
	return ConstantValueProperty->ImportText_InContainer(Buffer, &Bindable, Parent, PortFlags, ErrorText);
}

// ImportPlainValueText overload for FBindableEnum.
// The old value is an enum entry name, which the int32 ConstantValue property cannot import.
// The text has no enum type name, so EnumClass must already be set, for example by the owner's initializer.
static const TCHAR* ImportPlainValueText(FBindableEnum& Bindable, TNotNull<const FProperty*>,
	const TCHAR* Buffer, UObject*, int32, TNotNull<FOutputDevice*> ErrorText)
{
	const UEnum* EnumClass = Bindable.GetEnumClass();
	if (EnumClass == nullptr)
	{
		TStringBuilder<64> Token;
		FPropertyHelpers::ReadToken(FAsciiSet::Skip(Buffer, WhitespaceCharacters), Token, /*bDottedNames=*/true);
		ErrorText->Logf(ELogVerbosity::Warning, TEXT("ImportText (FBindableEnum): No EnumClass to resolve plain value '%s'"), *Token);
		return nullptr;
	}

	int64 EnumValue = 0;
	const TCHAR* Result = UE::CoreUObject::ParseEnumValueFromBuffer(EnumClass, TEXT("FBindableEnum"), Buffer, EnumValue, ErrorText);
	if (Result != nullptr)
	{
		Bindable.SetConstantValue(static_cast<int32>(EnumValue));
	}
	return Result;
}

// ImportPlainValueText overload for FBindableStruct.
// An old struct value has no type name, which the FInstancedStruct ConstantValue property needs, so it is imported as StructClass.
// Unlike SerializeFromMismatchedTag, this cannot detect that the struct type has changed, so StructClass must already be the saved type.
// Structs with a native ImportTextItem, such as FGuid, read their own text even when it has no brackets.
static const TCHAR* ImportPlainValueText(FBindableStruct& Bindable, TNotNull<const FProperty*>,
	const TCHAR* Buffer, UObject* Parent, int32 PortFlags, TNotNull<FOutputDevice*> ErrorText)
{
	Buffer = FAsciiSet::Skip(Buffer, WhitespaceCharacters);

	UScriptStruct* StructClass = Bindable.GetStructClass();
	if (StructClass == nullptr)
	{
		ErrorText->Logf(ELogVerbosity::Warning, TEXT("ImportText (FBindableStruct): No StructClass to resolve plain value"));
		return nullptr;
	}

	FInstancedStruct Value;
	Value.InitializeAs(StructClass);
	const TCHAR* Result = StructClass->ImportText(Buffer, Value.GetMutableMemory(), Parent, PortFlags, ErrorText, StructClass->GetName());
	if (Result != nullptr)
	{
		Bindable.SetConstantValue(MoveTemp(Value));
	}
	return Result;
}

bool FBindableValueBase::ImportBindingText(const TCHAR*& Buffer, TUniquePtr<FUAFPropertyBinding>& OutBinding, int32 PortFlags)
{
	// Only THIS struct's own top-level __Binding counts: the Buffer may continue with sibling properties of a parent
	// struct, and nested bindables (e.g. inside container elements) carry their own __Binding.
	FString StructText = FString::ConstructFromPtrSize(Buffer, UE::UAF::Private::GetStructTextLength(Buffer));
	FString BindingText;

	// __Binding=() is the empty marker emitted by ExportBindingText when no binding is set.
	// Treat it as no-binding rather than importing a default-constructed FUAFPropertyBinding.
	if (UE::UAF::Private::ExtractTopLevelField(StructText, BindingPropertyName, BindingText) && BindingText != TEXT("()"))
	{
		OutBinding = MakeUnique<FUAFPropertyBinding>();
		FUAFPropertyBinding::StaticStruct()->ImportText(*BindingText,
			OutBinding.Get(),
			nullptr,
			PortFlags,
			GLog,
			TEXT("FUAFPropertyBinding"),
			/*bAllowNativeOverride=*/false);
	}
	else
	{
		OutBinding.Reset();
	}
	return true;
}

bool FBindableValueBase::ExportTextItem(FString& ValueStr, const FBindableValueBase& DefaultValue,
	UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	// Pass `this` as both Value and Defaults to force ALL UPROPERTYs to be exported.
	// FProperty::ExportText_Direct unconditionally exports when Data==Delta (pointer equality).
	// This avoids two issues:
	// 1. The self-comparison issue when callers pass Data as both value and default
	//    (e.g. FRigVMMemoryStorageStruct::GetDataAsString).
	// 2. Properties whose value happens to match a default-constructed instance being omitted
	//    (e.g. FBindableEnum::ConstantValue == 0 matching the default int32 value).
	FBindableValueBase::StaticStruct()->ExportText(ValueStr,
		this,
		this,
		Parent,
		PortFlags,
		ExportRootScope,
		/*bAllowNativeOverride=*/false);
	ExportBindingText(ValueStr, Binding.Get(), PortFlags);
	return true;
}

bool FBindableValueBase::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags,
	UObject* Parent, FOutputDevice* ErrorText)
{
	ImportBindingText(Buffer, Binding, PortFlags);
	// Import from a clean copy without __Binding to avoid "Unknown property" warnings
	// (the RigVM pin validation treats any import warning as an error and rejects the value).
	FString CleanText = RemoveBindingFromText(Buffer);
	const TCHAR* CleanPtr = *CleanText;
	const TCHAR* Result = FBindableValueBase::StaticStruct()->ImportText(CleanPtr, this, Parent, PortFlags, ErrorText,
		TEXT("FBindableValueBase"), /*bAllowNativeOverride=*/false);
	if (Result)
	{
		AdvancePastStructText(Buffer);
	}
	return Result != nullptr;
}

//------------------------------------------------------------------------------
// Per-type ExportTextItem/ImportTextItem implementations
//------------------------------------------------------------------------------

#define IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(StructType) \
	bool StructType::ExportTextItem(FString& ValueStr, const StructType& DefaultValue, \
		UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const \
	{ \
		StructType::StaticStruct()->ExportText(ValueStr, this, this, Parent, PortFlags, ExportRootScope, /*bAllowNativeOverride=*/false); \
		ExportBindingText(ValueStr, Binding.Get(), PortFlags); \
		return true; \
	} \
	bool StructType::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, \
		UObject* Parent, FOutputDevice* ErrorText) \
	{ \
		if (IsPlainValueText(StructType::StaticStruct(), Buffer)) \
		{ \
			static const FProperty* ConstantValueProperty = StructType::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(StructType, ConstantValue)); \
			FOutputDeviceNull NullErrorText; \
			const TCHAR* Result = ImportPlainValueText(*this, ConstantValueProperty, Buffer, Parent, PortFlags, ErrorText ? ErrorText : &NullErrorText); \
			if (Result == nullptr) \
			{ \
				return false; \
			} \
			Binding.Reset(); \
			Buffer = Result; \
			return true; \
		} \
		ImportBindingText(Buffer, Binding, PortFlags); \
		FString CleanText = RemoveBindingFromText(Buffer); \
		const TCHAR* CleanPtr = *CleanText; \
		const TCHAR* Result = StructType::StaticStruct()->ImportText(CleanPtr, this, Parent, PortFlags, ErrorText, \
			TEXT(#StructType), /*bAllowNativeOverride=*/false); \
		if (Result) \
		{ \
			AdvancePastStructText(Buffer); \
		} \
		return Result != nullptr; \
	}

IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableBool)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableFloat)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableDouble)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableInt32)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableInt64)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableByte)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableName)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableVector)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableQuat)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableTransform)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableEnum)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableStruct)
IMPLEMENT_BINDABLE_TEXT_SERIALIZATION(FBindableObject)

#undef IMPLEMENT_BINDABLE_TEXT_SERIALIZATION

namespace UE::UAF::Private
{
	static const TCHAR* BindableContainerValuesFieldName = TEXT("Values");
}

// Text form: (ContainerType=..,ValueType=..,ValueTypeObject=..,Values=<value text>,__Binding=(..)). The bag itself is not
// exported: its text names a generated layout struct that a new session cannot resolve, so the layout travels as the
// declared type and the values as the value property's own text.
bool FBindableContainer::ExportTextItem(FString& ValueStr, const FBindableContainer& DefaultValue,
	UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	ValueStr += TEXT("(");
	bool bFirst = true;

	// Write out ContainerType, ValueType, & ValueTypeObject via property iteration.
	for (TFieldIterator<FProperty> It(FBindableContainer::StaticStruct()); It; ++It)
	{
		if (It->GetFName() == GET_MEMBER_NAME_CHECKED(FBindableContainer, ConstantValue))
		{
			continue;
		}
		ValueStr += bFirst ? TEXT("") : TEXT(",");
		bFirst = false;
		ValueStr += It->GetName() + TEXT("=");
		It->ExportTextItem_InContainer(ValueStr, this, nullptr, Parent, PortFlags, ExportRootScope);
	}

	// Write out constant value
	if (const FProperty* ValueProperty = GetValueProperty())
	{
		ValueStr += FString::Printf(TEXT("%s%s="), bFirst ? TEXT("") : TEXT(","), UE::UAF::Private::BindableContainerValuesFieldName);
		ValueProperty->ExportTextItem_Direct(ValueStr, GetConstantValueMemory(), nullptr, Parent, PortFlags, ExportRootScope);
	}
	ValueStr += TEXT(")");

	ExportBindingText(ValueStr, Binding.Get(), PortFlags);
	return true;
}

bool FBindableContainer::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	// The type declared in code (e.g. by Make<>) wins over the text's, so pasted values convert into it. A container with no
	// declared type takes the text's type.
	const FAnimNextParamType DeclaredType = GetValueType();

	ImportBindingText(Buffer, Binding, PortFlags);
	FString CleanText = RemoveBindingFromText(Buffer);
	FString ValuesText;
	const bool bHasValues = UE::UAF::Private::ExtractTopLevelField(CleanText, UE::UAF::Private::BindableContainerValuesFieldName, ValuesText);

	const TCHAR* CleanPtr = *CleanText;
	if (FBindableContainer::StaticStruct()->ImportText(CleanPtr, this, Parent, PortFlags, ErrorText, TEXT("FBindableContainer"), /*bAllowNativeOverride=*/false) == nullptr)
	{
		// Only the type fields were imported; the constant still holds the declared type
		SetValueType(DeclaredType);
		return false;
	}

	// Read the values as the text's type
	ResetConstantValue();
	bool bImportedValues = true;
	if (bHasValues)
	{
		if (const FProperty* ValueProperty = GetValueProperty())
		{
			const TCHAR* ValuesPtr = *ValuesText;
			bImportedValues = ValueProperty->ImportText_Direct(ValuesPtr, GetMutableConstantValueMemory(), Parent, PortFlags, ErrorText) != nullptr;
		}
	}

	// Then convert them into the declared type, even if the import failed, so the type never changes
	if (DeclaredType.IsValid() && GetValueType() != DeclaredType)
	{
		SetValueType(DeclaredType);
		if (!TryConvertConstantValue())
		{
			UE_LOGF(LogAnimation, Warning, "FBindableContainer: the pasted values can't convert to the declared type %ls; the constant was reset.",
				*DeclaredType.ToString());
		}
	}

	if (!bImportedValues)
	{
		return false;
	}
	AdvancePastStructText(Buffer);
	return true;
}

//------------------------------------------------------------------------------
// Per-type Identical implementations (WithIdentical)
//
// Delta serialization compares each struct property against defaults to decide
// whether to write a property tag. Without WithIdentical, the comparison only
// checks UPROPERTYs and misses the non-UPROPERTY Binding. When ConstantValue
// is at its default, the struct appears "identical" and the property tag is
// skipped -- silently dropping the binding on save.
//------------------------------------------------------------------------------

bool FBindableValueBase::BindingsIdentical(const FBindableValueBase* Other, const UScriptStruct* ConcreteStruct, uint32 PortFlags) const
{
	if (!Other)
	{
		return false;
	}

	// Compare binding presence
	if (HasBinding() != Other->HasBinding())
	{
		return false;
	}

	// Compare binding contents
	if (HasBinding())
	{
		if (!FUAFPropertyBinding::StaticStruct()->CompareScriptStruct(Binding.Get(), Other->Binding.Get(), PortFlags))
		{
			return false;
		}
	}

	// Compare all UPROPERTYs (ConstantValue, EnumClass, StructClass, etc.)
	for (TFieldIterator<FProperty> It(ConcreteStruct); It; ++It)
	{
		if (!It->Identical_InContainer(this, Other, 0, PortFlags))
		{
			return false;
		}
	}

	return true;
}

#define IMPLEMENT_BINDABLE_IDENTICAL(StructType) \
	bool StructType::Identical(const StructType* Other, uint32 PortFlags) const \
	{ \
		return BindingsIdentical(Other, StructType::StaticStruct(), PortFlags); \
	}

IMPLEMENT_BINDABLE_IDENTICAL(FBindableBool)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableFloat)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableDouble)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableInt32)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableInt64)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableByte)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableName)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableVector)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableQuat)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableTransform)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableEnum)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableStruct)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableObject)
IMPLEMENT_BINDABLE_IDENTICAL(FBindableContainer)

#undef IMPLEMENT_BINDABLE_IDENTICAL

#if WITH_SERIALIZE_FROM_MISMATCHED_TAG
/**
* Implements SerializeFromMismatchedTag for bindable types wrapping a POD value.
* Reads the old property value and assigns it to ConstantValue. Binding stays null.
*/
#define IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG(BindableType, ValueType, PropertyTypeName) \
	bool BindableType::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot) \
	{ \
		if (Tag.Type == PropertyTypeName) \
		{ \
			ValueType OldValue{}; \
			Slot << OldValue; \
			ConstantValue = OldValue; \
			return true; \
		} \
	return false; \
	}

IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG(FBindableFloat, float, NAME_FloatProperty)
IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG(FBindableDouble, double, NAME_DoubleProperty)
IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG(FBindableInt32, int32, NAME_IntProperty)
IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG(FBindableInt64, int64, NAME_Int64Property)
IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG(FBindableByte, uint8, NAME_ByteProperty)
IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG(FBindableName, FName, NAME_NameProperty)

bool FBindableBool::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	if (Tag.Type == NAME_BoolProperty)
	{
		ConstantValue = Tag.BoolVal != 0;
		return true;
	}
	return false;
}

bool FBindableVector::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
    if (Tag.GetType().IsStruct(NAME_Vector) || 
        Tag.GetType().IsStruct(NAME_Vector3f) || 
        Tag.GetType().IsStruct(NAME_Vector3d))
    {
        UScriptStruct* OldStruct = UE::UAF::Private::ResolveTypeFromPropertyTag<UScriptStruct>(Tag);
        if (!OldStruct)
        {
            UE_LOGF(LogAnimation, Warning,
                "FBindableVector: could not resolve struct type for property '%ls'",
                *Tag.Name.ToString());
            return false;
        }

        UScriptStruct* CurrentStruct = TBaseStructure<FVector>::Get();
        if (OldStruct == CurrentStruct)
        {
            Slot << ConstantValue;
        }
        else if (OldStruct->GetFName() == NAME_Vector3f)
        {
            FVector3f Temp;
            Slot << Temp;
            ConstantValue = FVector(Temp);
            if constexpr (!std::is_same_v<FVector::FReal, float>)
            {
                UE_LOGF(LogAnimation, Verbose, UTF8TEXT("FBindableVector: float→double promotion for property '%ls'"), *Tag.Name.ToString());
            }
        }
        else if (OldStruct->GetFName() == NAME_Vector3d)
        {
            FVector3d Temp;
            Slot << Temp;
            ConstantValue = FVector(Temp);
            if constexpr (!std::is_same_v<FVector::FReal, double>)
            {
                UE_LOGF(LogAnimation, Verbose, UTF8TEXT("FBindableVector: double→float narrowing for property '%ls'"), *Tag.Name.ToString());
            }
        }
        else
        {
            UE_LOGF(LogAnimation, Warning,
                "FBindableVector: unsupported vector variant '%ls' for property '%ls'",
                *OldStruct->GetName(), *Tag.Name.ToString());
            return false;
        }
        return true;
    }
    return false;
}

bool FBindableQuat::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
    if (Tag.GetType().IsStruct(NAME_Quat) || 
        Tag.GetType().IsStruct(NAME_Quat4f) || 
        Tag.GetType().IsStruct(NAME_Quat4d))
    {
        UScriptStruct* OldStruct = UE::UAF::Private::ResolveTypeFromPropertyTag<UScriptStruct>(Tag);
        if (!OldStruct)
        {
            UE_LOGF(LogAnimation, Warning,
                "FBindableQuat: could not resolve struct type for property '%ls'",
                *Tag.Name.ToString());
            return false;
        }

        UScriptStruct* CurrentStruct = TBaseStructure<FQuat>::Get();
        if (OldStruct == CurrentStruct)
        {
            Slot << ConstantValue;
        }
        else if (OldStruct->GetFName() == NAME_Quat4f)
        {
            FQuat4f Temp;
            Slot << Temp;
            ConstantValue = FQuat(Temp);
            if constexpr (!std::is_same_v<FQuat::FReal, float>)
            {
                UE_LOGF(LogAnimation, Verbose, UTF8TEXT("FBindableQuat: float→double promotion for property '%ls'"), *Tag.Name.ToString());
            }
        }
        else if (OldStruct->GetFName() == NAME_Quat4d)
        {
            FQuat4d Temp;
            Slot << Temp;
            ConstantValue = FQuat(Temp);
            if constexpr (!std::is_same_v<FQuat::FReal, double>)
            {
                UE_LOGF(LogAnimation, Verbose, UTF8TEXT("FBindableQuat: double→float narrowing for property '%ls'"), *Tag.Name.ToString());
            }
        }
        else
        {
            UE_LOGF(LogAnimation, Warning,
                "FBindableQuat: unsupported quat variant '%ls' for property '%ls'",
                *OldStruct->GetName(), *Tag.Name.ToString());
            return false;
        }
        return true;
    }
    return false;
}

bool FBindableTransform::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
    if (Tag.GetType().IsStruct(NAME_Transform) || 
        Tag.GetType().IsStruct(NAME_Transform3f) || 
        Tag.GetType().IsStruct(NAME_Transform3d))
    {
        UScriptStruct* OldStruct = UE::UAF::Private::ResolveTypeFromPropertyTag<UScriptStruct>(Tag);
        if (!OldStruct)
        {
            UE_LOGF(LogAnimation, Warning,
                "FBindableTransform: could not resolve struct type for property '%ls'",
                *Tag.Name.ToString());
            return false;
        }

        UScriptStruct* CurrentStruct = TBaseStructure<FTransform>::Get();
        if (OldStruct == CurrentStruct)
        {
            CurrentStruct->SerializeItem(Slot, &ConstantValue, nullptr);
        }
        else if (OldStruct->GetFName() == NAME_Transform3f)
        {
            FTransform3f Temp;
            Slot << Temp;
            ConstantValue = FTransform(Temp);
            if constexpr (!std::is_same_v<FTransform::FReal, float>)
            {
                UE_LOGF(LogAnimation, Verbose, UTF8TEXT("FBindableTransform: float→double promotion for property '%ls'"), *Tag.Name.ToString());
            }
        }
        else if (OldStruct->GetFName() == NAME_Transform3d)
        {
            FTransform3d Temp;
            Slot << Temp;
            ConstantValue = FTransform(Temp);
            if constexpr (!std::is_same_v<FTransform::FReal, double>)
            {
                UE_LOGF(LogAnimation, Verbose, UTF8TEXT("FBindableTransform: double→float narrowing for property '%ls'"), *Tag.Name.ToString());
            }
        }
        else
        {
            UE_LOGF(LogAnimation, Warning,
                "FBindableTransform: unsupported transform variant '%ls' for property '%ls'",
                *OldStruct->GetName(), *Tag.Name.ToString());
            return false;
        }
        return true;
    }
    return false;
}

bool FBindableEnum::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	FArchive& Ar = Slot.GetUnderlyingArchive();

	// UE5 enum class: EnumProperty(EnumName(/Script/Module), ByteProperty)
	if (Tag.Type == NAME_EnumProperty)
	{
		FName EnumValueName;
		Slot << EnumValueName;
		EnumClass = UE::UAF::Private::ResolveTypeFromPropertyTag<UEnum>(Tag);
		if (EnumClass)
		{
			const int64 EnumValue = EnumClass->GetValueByName(EnumValueName);
			ConstantValue = (EnumValue != INDEX_NONE) ? static_cast<int32>(EnumValue) : 0;
		}
		else
		{
			UE_LOGF(LogAnimation, Error,
				"FBindableEnum::SerializeFromMismatchedTag: could not resolve enum '%ls' for property '%ls'",
				*WriteToString<64>(Tag.GetType().GetParameterName(0)), *Tag.Name.ToString());
		}
		
		return true;
	}

	// UE4-style byte enum: ByteProperty(EnumName(/Script/Module)), we check Parameter count here to only catch Enum byte properties (regular byte properties have a zero parameter count)
	if (Tag.Type == NAME_ByteProperty && Tag.GetType().GetParameterCount() > 0)
	{
		FName EnumValueName;
		Slot << EnumValueName;
		EnumClass = UE::UAF::Private::ResolveTypeFromPropertyTag<UEnum>(Tag);
		
		if (EnumClass)
		{
			const int64 EnumValue = EnumClass->GetValueByName(EnumValueName);
			ConstantValue = (EnumValue != INDEX_NONE) ? static_cast<int32>(EnumValue) : 0;
		}
		else
		{
			UE_LOGF(LogAnimation, Error,
				"FBindableEnum::SerializeFromMismatchedTag: could not resolve enum '%ls' for property '%ls'",
				*WriteToString<64>(Tag.GetType().GetParameterName(0)), *Tag.Name.ToString());
		}
		
		return true;
	}

	return false;
}

bool FBindableStruct::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	if (Tag.Type == NAME_StructProperty)
	{
		UScriptStruct* OldStructType = UE::UAF::Private::ResolveTypeFromPropertyTag<UScriptStruct>(Tag);
		if (!OldStructType)
		{
			UE_LOGF(LogAnimation, Error,
				"FBindableStruct::SerializeFromMismatchedTag: could not resolve struct '%ls' for property '%ls'",
				*WriteToString<64>(Tag.GetType().GetParameterName(0)), *Tag.Name.ToString());
			return false;
		}
		
		if (StructClass && StructClass != OldStructType)
		{
			UE_LOGF(LogAnimation, Warning,
				"FBindableStruct::SerializeFromMismatchedTag: StructClass changed from '%ls' to '%ls' for property '%ls'",
				*StructClass->GetName(), *OldStructType->GetName(), *Tag.Name.ToString());
		}

		ConstantValue.InitializeAs(OldStructType);
		OldStructType->SerializeItem(Slot, ConstantValue.GetMutableMemory(), nullptr);
		StructClass = OldStructType;
		return true;
	}

	return false;
}

namespace UE::UAF::Private
{
	// Whether a saved array's inner property tag describes the same element layout as InInner, so the payload can be
	// replayed directly into a value of InInner's array
	static bool IsLegacyArrayInnerCompatible(const FPropertyTag& Tag, const FProperty* InInner)
	{
		const FPropertyTypeName SavedInner = Tag.GetType().GetParameter(0);
		if (const FStructProperty* StructInner = CastField<FStructProperty>(InInner))
		{
			return StructInner->Struct && SavedInner.IsStruct(StructInner->Struct->GetFName());
		}
		if (CastField<FObjectProperty>(InInner))
		{
			// Class is not compared: the object property nulls loaded elements that aren't of its class
			return SavedInner.GetName() == NAME_ObjectProperty;
		}
		if (const FByteProperty* ByteInner = CastField<FByteProperty>(InInner))
		{
			// An enum-typed byte serializes its elements as names; a plain byte as raw values
			return SavedInner.GetName() == NAME_ByteProperty && (SavedInner.GetParameterCount() != 0) == (ByteInner->Enum != nullptr);
		}
		return SavedInner.GetName() == InInner->GetID();
	}
}

bool FBindableContainer::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	const FArrayProperty* ValueArrayProperty = CastField<FArrayProperty>(GetValueProperty());
	if (Tag.Type != NAME_ArrayProperty || ValueArrayProperty == nullptr || ValueArrayProperty->Inner == nullptr)
	{
		return false;
	}

	// Legacy TArray<FBindableObject> (independently bindable elements) into an object array: rebuild that layout
	// through a property bag, replay the payload with the same code that wrote it, and keep each element's constant.
	// Per-element bindings cannot be represented on a whole-container binding and are dropped.
	const FObjectPropertyBase* ObjectInner = CastField<FObjectPropertyBase>(ValueArrayProperty->Inner);
	if (ObjectInner && Tag.GetType().GetParameter(0).IsStruct(FBindableObject::StaticStruct()->GetFName()))
	{
		static const FName LegacyName(TEXT("LegacyBindableObjects"));
		FInstancedPropertyBag LegacyBag;
		LegacyBag.AddProperties({ FPropertyBagPropertyDesc(LegacyName, EPropertyBagContainerType::Array, EPropertyBagPropertyType::Struct, FBindableObject::StaticStruct()) });

		const FPropertyBagPropertyDesc* LegacyDesc = LegacyBag.FindPropertyDescByName(LegacyName);
		const FArrayProperty* LegacyArrayProp = LegacyDesc ? CastField<FArrayProperty>(LegacyDesc->CachedProperty) : nullptr;
		if (LegacyArrayProp == nullptr || !LegacyBag.GetMutableValue().IsValid())
		{
			UE_LOGF(LogAnimation, Error,
				"FBindableContainer::SerializeFromMismatchedTag: could not reconstruct the legacy TArray<FBindableObject> layout for property '%ls'; its constant list needs re-authoring.",
				*Tag.Name.ToString());
			return false;
		}

		void* LegacyArrayAddr = LegacyArrayProp->ContainerPtrToValuePtr<void>(LegacyBag.GetMutableValue().GetMemory());
		LegacyArrayProp->SerializeItem(Slot, LegacyArrayAddr, nullptr);

		FScriptArrayHelper LegacyHelper(LegacyArrayProp, LegacyArrayAddr);
		FScriptArrayHelper ValueHelper(ValueArrayProperty, GetMutableConstantValueMemory());
		ValueHelper.Resize(LegacyHelper.Num());
		int32 NumDroppedBindings = 0;
		for (int32 ElementIndex = 0; ElementIndex < LegacyHelper.Num(); ++ElementIndex)
		{
			const FBindableObject& LegacyElement = *reinterpret_cast<const FBindableObject*>(LegacyHelper.GetRawPtr(ElementIndex));
			ObjectInner->SetObjectPropertyValue(ValueHelper.GetRawPtr(ElementIndex), LegacyElement.GetConstantValue());
			NumDroppedBindings += LegacyElement.HasBinding() ? 1 : 0;
		}

		if (NumDroppedBindings > 0)
		{
			UE_LOGF(LogAnimation, Warning,
				"FBindableContainer: property '%ls' migrated %d legacy element(s) but dropped %d per-element binding(s); bind the whole container instead.",
				*Tag.Name.ToString(), LegacyHelper.Num(), NumDroppedBindings);
		}
		return true;
	}

	// Plain TArray<Elem> with a matching element layout: replay the payload straight into the constant
	if (UE::UAF::Private::IsLegacyArrayInnerCompatible(Tag, ValueArrayProperty->Inner))
	{
		ValueArrayProperty->SerializeItem(Slot, GetMutableConstantValueMemory(), nullptr);
		return true;
	}

	return false;
}

bool FBindableObject::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	if (Tag.Type == NAME_ObjectProperty)
	{
		UObject* OldValue = nullptr;
		Slot << OldValue;
		ConstantValue = OldValue;

		ObjectClass = UE::UAF::Private::ResolveTypeFromPropertyTag<UClass>(Tag);
		if (!ObjectClass && OldValue)
		{
			ObjectClass = OldValue->GetClass();
		}
		
		if (!ObjectClass)
		{
			UE_LOGF(LogAnimation, Error,
				"FBindableObject::SerializeFromMismatchedTag: could not resolve object class '%ls' for property '%ls'",
				*WriteToString<64>(Tag.GetType().GetParameterName(0)), *Tag.Name.ToString());
		}
		
		return true;
	}
	
	return false;
}

#undef IMPLEMENT_BINDABLE_POD_SERIALIZE_FROM_MISMATCHED_TAG
#endif // WITH_SERIALIZE_FROM_MISMATCHED_TAG
