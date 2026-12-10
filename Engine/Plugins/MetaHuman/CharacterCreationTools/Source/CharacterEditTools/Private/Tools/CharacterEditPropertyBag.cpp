// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CharacterEditPropertyBag.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/Optional.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

namespace UE::CharacterEditTools::PropertyBag::Private
{
	/** A number authored as metadata on a value. Metadata is editor-only, so it is unset outside the editor. */
	TOptional<double> GetMetaDataNumber(const FPropertyBagPropertyDesc& InDesc, const FName InKey)
	{
#if WITH_EDITOR
		if (InDesc.HasMetaData(InKey))
		{
			return FCString::Atod(*InDesc.GetMetaData(InKey));
		}
#endif
		return TOptional<double>();
	}

	/** Whether a number is within the ClampMin and ClampMax authored for a value. */
	bool IsWithinClamp(const FPropertyBagPropertyDesc& InDesc, const double InValue)
	{
		const TOptional<double> Min = GetMetaDataNumber(InDesc, FName("ClampMin"));
		const TOptional<double> Max = GetMetaDataNumber(InDesc, FName("ClampMax"));
		// A float holds the nearest float to a decimal bound such as 0.1, which as a double lies just outside it, so
		// both sides are compared as the value is stored.
		const bool bIsSinglePrecision = InDesc.ContainerTypes.IsEmpty() && InDesc.ValueType == EPropertyBagPropertyType::Float;
		auto AsStored = [bIsSinglePrecision](const double InNumber)
		{
			return bIsSinglePrecision ? static_cast<double>(static_cast<float>(InNumber)) : InNumber;
		};
		const double Value = AsStored(InValue);
		return (!Min.IsSet() || Value >= AsStored(Min.GetValue())) && (!Max.IsSet() || Value <= AsStored(Max.GetValue()));
	}

	/** A plain number's value, for range checks; unset for any other value. */
	TOptional<double> GetNumericValue(const FPropertyBagPropertyDesc& InDesc, const void* InValue)
	{
		const FNumericProperty* NumericProperty = CastField<FNumericProperty>(InDesc.CachedProperty);
		if (!NumericProperty || NumericProperty->IsEnum() || !InDesc.ContainerTypes.IsEmpty())
		{
			return TOptional<double>();
		}
		if (NumericProperty->IsFloatingPoint())
		{
			return NumericProperty->GetFloatingPointPropertyValue(InValue);
		}
		return NumericProperty->IsA<FUInt64Property>()
			? static_cast<double>(NumericProperty->GetUnsignedIntPropertyValue(InValue))
			: static_cast<double>(NumericProperty->GetSignedIntPropertyValue(InValue));
	}
}

namespace UE::CharacterEditTools::PropertyBag
{
	TValueOrError<void, FString> MergeChangedValues(
		const FInstancedPropertyBag& InValues,
		const FInstancedPropertyBag& InBaseline,
		FInstancedPropertyBag& InOutTarget)
	{
		using namespace Private;

		const UPropertyBag* SourceStruct = InValues.GetPropertyBagStruct();
		if (!SourceStruct)
		{
			return MakeError(FString(TEXT("pass a property bag that holds the values to set.")));
		}

		for (const FPropertyBagPropertyDesc& SourceDesc : SourceStruct->GetPropertyDescs())
		{
			const FString Name = SourceDesc.Name.ToString();
			const FPropertyBagPropertyDesc* TargetDesc = InOutTarget.FindPropertyDescByName(SourceDesc.Name);
			const FPropertyBagPropertyDesc* BaselineDesc = InBaseline.FindPropertyDescByName(SourceDesc.Name);
			if (!TargetDesc || !BaselineDesc)
			{
				return MakeError(FString::Printf(TEXT("there is no value named '%s'; get_property_descs() on the current values lists them."), *Name));
			}

			if (!TargetDesc->CompatibleType(SourceDesc))
			{
				return MakeError(FString::Printf(TEXT("'%s' must be a %s value."),
					*Name, *StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(static_cast<int64>(TargetDesc->ValueType))));
			}

			// CompatibleType checks the class of an Object reference only; a soft or class reference must match too.
			const bool bIsClassedReference = TargetDesc->ValueType == EPropertyBagPropertyType::SoftObject
				|| TargetDesc->ValueType == EPropertyBagPropertyType::Class
				|| TargetDesc->ValueType == EPropertyBagPropertyType::SoftClass;
			const UClass* TargetClass = Cast<UClass>(TargetDesc->ValueTypeObject);
			const UClass* SourceClass = Cast<UClass>(SourceDesc.ValueTypeObject);
			if (bIsClassedReference && TargetClass && (!SourceClass || !SourceClass->IsChildOf(TargetClass)))
			{
				return MakeError(FString::Printf(TEXT("'%s' must reference a %s."), *Name, *TargetClass->GetName()));
			}

			const void* SourceValue = SourceDesc.CachedProperty->ContainerPtrToValuePtr<void>(InValues.GetValue().GetMemory());
			const void* BaselineValue = BaselineDesc->CachedProperty->ContainerPtrToValuePtr<void>(InBaseline.GetValue().GetMemory());
			if (TargetDesc->CachedProperty->Identical(BaselineValue, SourceValue))
			{
				continue;
			}

			const TOptional<double> Number = GetNumericValue(SourceDesc, SourceValue);
			if (Number.IsSet() && !FMath::IsFinite(Number.GetValue()))
			{
				return MakeError(FString::Printf(TEXT("'%s' must be a finite number."), *Name));
			}

			if (Number.IsSet() && !IsWithinClamp(*TargetDesc, Number.GetValue()))
			{
				return MakeError(FString::Printf(
					TEXT("%g is outside the range of '%s'; get_property_metadata('%s', 'ClampMin') and 'ClampMax' on the current values give it."),
					Number.GetValue(), *Name, *Name));
			}

			void* TargetValue = TargetDesc->CachedProperty->ContainerPtrToValuePtr<void>(InOutTarget.GetMutableValue().GetMemory());
			TargetDesc->CachedProperty->CopyCompleteValue(TargetValue, SourceValue);
		}

		return MakeValue();
	}
}
