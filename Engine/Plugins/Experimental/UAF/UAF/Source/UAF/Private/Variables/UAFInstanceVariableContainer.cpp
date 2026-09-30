// Copyright Epic Games, Inc. All Rights Reserved.

#include "Variables/UAFInstanceVariableContainer.h"

#include "AnimNextRigVMAsset.h"
#include "StructUtils/UserDefinedStruct.h"

#include "RigVMRuntimeAsset.h"
#include "Variables/StructDataCache.h"
#include "VariableOverrides.h"
#include "Param/ParamType.h"
#include "Variables/VariableOverridesCollection.h"
#include "Variables/UAFVariableTypeConversion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFInstanceVariableContainer)

namespace UE::UAF::Private
{
	// Utility functions for type conversion, adapted from UE::StructUtils::Private in PropertyBag.cpp

	bool CanCastTo(const UStruct* From, const UStruct* To)
	{
		return From != nullptr && To != nullptr && From->IsChildOf(To);
	}

	EPropertyBagResult GetPropertyAsInt64(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, int64& OutValue)
	{
		TValueOrError<int64, void> Result = UE::StructUtils::GetPropertyValueAsInt64(InProperty, Address);
		if (Result.HasValue())
		{
			OutValue = Result.GetValue();
			return EPropertyBagResult::Success;
		}
		return EPropertyBagResult::TypeMismatch;
	}

	EPropertyBagResult GetPropertyAsUInt64(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, uint64& OutValue)
	{
		TValueOrError<uint64, void> Result = UE::StructUtils::GetPropertyValueAsUInt64(InProperty, Address);
		if (Result.HasValue())
		{
			OutValue = Result.GetValue();
			return EPropertyBagResult::Success;
		}
		return EPropertyBagResult::TypeMismatch;
	}

	EPropertyBagResult GetPropertyAsDouble(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, double& OutValue)
	{
		TValueOrError<double, void> Result = UE::StructUtils::GetPropertyValueAsDouble(InProperty, Address);
		if (Result.HasValue())
		{
			OutValue = Result.GetValue();
			return EPropertyBagResult::Success;
		}
		return EPropertyBagResult::TypeMismatch;
	}

	// Generic property getter. Used for FName, FString, FText. 
	template<typename T, typename PropT>
	EPropertyBagResult GetPropertyValue(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, T& OutValue)
	{
		check(Address != nullptr);
		check(InProperty != nullptr);

		if (!InProperty->IsA<PropT>())
		{
			return EPropertyBagResult::TypeMismatch;
		}

		const PropT* Property = CastFieldChecked<PropT>(InProperty);
		OutValue = Property->GetPropertyValue(Address);

		return EPropertyBagResult::Success;
	}

	EPropertyBagResult GetPropertyValueAsEnum(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, const UEnum* RequestedEnum, uint8& OutValue)
	{
		check(Address != nullptr);
		check(InProperty != nullptr);

		if (InValueType != EPropertyBagPropertyType::Enum)
		{
			return EPropertyBagResult::TypeMismatch;
		}

		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(InProperty))
		{
			const FNumericProperty* UnderlyingProperty = EnumProperty->GetUnderlyingProperty();
			check(UnderlyingProperty);

			if (RequestedEnum != EnumProperty->GetEnum())
			{
				return EPropertyBagResult::TypeMismatch;
			}

			OutValue = static_cast<uint8>(UnderlyingProperty->GetUnsignedIntPropertyValue(Address));
			return EPropertyBagResult::Success;
		}
		else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(InProperty))
		{
			if (RequestedEnum != ByteProperty->Enum)
			{
				return EPropertyBagResult::TypeMismatch;
			}
			OutValue = ByteProperty->GetPropertyValue(Address);
			return EPropertyBagResult::Success;
		}
		else
		{
			return EPropertyBagResult::TypeMismatch;
		}
	}

	EPropertyBagResult GetPropertyValueAsStruct(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, const UScriptStruct* RequestedStruct, uint8* OutValue)
	{
		check(Address != nullptr);
		check(InProperty != nullptr);

		if (InValueType != EPropertyBagPropertyType::Struct)
		{
			return EPropertyBagResult::TypeMismatch;
		}

		const FStructProperty* StructProperty = CastFieldChecked<FStructProperty>(InProperty);
		check(StructProperty->Struct);
		check(RequestedStruct);

		if (CanCastTo(StructProperty->Struct, RequestedStruct) == false)
		{
			return EPropertyBagResult::TypeMismatch;
		}

		// We dont use the property here to avoid copying more than we need if we are 'casting' from derived to base
		RequestedStruct->CopyScriptStruct(OutValue, Address, 1);

		return EPropertyBagResult::Success;
	}

	EPropertyBagResult GetPropertyValueAsObject(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, const UClass* RequestedClass, UObject*& OutValue)
	{
		check(Address != nullptr);
		check(InProperty != nullptr);

		if (InValueType != EPropertyBagPropertyType::Object
			&& InValueType != EPropertyBagPropertyType::SoftObject
			&& InValueType != EPropertyBagPropertyType::Class
			&& InValueType != EPropertyBagPropertyType::SoftClass)
		{
			return EPropertyBagResult::TypeMismatch;
		}

		const FObjectPropertyBase* ObjectProperty = CastFieldChecked<FObjectPropertyBase>(InProperty);
		check(ObjectProperty->PropertyClass);

		if (RequestedClass != nullptr && CanCastTo(ObjectProperty->PropertyClass, RequestedClass) == false)
		{
			return EPropertyBagResult::TypeMismatch;
		}

		OutValue = ObjectProperty->GetObjectPropertyValue(Address);

		return EPropertyBagResult::Success;
	}

	EPropertyBagResult GetPropertyValueAsSoftPath(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, FSoftObjectPath& OutValue)
	{
		check(Address != nullptr);
		check(InProperty != nullptr);

		if (InValueType != EPropertyBagPropertyType::SoftObject
			&& InValueType != EPropertyBagPropertyType::SoftClass)
		{
			return EPropertyBagResult::TypeMismatch;
		}

		const FSoftObjectProperty* SoftObjectProperty = CastFieldChecked<FSoftObjectProperty>(InProperty);
		check(SoftObjectProperty->PropertyClass);

		OutValue = SoftObjectProperty->GetPropertyValue(Address).ToSoftObjectPath();

		return EPropertyBagResult::Success;
	}

	EPropertyBagResult GetValueBool(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, bool& OutValue)
	{
		int64 ReturnValue = 0;
		const EPropertyBagResult Result = GetPropertyAsInt64(InProperty, InValueType, Address, ReturnValue);
		if (Result == EPropertyBagResult::Success)
		{
			OutValue = ReturnValue != 0;
		}
		return Result;
	}

	EPropertyBagResult GetValueByte(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, uint8& OutValue)
	{
		uint64 ReturnValue = 0;
		const EPropertyBagResult Result = GetPropertyAsUInt64(InProperty, InValueType, Address, ReturnValue);
		if (Result == EPropertyBagResult::Success)
		{
			OutValue = static_cast<uint8>(ReturnValue);
		}
		return Result;
	}

	EPropertyBagResult GetValueInt32(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, int32& OutValue)
	{
		int64 ReturnValue = 0;
		const EPropertyBagResult Result = GetPropertyAsInt64(InProperty, InValueType, Address, ReturnValue);
		if (Result == EPropertyBagResult::Success)
		{
			OutValue = static_cast<int32>(ReturnValue);
		}
		return Result;
	}

	EPropertyBagResult GetValueUInt32(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, uint32& OutValue)
	{
		uint64 ReturnValue = 0;
		const EPropertyBagResult Result = GetPropertyAsUInt64(InProperty, InValueType, Address, ReturnValue);
		if (Result == EPropertyBagResult::Success)
		{
			OutValue = static_cast<uint32>(ReturnValue);
		}
		return Result;
	}

	EPropertyBagResult GetValueInt64(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, int64& OutValue)
	{
		return GetPropertyAsInt64(InProperty, InValueType, Address, OutValue);
	}

	EPropertyBagResult GetValueUInt64(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, uint64& OutValue)
	{
		return GetPropertyAsUInt64(InProperty, InValueType, Address, OutValue);
	}

	EPropertyBagResult GetValueFloat(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, float& OutValue)
	{
		double ReturnValue = 0;
		const EPropertyBagResult Result = GetPropertyAsDouble(InProperty, InValueType, Address, ReturnValue);
		if (Result == EPropertyBagResult::Success)
		{
			OutValue = static_cast<float>(ReturnValue);
		}
		return Result;
	}

	EPropertyBagResult GetValueDouble(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, double& OutValue)
	{
		return GetPropertyAsDouble(InProperty, InValueType, Address, OutValue);
	}

	EPropertyBagResult GetValueName(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, FName& OutValue)
	{
		return GetPropertyValue<FName, FNameProperty>(InProperty, InValueType, Address, OutValue);
	}

	EPropertyBagResult GetValueString(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, FString& OutValue)
	{
		return GetPropertyValue<FString, FStrProperty>(InProperty, InValueType, Address, OutValue);
	}

	EPropertyBagResult GetValueText(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, FText& OutValue)
	{
		return GetPropertyValue<FText, FTextProperty>(InProperty, InValueType, Address, OutValue);
	}

	EPropertyBagResult GetValueEnum(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, const UEnum* RequestedEnum, uint8& OutValue)
	{
		return GetPropertyValueAsEnum(InProperty, InValueType, Address, RequestedEnum, OutValue);
	}

	EPropertyBagResult GetValueStruct(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, const UScriptStruct* RequestedStruct, uint8* OutValue)
	{
		return GetPropertyValueAsStruct(InProperty, InValueType, Address, RequestedStruct, OutValue);
	}

	EPropertyBagResult GetValueObject(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, const UClass* RequestedClass, UObject*& OutValue)
	{
		return GetPropertyValueAsObject(InProperty, InValueType, Address, RequestedClass, OutValue);
	}

	EPropertyBagResult GetValueClass(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, const UClass* RequestedClass, UClass*& OutValue)
	{
		UObject* ReturnValue = nullptr;
		const EPropertyBagResult Result = GetPropertyValueAsObject(InProperty, InValueType, Address, nullptr, ReturnValue);
		if (Result != EPropertyBagResult::Success)
		{
			return Result;
		}
		UClass* Class = Cast<UClass>(ReturnValue);
		if (Class == nullptr && ReturnValue != nullptr)
		{
			return EPropertyBagResult::TypeMismatch;
		}
		if (CanCastTo(Class, RequestedClass) == false)
		{
			return EPropertyBagResult::TypeMismatch;
		}
		OutValue = Class;
		return Result;
	}

	EPropertyBagResult GetValueSoftPath(const FProperty* InProperty, EPropertyBagPropertyType InValueType, const void* Address, FSoftObjectPath& OutValue)
	{
		return GetPropertyValueAsSoftPath(InProperty, InValueType, Address, OutValue);
	}

	EPropertyBagResult GetVariableFromMismatchedValueType(const FProperty* InProperty, const FAnimNextParamType& InSrcType, const FAnimNextParamType& InDestType, const uint8* InAddress, uint8* OutResult)
	{
		check(InSrcType != InDestType);	// Function assumes that types are mismatched

		if (!InSrcType.IsValid() || !InDestType.IsValid())
		{
			return EPropertyBagResult::TypeMismatch;
		}

		switch (InDestType.GetValueType())
		{
		case EPropertyBagPropertyType::Bool:
			return GetValueBool(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<bool*>(OutResult));
		case EPropertyBagPropertyType::Byte:
			return GetValueByte(InProperty, InSrcType.GetValueType(), InAddress, *OutResult);
		case EPropertyBagPropertyType::Int32:
			return GetValueInt32(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<int32*>(OutResult));
		case EPropertyBagPropertyType::Int64:
			return GetValueInt64(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<int64*>(OutResult));
		case EPropertyBagPropertyType::Float:
			return GetValueFloat(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<float*>(OutResult));
		case EPropertyBagPropertyType::Double:
			return GetValueDouble(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<double*>(OutResult));
		case EPropertyBagPropertyType::Name:
			return GetValueName(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<FName*>(OutResult));
		case EPropertyBagPropertyType::String:
			return GetValueString(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<FString*>(OutResult));
		case EPropertyBagPropertyType::Text:
			return GetValueText(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<FText*>(OutResult));
		case EPropertyBagPropertyType::Enum:
			return GetValueEnum(InProperty, InSrcType.GetValueType(), InAddress, CastChecked<UEnum>(InDestType.GetValueTypeObject()), *OutResult);
		case EPropertyBagPropertyType::Struct:
			return GetValueStruct(InProperty, InSrcType.GetValueType(), InAddress, CastChecked<UScriptStruct>(InDestType.GetValueTypeObject()), OutResult);
		case EPropertyBagPropertyType::Object:
			return GetValueObject(InProperty, InSrcType.GetValueType(), InAddress, CastChecked<UClass>(InDestType.GetValueTypeObject()), *reinterpret_cast<UObject**>(OutResult));
		case EPropertyBagPropertyType::SoftObject:
			return GetValueSoftPath(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<FSoftObjectPath*>(OutResult));
		case EPropertyBagPropertyType::Class:
			return GetValueClass(InProperty, InSrcType.GetValueType(), InAddress, CastChecked<UClass>(InDestType.GetValueTypeObject()), *reinterpret_cast<UClass**>(OutResult));
		case EPropertyBagPropertyType::SoftClass:
			return GetValueSoftPath(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<FSoftObjectPath*>(OutResult));
		case EPropertyBagPropertyType::UInt32:
			return GetValueUInt32(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<uint32*>(OutResult));
		case EPropertyBagPropertyType::UInt64:
			return GetValueUInt64(InProperty, InSrcType.GetValueType(), InAddress, *reinterpret_cast<uint64*>(OutResult));
		default:
			return EPropertyBagResult::TypeMismatch;
		}
	}

	// Property describing a value of InType, from the property bag generated for that single-property layout.
	// UPropertyBag::GetOrCreateFromDescs finds an existing bag by layout hash, creating it on first use.
	static const FProperty* FindOrCreateProperty(const FAnimNextParamType& InType)
	{
		static const FName ValueName(TEXT("Value"));
		const UPropertyBag* Bag = UPropertyBag::GetOrCreateFromDescs({ FPropertyBagPropertyDesc(ValueName, InType.GetContainerType(), InType.GetValueType(), InType.GetValueTypeObject()) });
		const FPropertyBagPropertyDesc* Desc = Bag ? Bag->FindPropertyDescByName(ValueName) : nullptr;
		return Desc ? Desc->CachedProperty : nullptr;
	}

	EPropertyBagResult GetVariableFromMismatchedArrayType(const FProperty* InProperty, const FAnimNextParamType& InSrcType, const FAnimNextParamType& InDestType, const uint8* InAddress, uint8* OutResult, const FProperty* InDestProperty)
	{
		if(!InSrcType.IsValid() || !InDestType.IsValid())
		{
			return EPropertyBagResult::TypeMismatch;
		}

		const FArrayProperty* ArrayProperty = CastFieldChecked<FArrayProperty>(InProperty);
		const FProperty* ElementProperty = ArrayProperty->Inner;
		FAnimNextParamType SrcValueType(InSrcType.GetValueType(), FAnimNextParamType::EContainerType::None, InSrcType.GetValueTypeObject());
		FAnimNextParamType DestValueType(InDestType.GetValueType(), FAnimNextParamType::EContainerType::None, InDestType.GetValueTypeObject());
		check(SrcValueType != DestValueType);	// Function assumes that types are mismatched

		const TScriptArray<FHeapAllocator>* SrcArray = reinterpret_cast<const TScriptArray<FHeapAllocator>*>(InAddress);
		TScriptArray<FHeapAllocator>* DestArray = reinterpret_cast<TScriptArray<FHeapAllocator>*>(OutResult);

		const int32 NumElements = SrcArray->Num();
		const size_t SrcValueTypeSize = InSrcType.GetValueTypeSize();
		const size_t DestValueTypeSize = InDestType.GetValueTypeSize();

		// Resize dest array through FScriptArrayHelper wrapping the property so we correctly call ctors & dtors.
		// The caller's property is only used if it describes exactly InDestType: a different inner of the same size
		// would construct and destroy the elements as the wrong type.
		const FArrayProperty* DestArrayProperty = CastField<FArrayProperty>(InDestProperty);
		if (!DestArrayProperty || FAnimNextParamType::FromProperty(DestArrayProperty) != InDestType)
		{
			// Caller did not provide a matching destination property: build one from the type (slower, cached by the engine per type)
			DestArrayProperty = CastField<FArrayProperty>(FindOrCreateProperty(InDestType));
			if (DestArrayProperty == nullptr)
			{
				return EPropertyBagResult::TypeMismatch;
			}
		}
		FScriptArrayHelper DestHelper(DestArrayProperty, OutResult);
		DestHelper.Resize(NumElements);

		// Perform per-element conversion
		bool bSucceeded = true;
		const uint8* SrcElement = static_cast<const uint8*>(SrcArray->GetData());
		uint8* DestElement = static_cast<uint8*>(DestArray->GetData());
		for (int32 Index = 0; Index < NumElements; ++Index)
		{
			bSucceeded &= (GetVariableFromMismatchedValueType(ElementProperty, SrcValueType, DestValueType, SrcElement, DestElement) == EPropertyBagResult::Success);
			SrcElement += SrcValueTypeSize;
			DestElement += DestValueTypeSize;
		}

		return bSucceeded ? EPropertyBagResult::Success : EPropertyBagResult::TypeMismatch;
	}

	EPropertyBagResult GetVariableFromMismatchedType(const FProperty* InProperty, const FAnimNextParamType& InSrcType, const FAnimNextParamType& InDestType, const uint8* InAddress, uint8* OutResult, const FProperty* InDestProperty)
	{
		switch (InSrcType.GetContainerType())
		{
		case EPropertyBagContainerType::None:
			if (InDestType.GetContainerType() == EPropertyBagContainerType::None)
			{
				return GetVariableFromMismatchedValueType(InProperty, InSrcType, InDestType, InAddress, OutResult);
			}
			return EPropertyBagResult::TypeMismatch;
		case EPropertyBagContainerType::Array:
			if (InDestType.GetContainerType() == EPropertyBagContainerType::Array)
			{
				return GetVariableFromMismatchedArrayType(InProperty, InSrcType, InDestType, InAddress, OutResult, InDestProperty);
			}
			return EPropertyBagResult::TypeMismatch;
		default:
			return EPropertyBagResult::TypeMismatch;
		}
	}

	bool CopyPropertyValueCoerced(const FProperty* InSrcProperty, const void* InSrcAddress, const FProperty* InDestProperty, void* OutDestAddress)
	{
		// FProperty::SameType treats a bitfield bool like a native one, but the copy assumes both sides share one bit layout
		const FBoolProperty* SrcBool = CastField<FBoolProperty>(InSrcProperty);
		const FBoolProperty* DestBool = CastField<FBoolProperty>(InDestProperty);
		const bool bHasBitfieldBool = (SrcBool && !SrcBool->IsNativeBool()) || (DestBool && !DestBool->IsNativeBool());

		// Do default property copy. Neither side is a bitfield bool & the types match. 
		if (!bHasBitfieldBool && InSrcProperty->SameType(InDestProperty))
		{
			InDestProperty->CopyCompleteValue(OutDestAddress, InSrcAddress);
			return true;
		}

		// Conversion needed.
		{
			// Types a variable can hold convert through the variable path: numbers, bool, enums (as source), arrays, and struct / object upcasts
			const FAnimNextParamType SrcType = FAnimNextParamType::FromProperty(InSrcProperty);
			const FAnimNextParamType DestType = FAnimNextParamType::FromProperty(InDestProperty);
			if (!bHasBitfieldBool && SrcType.IsValid() && DestType.IsValid() && SrcType != DestType)
			{
				return GetVariableFromMismatchedType(InSrcProperty, SrcType, DestType, static_cast<const uint8*>(InSrcAddress),
					static_cast<uint8*>(OutDestAddress), InDestProperty) == EPropertyBagResult::Success;
			}

			// As in the variable path, an enum destination only takes its own enum.
			if (DestType.GetValueType() == EPropertyBagPropertyType::Enum && SrcType != DestType)
			{
				return false;
			}

			// Floating point destinations read the source as double
			const FNumericProperty* DestNumeric = CastField<FNumericProperty>(InDestProperty);
			if (DestNumeric && DestNumeric->IsFloatingPoint())
			{
				const TValueOrError<double, void> Value = UE::StructUtils::GetPropertyValueAsDouble(InSrcProperty, InSrcAddress);
				return Value.HasValue() && UE::StructUtils::SetPropertyValueFromDouble(InDestProperty, OutDestAddress, Value.GetValue());
			}

			// Everything else reads it as int64 (including bitfield bools). Floating points truncate toward zero like BPs
			const TValueOrError<int64, void> Value = UE::StructUtils::GetPropertyValueAsInt64(InSrcProperty, InSrcAddress);
			return Value.HasValue() && UE::StructUtils::SetPropertyValueFromInt64(InDestProperty, OutDestAddress, Value.GetValue());
		}
	}
}

FUAFInstanceVariableContainer::FUAFInstanceVariableContainer(const FUAFAssetInstance& InHostInstance, const UScriptStruct* InStruct, const TSharedPtr<const UE::UAF::FVariableOverridesCollection>& InOverrides, int32 InOverridesIndex)
	: HostInstance(&InHostInstance)
{
	AssetOrStructData.Set<FStructType>(InStruct);
	StructDataCache = UE::UAF::FStructDataCache::GetStructInfo(InStruct);
	NumVariables = StructDataCache->GetProperties().Num();
	VariablesContainer.Set<FInstancedStruct>(FInstancedStruct());
	VariablesContainer.Get<FInstancedStruct>().InitializeAs(InStruct);

	Overrides = InOverrides;
	OverridesIndex = InOverridesIndex;
	ResolveOverrides();
}

FUAFInstanceVariableContainer::FUAFInstanceVariableContainer(const FUAFAssetInstance& InHostInstance, const UUAFRigVMAsset* InAsset, const TSharedPtr<const UE::UAF::FVariableOverridesCollection>& InOverrides, int32 InOverridesIndex)
	: HostInstance(&InHostInstance)
{
	AssetOrStructData.Set<FAssetType>(InAsset);
	NumVariables = InAsset->GetInternalVariableDefaults().GetNumPropertiesInBag();
	VariablesContainer.Set<FInstancedPropertyBag>(InAsset->GetInternalVariableDefaults());

	Overrides = InOverrides;
	OverridesIndex = InOverridesIndex;
	ResolveOverrides();
}

FUAFInstanceVariableContainer::FUAFInstanceVariableContainer(const FUAFAssetInstance& InHostInstance, const IRigVMRuntimeAssetInterface* InAsset, const TSharedPtr<const UE::UAF::FVariableOverridesCollection>& InOverrides, int32 InOverridesIndex)
	: HostInstance(&InHostInstance)
{
	TArray<FRigVMExternalVariable> ExternalVariables = const_cast<IRigVMRuntimeAssetInterface*>(InAsset)->GetExternalVariables();
	FInstancedPropertyBag DefaultProperties;
	
	for (const FRigVMExternalVariable& Variable : ExternalVariables)
	{
		// Add to schema
		DefaultProperties.AddProperty(Variable.GetName(), Variable.GetProperty());

		// Copy in the default value
		DefaultProperties.SetValue(Variable.GetName(), Variable.GetProperty(), InAsset->GetVariablesMemory());
	}
	
	NumVariables = DefaultProperties.GetNumPropertiesInBag();

	// Copy the variables into the container
	VariablesContainer.Set<FInstancedPropertyBag>(MoveTemp(DefaultProperties));

	const UObject* InterfaceObject = Cast< const UObject>(InAsset);
	TScriptInterface<const IRigVMRuntimeAssetInterface> Interface = InterfaceObject;
	AssetOrStructData.Set<FRigVMAssetType>(Interface);

	Overrides = InOverrides;
	OverridesIndex = InOverridesIndex;
	ResolveOverrides();
	
}

FUAFInstanceVariableContainer::FUAFInstanceVariableContainer(const FUAFAssetInstance& InHostInstance, const UObject* InAsset, const TSharedPtr<const UE::UAF::FVariableOverridesCollection>& InOverrides, int32 InOverridesIndex)
	: HostInstance(&InHostInstance)
{
	// @TODO: Possibly remove the above ctors, just move the body into here.
	if (const UUAFRigVMAsset* AsAsset = Cast<const UUAFRigVMAsset>(InAsset))
	{
		AssetOrStructData.Set<FAssetType>(AsAsset);
		NumVariables = AsAsset->GetInternalVariableDefaults().GetNumPropertiesInBag();
		VariablesContainer.Set<FInstancedPropertyBag>(AsAsset->GetInternalVariableDefaults());
	}
	else if (const UScriptStruct* AsStruct = Cast<const UScriptStruct>(InAsset))
	{
		AssetOrStructData.Set<FStructType>(AsStruct);
		StructDataCache = UE::UAF::FStructDataCache::GetStructInfo(AsStruct);
		NumVariables = StructDataCache->GetProperties().Num();
		VariablesContainer.Set<FInstancedStruct>(FInstancedStruct());
		VariablesContainer.Get<FInstancedStruct>().InitializeAs(AsStruct);
	}
	else if (const IRigVMRuntimeAssetInterface* AsRigVMAsset = Cast<const IRigVMRuntimeAssetInterface>(InAsset))
	{
		TArray<FRigVMExternalVariable> ExternalVariables = const_cast<IRigVMRuntimeAssetInterface*>(AsRigVMAsset)->GetExternalVariables();
		FInstancedPropertyBag DefaultProperties;
		for (const FRigVMExternalVariable& Variable : ExternalVariables)
		{
			DefaultProperties.AddProperty(Variable.GetName(), Variable.GetProperty());
			DefaultProperties.SetValue(Variable.GetName(), Variable.GetProperty(), AsRigVMAsset->GetVariablesMemory());
		}
		NumVariables = DefaultProperties.GetNumPropertiesInBag();
		VariablesContainer.Set<FInstancedPropertyBag>(MoveTemp(DefaultProperties));

		TScriptInterface<const IRigVMRuntimeAssetInterface> Interface = InAsset;
		AssetOrStructData.Set<FRigVMAssetType>(Interface);
	}
	else
	{
		// Null or unsupported source — leave fields default-constructed (NumVariables == 0).
		return;
	}

	Overrides = InOverrides;
	OverridesIndex = InOverridesIndex;
	ResolveOverrides();
}

EPropertyBagResult FUAFInstanceVariableContainer::GetVariable(int32 InVariableIndex, const FAnimNextParamType& InType, TArrayView<uint8> OutResult, const FProperty* InDestProperty) const
{
	using namespace UE::UAF;

	const bool bHasOverrides = ResolvedOverrides.Num() > 0;
	FAnimNextParamType FoundType;
	const uint8* Memory = nullptr;
	const FProperty* Property = nullptr;
	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			const FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			
			const UPropertyBag* PropertyBag = Variables.GetPropertyBagStruct();
			
			check(PropertyBag != nullptr);
			TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBag->GetPropertyDescs();
			const FPropertyBagPropertyDesc& Desc = Descs[InVariableIndex];
			FoundType = FAnimNextParamType::FromPropertyBagPropertyDesc(Desc);
			Property = Desc.CachedProperty;
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				Memory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Variables.GetValue().GetMemory());
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			const FStructDataCache::FPropertyInfo& PropertyInfo = StructDataCache->GetProperties()[InVariableIndex];
			FoundType = PropertyInfo.Type;
			Property = PropertyInfo.Property;
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				const FInstancedStruct& Variables = VariablesContainer.Get<FInstancedStruct>();
				Memory = Property->ContainerPtrToValuePtr<uint8>(Variables.GetMemory());
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}

	if (FoundType != InType)
	{
		return Private::GetVariableFromMismatchedType(Property, FoundType, InType, Memory, OutResult.GetData(), InDestProperty);
	}

	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
	{
		*reinterpret_cast<bool*>(OutResult.GetData()) = BoolProperty->GetPropertyValue(Memory);
	}
	else
	{
		Property->CopyCompleteValue(OutResult.GetData(), Memory);
	}

	return EPropertyBagResult::Success;
}

EPropertyBagResult FUAFInstanceVariableContainer::AccessVariable(int32 InVariableIndex, const FAnimNextParamType& InType, TArrayView<uint8>& OutResult)
{
	using namespace UE::UAF;

	const bool bHasOverrides = ResolvedOverrides.Num() > 0;
	FAnimNextParamType FoundType;
	uint8* Memory = nullptr;
	const FProperty* Property = nullptr;
	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			
			const UPropertyBag* PropertyBag = Variables.GetPropertyBagStruct();
			
			check(PropertyBag != nullptr);
			TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBag->GetPropertyDescs();
			const FPropertyBagPropertyDesc& Desc = Descs[InVariableIndex];
			FoundType = FAnimNextParamType::FromPropertyBagPropertyDesc(Desc);
			Property = Desc.CachedProperty;
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				Memory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Variables.GetMutableValue().GetMemory());
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			const FStructDataCache::FPropertyInfo& PropertyInfo = StructDataCache->GetProperties()[InVariableIndex];
			Property = PropertyInfo.Property;
			FoundType = PropertyInfo.Type;
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				FInstancedStruct& Variables = VariablesContainer.Get<FInstancedStruct>();
				Memory = PropertyInfo.Property->ContainerPtrToValuePtr<uint8>(Variables.GetMutableMemory());
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}

	if (FoundType != InType)
	{
		return EPropertyBagResult::TypeMismatch;
	}

	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
	{
		ensureMsgf(BoolProperty->IsNativeBool(), TEXT("Warning: Accessing non-native bool via AccessVariable will result in incorrect results"));
	}

	OutResult = TArrayView<uint8>(Memory, FoundType.GetSize());
	return EPropertyBagResult::Success;
}

void FUAFInstanceVariableContainer::AccessVariableUnchecked(int32 InVariableIndex, const FProperty*& OutProperty, TArrayView<uint8>& OutResult)
{
	using namespace UE::UAF;

	const bool bHasOverrides = ResolvedOverrides.Num() > 0;
	int32 Size = 0;
	uint8* Memory = nullptr;
	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			const UPropertyBag* PropertyBag = Variables.GetPropertyBagStruct();
			
			check(PropertyBag != nullptr);
			TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBag->GetPropertyDescs();
			const FPropertyBagPropertyDesc& Desc = Descs[InVariableIndex];
			OutProperty = Desc.CachedProperty;
			Size = Desc.CachedProperty->GetElementSize();
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				Memory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Variables.GetMutableValue().GetMemory());
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			const FStructDataCache::FPropertyInfo& PropertyInfo = StructDataCache->GetProperties()[InVariableIndex];
			OutProperty = PropertyInfo.Property;
			Size = PropertyInfo.Property->GetElementSize();
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				FInstancedStruct& Variables = VariablesContainer.Get<FInstancedStruct>();
				Memory = PropertyInfo.Property->ContainerPtrToValuePtr<uint8>(Variables.GetMutableMemory());
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}

	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(OutProperty))
	{
		ensureMsgf(BoolProperty->IsNativeBool(), TEXT("Warning: Accessing non-native bool via AccessVariable will result in incorrect results"));
	}

	OutResult = TArrayView<uint8>(Memory, Size);
}

FName FUAFInstanceVariableContainer::GetFName() const
{
	switch (AssetOrStructData.GetIndex())
	{
		case FAssetOrStructType::IndexOfType<FAssetType>():
			{
				return AssetOrStructData.Get<FAssetType>().GetFName();
			}
		case FAssetOrStructType::IndexOfType<FRigVMAssetType>():
			{
				return AssetOrStructData.Get<FRigVMAssetType>().GetObject()->GetFName();
			}
	case FAssetOrStructType::IndexOfType<FStructType>():
		{
			return AssetOrStructData.Get<FStructType>().GetFName();
		}
	default:
		checkNoEntry();
		break;
	}

	return NAME_None;
}

const UObject* FUAFInstanceVariableContainer::GetSourceObject() const
{
	switch (AssetOrStructData.GetIndex())
	{
	case FAssetOrStructType::IndexOfType<FAssetType>():
		return AssetOrStructData.Get<FAssetType>();
	case FAssetOrStructType::IndexOfType<FRigVMAssetType>():
		return AssetOrStructData.Get<FRigVMAssetType>().GetObject();
	case FAssetOrStructType::IndexOfType<FStructType>():
		return AssetOrStructData.Get<FStructType>();
	default:
		return nullptr;
	}
}

int32 FUAFInstanceVariableContainer::FindVariableIndex(FName InName) const
{
	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			const FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			if (const UPropertyBag* PropertyBag = Variables.GetPropertyBagStruct())
			{
				TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBag->GetPropertyDescs();
				for (int32 DescIndex = 0; DescIndex < Descs.Num(); ++DescIndex)
				{
					if (Descs[DescIndex].Name == InName)
					{
						return DescIndex;
					}
				}
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			TConstArrayView<UE::UAF::FStructDataCache::FPropertyInfo> Properties = StructDataCache->GetProperties();
			for (int32 PropertyIndex = 0; PropertyIndex < Properties.Num(); ++PropertyIndex)
			{
				if (Properties[PropertyIndex].Property->GetFName() == InName)
				{
					return PropertyIndex;
				}
			}
			break;
		}
	default:
		break;
	}
	return INDEX_NONE;
}

EPropertyBagResult FUAFInstanceVariableContainer::SetVariable(int32 InVariableIndex, const FAnimNextParamType& InType, TConstArrayView<uint8> InNewValue)
{
	// @TODO: Take an optional property describing InNewValue, so mismatched writes needn't look one up from InType. Typed callers
	// could pass one cached per type, and the untyped ones (notify, StateTree task, Blueprint) already hold one.
	using namespace UE::UAF;

	const bool bHasOverrides = ResolvedOverrides.Num() > 0;
	FAnimNextParamType FoundType;
	uint8* Memory = nullptr;
	const FProperty* Property = nullptr;
	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			const UPropertyBag* PropertyBag = Variables.GetPropertyBagStruct();
			
			check(PropertyBag != nullptr);
			TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBag->GetPropertyDescs();
			const FPropertyBagPropertyDesc& Desc = Descs[InVariableIndex];
			FoundType = FAnimNextParamType::FromPropertyBagPropertyDesc(Desc);
			Property = Desc.CachedProperty;
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				Memory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Variables.GetMutableValue().GetMemory());
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			const FStructDataCache::FPropertyInfo& PropertyInfo = StructDataCache->GetProperties()[InVariableIndex];
			FoundType = PropertyInfo.Type;
			Property = PropertyInfo.Property;
			if (bHasOverrides && ResolvedOverrides[InVariableIndex] != nullptr)
			{
				Memory = ResolvedOverrides[InVariableIndex];
			}
			else
			{
				FInstancedStruct& Variables = VariablesContainer.Get<FInstancedStruct>();
				Memory = Property->ContainerPtrToValuePtr<uint8>(Variables.GetMutableMemory());
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}
	
	if (FoundType != InType)
	{
		// InNewValue holds a value of InType and Memory holds the variable, so convert from the former into the latter
		const FProperty* NewValueProperty = Private::FindOrCreateProperty(InType);
		return NewValueProperty && Private::CopyPropertyValueCoerced(NewValueProperty, InNewValue.GetData(), Property, Memory)
			? EPropertyBagResult::Success : EPropertyBagResult::TypeMismatch;
	}

	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
	{
		BoolProperty->SetPropertyValue(Memory, *reinterpret_cast<const bool*>(InNewValue.GetData()));
	}
	else
	{
		Property->CopyCompleteValue(Memory, InNewValue.GetData());
	}
	return EPropertyBagResult::Success;
}

void FUAFInstanceVariableContainer::GetAllVariablesOfType(const FAnimNextParamType& InType, TArray<FAnimNextVariableReference>& OutVariables) const
{
	using namespace UE::UAF;

	if (NumVariables == 0)
	{
		return;
	}

	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			const FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			const UPropertyBag* PropertyBag = Variables.GetPropertyBagStruct();;
			const UObject* OwnerObject = nullptr;

			if (AssetOrStructData.IsType<FAssetType>())
			{
				const FAssetType& Asset = AssetOrStructData.Get<FAssetType>();
				OwnerObject = Asset;
			}
			else if(AssetOrStructData.IsType<FRigVMAssetType>())
			{
				FRigVMAssetType AssetInterface = AssetOrStructData.Get<FRigVMAssetType>();
				check(AssetInterface.GetObject());
				OwnerObject = AssetInterface.GetObject();
			}
			
			check(PropertyBag != nullptr);
			for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyDescs())
			{
				if (Desc.ValueType == InType.GetValueType() &&
					Desc.ContainerTypes.GetFirstContainerType() == InType.GetContainerType() &&
					Desc.ValueTypeObject == InType.GetValueTypeObject())
				{
					OutVariables.Add(FAnimNextVariableReference::FromName(Desc.Name, OwnerObject));
				}
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			const UScriptStruct* Struct = AssetOrStructData.Get<FStructType>();
			for (const FStructDataCache::FPropertyInfo& PropertyInfo : StructDataCache->GetProperties())
			{
				if (PropertyInfo.Type == InType)
				{
					OutVariables.Add(FAnimNextVariableReference::FromName(PropertyInfo.Property->GetFName(), Struct));
				}
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}
}

bool FUAFInstanceVariableContainer::ForEachVariable(TFunctionRef<bool(FName, const FAnimNextParamType&, int32)> InFunction, int32& InOutVariableIndex) const
{
	using namespace UE::UAF;
	
	if (NumVariables == 0)
	{
		return true;
	}

	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			const UPropertyBag* PropertyBag = VariablesContainer.Get<FInstancedPropertyBag>().GetPropertyBagStruct();

			check(PropertyBag != nullptr);
			for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyDescs())
			{
				if (!InFunction(Desc.Name, FAnimNextParamType::FromPropertyBagPropertyDesc(Desc), InOutVariableIndex))
				{
					return false;
				}
				InOutVariableIndex++;
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			for (const FStructDataCache::FPropertyInfo& PropertyInfo : StructDataCache->GetProperties())
			{
				if (!InFunction(PropertyInfo.Property->GetFName(), PropertyInfo.Type, InOutVariableIndex))
				{
					return false;
				}
				InOutVariableIndex++;
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}

	return true;
}

FAnimNextParamType FUAFInstanceVariableContainer::GetVariableType(int32 InVariableIndex) const
{
	using namespace UE::UAF;

	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			const FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			const UPropertyBag* PropertyBag = Variables.GetPropertyBagStruct();
			
			check(PropertyBag != nullptr);
			TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBag->GetPropertyDescs();
			return FAnimNextParamType::FromPropertyBagPropertyDesc(Descs[InVariableIndex]);
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			const FStructDataCache::FPropertyInfo& PropertyInfo = StructDataCache->GetProperties()[InVariableIndex];
			return PropertyInfo.Type;
		}
	default:
		checkNoEntry();
		break;
	}

	return FAnimNextParamType();
}

void FUAFInstanceVariableContainer::ResolveOverrides()
{
	using namespace UE::UAF;

	TSharedPtr<const FVariableOverridesCollection> PinnedOverrides = Overrides.Pin();
	if (!PinnedOverrides.IsValid())
	{
		ResolvedOverrides.Reset();
		return;
	}

	check(PinnedOverrides->Collection.IsValidIndex(OverridesIndex));
	

	ResolvedOverrides.SetNumZeroed(NumVariables, EAllowShrinking::No);

	switch (AssetOrStructData.GetIndex())
	{
	case FAssetOrStructType::IndexOfType<FAssetType>():
		{
			const UUAFRigVMAsset* Asset = AssetOrStructData.Get<FAssetType>();
			const FInstancedPropertyBag& PropertyBag = Asset->GetInternalVariableDefaults();
			checkf(Asset == PinnedOverrides->Collection[OverridesIndex].AssetOrStructData.Get<FAssetType>(), TEXT("Variable overrides asset does not match"));
			TConstArrayView<FVariableOverrides::FOverride> OverridesView = PinnedOverrides->Collection[OverridesIndex].Overrides;
			const int32 NumOverrides = OverridesView.Num();
			for (int32 OverrideIndex = 0; OverrideIndex < NumOverrides; ++OverrideIndex)
			{
				const FVariableOverrides::FOverride& Override = OverridesView[OverrideIndex];
				const FPropertyBagPropertyDesc* Desc = PropertyBag.FindPropertyDescByName(Override.Name);
				if (Desc == nullptr)
				{
					ensureMsgf(false, TEXT("Variable not found"));
					continue;
				}
				if (Override.Type != FAnimNextParamType::FromPropertyBagPropertyDesc(*Desc))
				{
					ensureMsgf(false, TEXT("Variable type does not match"));
					continue;
				}
				int32 VariableIndex = Desc - PropertyBag.GetPropertyBagStruct()->GetPropertyDescs().GetData();
				ResolvedOverrides[VariableIndex] = Override.Memory;
			}
			break;
		}
	case FAssetOrStructType::IndexOfType<FStructType>():
		{
			const UScriptStruct* Struct = AssetOrStructData.Get<FStructType>();
			check(StructDataCache.IsValid());
			checkf(Struct == PinnedOverrides->Collection[OverridesIndex].AssetOrStructData.Get<FVariableOverrides::FStructType>(), TEXT("Variable overrides struct does not match"));
			TConstArrayView<FVariableOverrides::FOverride> OverridesView = PinnedOverrides->Collection[OverridesIndex].Overrides;
			const int32 NumOverrides = OverridesView.Num();
			for (int32 OverrideIndex = 0; OverrideIndex < NumOverrides; ++OverrideIndex)
			{
				const FVariableOverrides::FOverride& Override = OverridesView[OverrideIndex];
				int32 PropertyIndex = StructDataCache->GetProperties().IndexOfByPredicate([&Override](const FStructDataCache::FPropertyInfo& InPropertyInfo)
				{
					return Override.Name == InPropertyInfo.Property->GetFName();
				});
				if (PropertyIndex == INDEX_NONE)
				{
					ensureMsgf(false, TEXT("Variable not found"));
					continue;	
				}

				const FStructDataCache::FPropertyInfo& PropertyInfo = StructDataCache->GetProperties()[PropertyIndex];
				check(PropertyInfo.Property != nullptr);

				if (Override.Type != PropertyInfo.Type)
				{
					ensureMsgf(false, TEXT("Variable type does not match"));
					continue;
				}
				ResolvedOverrides[PropertyIndex] = Override.Memory;
			}
			break;
		}
		case FAssetOrStructType::IndexOfType<FRigVMAssetType>():
		{
			const IRigVMRuntimeAssetInterface* RigVMAsset = AssetOrStructData.Get<FRigVMAssetType>().GetInterface();
			checkf(RigVMAsset == PinnedOverrides->Collection[OverridesIndex].AssetOrStructData.Get<FVariableOverrides::FRigVMAssetType>().GetInterface(), TEXT("Variable overrides RigVMRuntimeAsset does not match"));
			TConstArrayView<FVariableOverrides::FOverride> OverridesView = PinnedOverrides->Collection[OverridesIndex].Overrides;
			const int32 NumOverrides = OverridesView.Num();
			TArray<FRigVMExternalVariable> ExternalVariables = const_cast<IRigVMRuntimeAssetInterface*>(RigVMAsset)->GetExternalVariables();
			for (int32 OverrideIndex = 0; OverrideIndex < NumOverrides; ++OverrideIndex)
			{
				const FVariableOverrides::FOverride& Override = OverridesView[OverrideIndex];
				int32 VariableIndex = ExternalVariables.IndexOfByPredicate([&Override](const FRigVMExternalVariable& InVariable)
					{
						return InVariable.GetName() == Override.Name;
					});

				if (VariableIndex == INDEX_NONE)
				{
					ensureMsgf(false, TEXT("Variable not found"));
					continue;
				}
				
				const FProperty* Property = ExternalVariables[VariableIndex].GetProperty();
				if (Property == nullptr)
				{
					ensureMsgf(false, TEXT("Property not found"));
					continue;
				}
				
				FPropertyBagPropertyDesc Desc(Override.Name, Property);
				if (Override.Type != FAnimNextParamType::FromPropertyBagPropertyDesc(Desc))
				{
					ensureMsgf(false, TEXT("Variable type does not match"));
					continue;
				}
				ResolvedOverrides[VariableIndex] = Override.Memory;
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}
}

#if WITH_EDITOR
void FUAFInstanceVariableContainer::Migrate()
{
	using namespace UE::UAF;

	switch (AssetOrStructData.GetIndex())
	{
	case FAssetOrStructType::IndexOfType<FAssetType>():
		{
			FInstancedPropertyBag& PropertyBag = VariablesContainer.Get<FInstancedPropertyBag>();
			PropertyBag.MigrateToNewBagInstance(AssetOrStructData.Get<FAssetType>()->GetInternalVariableDefaults());
			NumVariables = PropertyBag.GetNumPropertiesInBag();
			break;
		}
	case FAssetOrStructType::IndexOfType<FStructType>():
		{
			const UScriptStruct* CurrentStruct = AssetOrStructData.Get<FStructType>();
			if (!CurrentStruct || !CurrentStruct->IsA<UUserDefinedStruct>())
			{
				break;
			}

			// Reset to defaults — user-set values are dropped on UDS recompile.
			FInstancedStruct& InstancedStruct = VariablesContainer.Get<FInstancedStruct>();
			InstancedStruct.InitializeAs(CurrentStruct);

			StructDataCache = UE::UAF::FStructDataCache::GetStructInfo(CurrentStruct);
			NumVariables = StructDataCache->GetProperties().Num();
			break;
		}
	case FAssetOrStructType::IndexOfType<FRigVMAssetType>():
		{
			FInstancedPropertyBag& PropertyBag = VariablesContainer.Get<FInstancedPropertyBag>();

			const FRigVMAssetType& RigVMAsset = AssetOrStructData.Get<FRigVMAssetType>();
			const IRigVMRuntimeAssetInterface* Asset = RigVMAsset.GetInterface();
			TArray<FRigVMExternalVariable> ExternalVariables = const_cast<IRigVMRuntimeAssetInterface*>(Asset)->GetExternalVariables();

			// Migrate via GUID — renames carry values, incompatible types reset, new vars keep defaults.
			FInstancedPropertyBag NewBag;
			for (const FRigVMExternalVariable& Variable : ExternalVariables)
			{
				NewBag.AddProperty(Variable.GetName(), Variable.GetProperty());
				NewBag.SetValue(Variable.GetName(), Variable.GetProperty(), Asset->GetVariablesMemory());
			}

			PropertyBag.MigrateToNewBagInstance(NewBag);
			NumVariables = PropertyBag.GetNumPropertiesInBag();
			break;
		}
	default:
		checkNoEntry();
		break;
	}

	ResolveOverrides();
}
#endif

void FUAFInstanceVariableContainer::GetRigVMMemoryForVariables(TConstArrayView<FRigVMExternalVariableDef> InVariableDefs, TArray<FRigVMExternalVariableRuntimeData>& OutRuntimeData)
{
	using namespace UE::UAF;
	
	if (NumVariables == 0)
	{
		return;
	}

	const bool bHasOverrides = ResolvedOverrides.Num() > 0;

	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			FInstancedPropertyBag& Variables = VariablesContainer.Get<FInstancedPropertyBag>();
			uint8* BasePtr = Variables.GetMutableValue().GetMemory();
			TConstArrayView<FPropertyBagPropertyDesc> Descs = Variables.GetPropertyBagStruct()->GetPropertyDescs();
			check(InVariableDefs.Num() == Descs.Num());
			for (int32 VariableIndex = 0; VariableIndex < Descs.Num(); ++VariableIndex)
			{
				if (bHasOverrides && ResolvedOverrides[VariableIndex] != nullptr)
				{
					OutRuntimeData.Emplace(ResolvedOverrides[VariableIndex]);
				}
				else
				{
					const FPropertyBagPropertyDesc& Desc = Descs[VariableIndex];
					const FRigVMExternalVariableDef& Def = InVariableDefs[VariableIndex];

					// Verify the container slot matches the VM's external def by name and type. A skew
					// otherwise binds the wrong variable's memory or crashes in VM init. In the editor
					// a skew is transient: assets bind before their in-session compiles run, then
					// rebind once compiled. A cooked build bakes the layouts together, so a skew is
					// corrupt data.
					const bool bSlotMatches = Desc.CachedProperty->GetClass() == Def.GetProperty()->GetClass() && Desc.Name == Def.GetName();
#if !WITH_EDITOR
					ensure(bSlotMatches);
#endif
					if (!bSlotMatches)
					{
						UE_LOGF(LogRigVM, Warning, "FUAFInstanceVariableContainer::GetRigVMMemoryForVariables: external def '%ls' does not match container variable '%ls' at index %d (name/type skew) - aborting external binding.", *Def.GetName().ToString(), *Desc.Name.ToString(), VariableIndex);
						OutRuntimeData.Empty();
						return;
					}
					OutRuntimeData.Emplace(Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(BasePtr));
				}
			}
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			FInstancedStruct& Variables = VariablesContainer.Get<FInstancedStruct>();
			uint8* BasePtr = Variables.GetMutableMemory();
			TConstArrayView<FStructDataCache::FPropertyInfo> Properties = StructDataCache->GetProperties();
			check(InVariableDefs.Num() == Properties.Num());
			for (int32 VariableIndex = 0; VariableIndex < Properties.Num(); ++VariableIndex)
			{
				if (bHasOverrides && ResolvedOverrides[VariableIndex] != nullptr)
				{
					OutRuntimeData.Emplace(ResolvedOverrides[VariableIndex]);
				}
				else
				{
					const FStructDataCache::FPropertyInfo& Property = Properties[VariableIndex];
					const FRigVMExternalVariableDef& Def = InVariableDefs[VariableIndex];
					const bool bSlotMatches = Property.Property->GetClass() == Def.GetProperty()->GetClass() && Property.Property->GetFName() == Def.GetName();
#if !WITH_EDITOR
					ensure(bSlotMatches);
#endif
					if (!bSlotMatches)
					{
						UE_LOGF(LogRigVM, Warning, "FUAFInstanceVariableContainer::GetRigVMMemoryForVariables: external def '%ls' does not match container struct property '%ls' at index %d (name/type skew) - aborting external binding.", *Def.GetName().ToString(), *Property.Property->GetFName().ToString(), VariableIndex);
						OutRuntimeData.Empty();
						return;
					}
					OutRuntimeData.Emplace(Property.Property->ContainerPtrToValuePtr<uint8>(BasePtr));
				}
			}
			break;
		}
	default:
		checkNoEntry();
		break;
	}
}

void FUAFInstanceVariableContainer::AddStructReferencedObjects(FReferenceCollector& Collector)
{
	switch (AssetOrStructData.GetIndex())
	{
	case FAssetOrStructType::IndexOfType<FAssetType>():
		{
			Collector.AddReferencedObject(AssetOrStructData.Get<FAssetType>());
			break;
		}
	case FAssetOrStructType::IndexOfType<FStructType>():
		{
			Collector.AddReferencedObject(AssetOrStructData.Get<FStructType>());
			break;
		}
	case FAssetOrStructType::IndexOfType<FRigVMAssetType>():
		{
			Collector.AddReferencedObject(AssetOrStructData.Get<FRigVMAssetType>().GetObjectRef());
			break;
		}
	default:
		checkNoEntry();	
	}

	switch (VariablesContainer.GetIndex())
	{
	case FVariablesContainerType::IndexOfType<FInstancedPropertyBag>():
		{
			FInstancedPropertyBag& InstancedPropertyBag = VariablesContainer.Get<FInstancedPropertyBag>();
			Collector.AddPropertyReferencesWithStructARO(FInstancedPropertyBag::StaticStruct(), &InstancedPropertyBag);
			break;
		}
	case FVariablesContainerType::IndexOfType<FInstancedStruct>():
		{
			FInstancedStruct& InstancedStruct = VariablesContainer.Get<FInstancedStruct>();
			Collector.AddPropertyReferencesWithStructARO(FInstancedStruct::StaticStruct(), &InstancedStruct);
			break;
		}
	default:
		checkNoEntry();
		break;
	}
}
