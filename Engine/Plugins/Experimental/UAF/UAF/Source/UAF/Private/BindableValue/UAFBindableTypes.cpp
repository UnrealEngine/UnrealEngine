// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFBindableTypes.h"

#include "UAFAssetInstance.h"
#include "Param/ParamType.h"
#include "PropertyBindingDataView.h"
#include "PropertyBindingPath.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"

#include <type_traits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBindableTypes)

//------------------------------------------------------------------------------
// Private helpers
//------------------------------------------------------------------------------

namespace UE::UAF::Private
{
	/**
	 * Resolves a SubProperty binding into OutMem (slow path).
	 * TargetProp is used only for float<->double numeric coercion; pass nullptr to skip.
	 */
	static bool ResolveSubPropertyToMem(
		const FUAFPropertyBinding& Binding,
		const FProperty*           TargetProp,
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

		const FNumericProperty* NumLeaf   = CastField<FNumericProperty>(LeafProp);
		const FNumericProperty* NumTarget = TargetProp ? CastField<FNumericProperty>(TargetProp) : nullptr;
		const FBoolProperty* BoolLeaf  = CastField<FBoolProperty>(LeafProp);
		if (NumLeaf && NumTarget && NumLeaf->IsFloatingPoint() && NumTarget->IsFloatingPoint())
		{
			NumTarget->SetFloatingPointPropertyValue(
				OutMem,
				NumLeaf->GetFloatingPointPropertyValue(Leaf.GetPropertyAddress()));
		}
		else if (BoolLeaf && NumTarget)
		{
			// Bool coerces to a numeric target as 0/1
			const bool bValue = BoolLeaf->GetPropertyValue(Leaf.GetPropertyAddress());
			if (NumTarget->IsFloatingPoint())
			{
				NumTarget->SetFloatingPointPropertyValue(OutMem, bValue ? 1.0 : 0.0);
			}
			else
			{
				NumTarget->SetIntPropertyValue(OutMem, bValue ? (int64)1 : (int64)0);
			}
		}
		else
		{
			LeafProp->CopySingleValue(OutMem, Leaf.GetPropertyAddress());
		}

		SourceStructProp->Struct->DestroyStruct(StructBuf.GetData());
		return true;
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

	static bool ResolveVariableToMem(
		const FAnimNextVariableReference& SourceVariable,
		const FAnimNextParamType&          TargetParamType,
		void*                              OutMem,
		int32                              OutMemSize,
		FUAFAssetInstance&                 Instance)
	{
		const EPropertyBagResult Result = Instance.GetVariable(
			SourceVariable,
			TargetParamType,
			TArrayView<uint8>(static_cast<uint8*>(OutMem), OutMemSize));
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
	 * Shared resolution logic for all simple FBindableXxx types.
	 * Handles Variable and SubProperty binding modes, falling back to ConstantValue.
	 * Scalar types (bool, float, etc.) pass TargetProp for float<->double coercion;
	 * struct types (FVector, FQuat) pass nullptr.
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

		switch (Binding->SourceType)
		{
		case EUAFBindingSourceType::Variable:
			{
				if (Binding->SourceVariable.IsNone())
				{
					return ConstantValue;
				}

				T Out{};
				if (Instance->GetVariable(Binding->SourceVariable, Out) != EPropertyBagResult::Success)
				{
					return ConstantValue;
				}
				return Out;
			}
		case EUAFBindingSourceType::SubProperty:
			{
				const FProperty* TargetProp = nullptr;
				if constexpr (std::is_arithmetic_v<T>)
				{
					static const FProperty* CachedProp = BindableType::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(BindableType, ConstantValue));
					TargetProp = CachedProp;
				}
				// Zero-init: the leaf property may be smaller than T (e.g. uint8 sub-property → int32).
				T Out{};
				if (!ResolveSubPropertyToMem(*Binding, TargetProp, &Out, *Instance))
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
				const FProperty* TargetProp = nullptr;
				if constexpr (std::is_arithmetic_v<T>)
				{
					static const FProperty* CachedProp = BindableType::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(BindableType, ConstantValue));
					TargetProp = CachedProp;
				}
				// Zero-init: the function return type may be smaller than T (e.g. uint8 enum → int32).
				T Out{};
				if (!ResolveFunctionBindingToMem(*Binding, TargetProp, &Out, sizeof(T), *Instance))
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

			// Determine the source enum's actual underlying byte size.
			// FByteProperty (uint8 enum) has ElementSize 1; FEnumProperty wraps a numeric property.
			int32 ReadSize = sizeof(int32);
			const FProperty* SourceProp = ResolvedBinding.SourceVariable.ResolveProperty();
			if (const FEnumProperty* EnumProp = SourceProp ? CastField<FEnumProperty>(SourceProp) : nullptr)
			{
				if (!ensureMsgf(EnumProp->GetElementSize() <= sizeof(int32),
					TEXT("FBindableEnum: enum '%s' has underlying size %u which exceeds int32; binding ignored"),
					*EnumProp->GetName(), static_cast<uint32>(EnumProp->GetElementSize())))
				{
					return ConstantValue;
				}
				ReadSize = static_cast<int32>(EnumProp->GetElementSize());
			}
			else if (const FByteProperty* ByteProp = SourceProp ? CastField<FByteProperty>(SourceProp) : nullptr)
			{
				ReadSize = static_cast<int32>(ByteProp->GetElementSize());
			}

			// Zero-init before writing — the source may be smaller than int32 (e.g. uint8 enum)
			// and we must not leave upper bytes as garbage from ConstantValue.
			int32 Out = 0;
			if (!UE::UAF::Private::ResolveVariableToMem(ResolvedBinding.SourceVariable, ParamType, &Out, ReadSize, *Instance))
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
			if (!UE::UAF::Private::ResolveSubPropertyToMem(ResolvedBinding, nullptr, &Out, *Instance))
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
			static const FProperty* CachedProp = FBindableEnum::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FBindableEnum, ConstantValue));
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
				&Out, sizeof(TObjectPtr<UObject>), *Instance))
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
				*OptBinding, nullptr, &Out, *Instance);
			return Out;
		}
	case EUAFBindingSourceType::Function:
		{
			if (OptBinding->SourceFunction.IsNone())
			{
				return ConstantValue;
			}
			static const FProperty* CachedProp = FBindableObject::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FBindableObject, ConstantValue));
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

/** Creates a copy of THIS struct's text (up to matching ')') with __Binding=(...) stripped out.
 *  The Buffer may contain text for sibling properties — only the first (...) is copied. */
static FString RemoveBindingFromText(const TCHAR* Buffer)
{
	// Find the end of this struct's text (matching closing paren)
	int32 StructLen = 0;
	if (*Buffer == TCHAR('('))
	{
		int32 Depth = 0;
		while (Buffer[StructLen])
		{
			if (Buffer[StructLen] == TCHAR('('))
			{
				Depth++;
			}
			else if (Buffer[StructLen] == TCHAR(')'))
			{
				if (--Depth <= 0)
				{
					StructLen++;
					break;
				}
			}
			StructLen++;
		}
	}
	else
	{
		StructLen = FCString::Strlen(Buffer);
	}

	// Copy only this struct's text
	FString Text = FString::ConstructFromPtrSize(Buffer, StructLen);
	int32 BindingIdx = Text.Find(BindingPropertyName);
	if (BindingIdx == INDEX_NONE)
	{
		return Text;
	}

	// Include leading comma in removal
	int32 Start = BindingIdx;
	if (Start > 0 && Text[Start - 1] == TCHAR(','))
	{
		Start--;
	}

	// Find end by matching nested parens after __Binding=
	int32 End = BindingIdx + FCString::Strlen(BindingPropertyName);
	if (End < Text.Len() && Text[End] == TCHAR('='))
	{
		End++;
		int32 Depth = 0;
		while (End < Text.Len())
		{
			const TCHAR Ch = Text[End];
			if (Ch == TCHAR('('))
			{
				Depth++;
			}
			else if (Ch == TCHAR(')'))
			{
				if (--Depth <= 0)
				{
					End++;
					break;
				}
			}
			End++;
		}
	}
	Text.RemoveAt(Start, End - Start);
	return Text;
}

/** Advances Buffer past the outermost (...) struct text. */
static void AdvancePastStructText(const TCHAR*& Buffer)
{
	int32 Depth = 0;
	while (*Buffer)
	{
		if (*Buffer == TCHAR('('))
		{
			Depth++;
		}
		else if (*Buffer == TCHAR(')'))
		{
			if (--Depth <= 0)
			{
				Buffer++;
				return;
			}
		}
		Buffer++;
	}
}

bool FBindableValueBase::ImportBindingText(const TCHAR*& Buffer, TUniquePtr<FUAFPropertyBinding>& OutBinding, int32 PortFlags)
{
	// Find the end of THIS struct's text (the matching ')' for the opening '(').
	// The Buffer may contain text for subsequent sibling properties in a parent struct,
	// so we must NOT search beyond our own closing paren — otherwise we'd pick up
	// a __Binding from a later sibling.
	const TCHAR* SearchEnd = Buffer;
	if (*SearchEnd == TCHAR('('))
	{
		int32 Depth = 0;
		while (*SearchEnd)
		{
			if (*SearchEnd == TCHAR('('))
			{
				Depth++;
			}
			else if (*SearchEnd == TCHAR(')'))
			{
				if (--Depth <= 0)
				{
					SearchEnd++; // include the closing ')'
					break;
				}
			}
			SearchEnd++;
		}
	}

	// Search for __Binding only within this struct's text
	const TCHAR* BindingStart = nullptr;
	const int32 BindingNameLen = FCString::Strlen(BindingPropertyName);
	for (const TCHAR* Scan = Buffer; Scan + BindingNameLen <= SearchEnd; Scan++)
	{
		if (FCString::Strncmp(Scan, BindingPropertyName, BindingNameLen) == 0)
		{
			BindingStart = Scan;
			break;
		}
	}

	if (BindingStart)
	{
		// Advance past "__Binding="
		const TCHAR* ValueStart = BindingStart + BindingNameLen;
		if (*ValueStart == TCHAR('='))
		{
			ValueStart++;
			// __Binding=() is the empty marker emitted by ExportBindingText when no binding is set.
			// Treat it as no-binding rather than importing a default-constructed FUAFPropertyBinding.
			if (ValueStart[0] == TCHAR('(') && ValueStart[1] == TCHAR(')'))
			{
				OutBinding.Reset();
			}
			else
			{
				OutBinding = MakeUnique<FUAFPropertyBinding>();
				FUAFPropertyBinding::StaticStruct()->ImportText(ValueStart,
					OutBinding.Get(),
					nullptr,
					PortFlags,
					GLog,
					TEXT("FUAFPropertyBinding"),
					/*bAllowNativeOverride=*/false);
			}
		}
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
