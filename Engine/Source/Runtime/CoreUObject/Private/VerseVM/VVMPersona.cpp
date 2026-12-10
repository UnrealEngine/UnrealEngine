// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMPersona.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "VerseVM/Inline/VVMArrayBaseInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMClassInline.h"
#include "VerseVM/Inline/VVMEnumerationInline.h"
#include "VerseVM/Inline/VVMIntInline.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMEnumeration.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMFloatType.h"
#include "VerseVM/VVMIntType.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMMap.h"
#include "VerseVM/VVMNativeConverter.h"
#include "VerseVM/VVMTupleType.h"
#include "VerseVM/VVMType.h"

namespace Verse
{
	VValue Persona::EmptyValue(FRunningContext Context, VType& Type, FFromJsonCallback Callback)
	{
		// Zero, or the bound of the int range closest to it
		if (VIntType* IntType = Type.DynamicCast<VIntType>())
		{
			const VInt Zero(0);
			if (IntType->GetMin() && VInt::Gt(Context, IntType->GetMin(), Zero))
			{
				return IntType->GetMin();
			}
			if (IntType->GetMax() && VInt::Lt(Context, IntType->GetMax(), Zero))
			{
				return IntType->GetMax();
			}
			return Zero;
		}
		// Zero, or the bound of the float range closest to it
		if (VFloatType* FloatType = Type.DynamicCast<VFloatType>())
		{
			if (0.0 < FloatType->GetMin().AsDouble())
			{
				return FloatType->GetMin();
			}
			if (FloatType->GetMax().AsDouble() < 0.0)
			{
				return FloatType->GetMax();
			}
			return VFloat(0.0);
		}
		// false, which is also how an unset option is stored
		if (Type.IsA<VLogicType>() || Type.IsA<VOptionType>())
		{
			return GlobalFalse();
		}
		// The zero character
		if (Type.IsA<VChar8Type>())
		{
			return VValue::Char(0);
		}
		// The first enumerator, or fails if the enum has none
		if (VEnumeration* Enumeration = Type.DynamicCast<VEnumeration>())
		{
			// Only the sentinel the VM appends after the real enumerators
			if (Enumeration->NumEnumerators <= 1)
			{
				return VValue();
			}
			return Enumeration->GetEnumeratorChecked(0);
		}
		// An empty array, which also covers strings
		if (Type.IsA<VArrayType>())
		{
			return VArray::New(Context);
		}
		// An empty map
		if (Type.IsA<VMapType>())
		{
			return VMapBase::New<VMap>(Context);
		}
		// A tuple with the closest to empty value of each element
		if (VTupleType* TupleType = Type.DynamicCast<VTupleType>())
		{
			TArrayView<TWriteBarrier<VValue>> Elements = TupleType->GetElements();
			VArray& Result = VArray::New(Context, Elements.Num(), EArrayType::VValue);
			for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
			{
				VType* ElementType = Elements[ElementIndex].Get().Follow().DynamicCast<VType>();
				if (!ElementType)
				{
					return VValue();
				}
				VValue ElementValue = EmptyValue(Context, *ElementType, Callback);
				if (!ElementValue)
				{
					return VValue();
				}
				Result.SetValue(Context, ElementIndex, ElementValue);
			}
			return Result;
		}
		// A struct or an object of a class
		if (VClass* Class = Type.DynamicCast<VClass>())
		{
			// For a nested struct, parses an empty object so each of its fields gets its default or the value closest to empty
			if (Class->IsStruct())
			{
				return Class->FromJSON(Context, FJsonValueObject(MakeShared<FJsonObject>()), EValueJSONFormat::Persona, Callback);
			}
			else
			{
				// For an object, uses the one the callback makes for an empty string, as if the response had sent ""
				VValue Object = Callback(Context, FJsonValueString(FString()), Type);
				return Object && Class->Subsumes(Context, Object) ? Object : VValue();
			}
		}
		return VValue();
	}

	bool Persona::FallsBackPerField(const FNativeType& Type)
	{
		if (Type.IsNullUnsafeDoNotUse())
		{
			return false;
		}

		// Mirrors the IsStruct check that enables field fallback in VClass::FromJSONImpl
		bool bIsStruct = false;
		AutoRTFM::Open([&Type, &bIsStruct] {
			VClass* Class = FNativeConverter::ToVValue(FAllocationContextPromise{}, Type).DynamicCast<VClass>();
			bIsStruct = Class != nullptr && Class->IsStruct();
		});
		return bIsStruct;
	}
} // namespace Verse

#endif // WITH_VERSE_VM
