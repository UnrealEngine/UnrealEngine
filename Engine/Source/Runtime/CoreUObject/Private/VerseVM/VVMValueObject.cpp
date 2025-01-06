// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMValueObject.h"
#include "Templates/TypeHash.h"
#include "VerseVM/Inline/VVMArrayBaseInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMObjectInline.h"
#include "VerseVM/Inline/VVMShapeInline.h"
#include "VerseVM/Inline/VVMValueObjectInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMValue.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VValueObject);

template <typename TVisitor>
void VValueObject::VisitReferencesImpl(TVisitor& Visitor)
{
	const VEmergentType* EmergentType = GetEmergentType();
	Visitor.Visit(GetFieldData(*EmergentType->CppClassInfo), EmergentType->Shape->NumIndexedFields, TEXT("IndexedFields"));
}

ECompares VValueObject::EqualImpl(FAllocationContext Context, VCell* Other, const TFunction<void(VValue, VValue)>& HandlePlaceholder)
{
	if (!IsStruct())
	{
		return (this == Other) ? ECompares::Eq : ECompares::Neq;
	}

	if (!Other->IsA<VObject>())
	{
		return ECompares::Neq;
	}

	VEmergentType* EmergentType = GetEmergentType();
	const VEmergentType* OtherEmergentType = Other->GetEmergentType();

	if (EmergentType->Type != OtherEmergentType->Type)
	{
		return ECompares::Neq;
	}

	if (EmergentType->Shape->Fields.Num() != OtherEmergentType->Shape->Fields.Num())
	{
		return ECompares::Neq;
	}

	// TODO: Optimize for when objects share emergent type
	VObject& OtherObject = Other->StaticCast<VObject>();
	for (VShape::FieldsMap::TConstIterator It = EmergentType->Shape->Fields; It; ++It)
	{
		FOpResult Field = LoadField(Context, *EmergentType, &It->Value);
		if (!Field.IsReturn())
		{
			V_DIE_UNLESS(Field.IsError());
			return ECompares::RuntimeError;
		}

		FOpResult OtherField = OtherObject.LoadField(Context, *It.Key().Get());
		if (!OtherField.IsReturn())
		{
			V_DIE_UNLESS(Field.IsError());
			return ECompares::RuntimeError;
		}

		if (ECompares Cmp = VValue::Equal(Context, OtherField.Value, Field.Value, HandlePlaceholder); Cmp != ECompares::Eq)
		{
			return Cmp;
		}
	}
	return ECompares::Eq;
}

// TODO: Make this (And all other container TypeHash funcs) handle placeholders appropriately
uint32 VValueObject::GetTypeHashImpl()
{
	if (!IsStruct())
	{
		return PointerHash(this);
	}

	const VEmergentType* EmergentType = GetEmergentType();
	VRestValue* Data = GetFieldData(*EmergentType->CppClassInfo);

	// Hash nominal type
	uint32 Result = PointerHash(EmergentType->Type.Get());
	for (VShape::FieldsMap::TConstIterator It = EmergentType->Shape->Fields; It; ++It)
	{
		// Hash Field Name
		Result = ::HashCombineFast(Result, GetTypeHash(It.Key()));

		// Hash Value
		if (It.Value().Type == EFieldType::Constant)
		{
			Result = ::HashCombineFast(Result, GetTypeHash(It.Value().Value));
		}
		else
		{
			Result = ::HashCombineFast(Result, GetTypeHash(Data[It.Value().Index]));
		}
	}
	return Result;
}

VValue VValueObject::MeltImpl(FAllocationContext Context)
{
	V_DIE_UNLESS(IsStruct());

	VEmergentType& EmergentType = *GetEmergentType();
	VEmergentType& NewEmergentType = EmergentType.GetOrCreateMeltTransition(Context);

	VValueObject& NewObject = NewUninitialized(Context, NewEmergentType);
	NewObject.SetIsStruct();
	if (&EmergentType == &NewEmergentType)
	{
		VRestValue* Data = GetFieldData(*EmergentType.CppClassInfo);
		VRestValue* TargetData = NewObject.GetFieldData(*EmergentType.CppClassInfo);
		uint64 NumIndexedFields = EmergentType.Shape->NumIndexedFields;
		for (uint64 I = 0; I < NumIndexedFields; ++I)
		{
			VValue MeltResult = VValue::Melt(Context, Data[I].Get(Context));
			if (MeltResult.IsPlaceholder())
			{
				return MeltResult;
			}

			TargetData[I].Set(Context, MeltResult);
		}
	}
	else
	{
		for (auto It = EmergentType.Shape->CreateFieldsIterator(); It; ++It)
		{
			FOpResult LoadResult = LoadField(Context, EmergentType, &It->Value);
			V_DIE_UNLESS(LoadResult.IsReturn());

			VValue MeltResult = VValue::Melt(Context, LoadResult.Value);
			if (MeltResult.IsPlaceholder())
			{
				return MeltResult;
			}
			FOpResult Result = NewObject.SetField(Context, *It->Key.Get(), MeltResult);
			V_DIE_UNLESS(Result.IsReturn());
		}
	}

	return VValue(NewObject);
}

FOpResult VValueObject::FreezeImpl(FAllocationContext Context)
{
	V_DIE_UNLESS(IsStruct());

	VEmergentType& EmergentType = *GetEmergentType();
	VValueObject& NewObject = NewUninitialized(Context, EmergentType);
	NewObject.SetIsStruct();

	// Mutable structs have all fields as indexed fields in the object.
	uint64 NumIndexedFields = EmergentType.Shape->NumIndexedFields;
	V_DIE_UNLESS(NumIndexedFields == EmergentType.Shape->GetNumFields());

	VRestValue* Data = GetFieldData(*EmergentType.CppClassInfo);
	VRestValue* TargetData = NewObject.GetFieldData(*EmergentType.CppClassInfo);
	for (uint64 I = 0; I < NumIndexedFields; ++I)
	{
		FOpResult Result = VValue::Freeze(Context, Data[I].Get(Context));
		V_DIE_UNLESS(Result.IsReturn()); // Verse objects should always contain valid data.
		TargetData[I].Set(Context, Result.Value);
	}
	V_RETURN(NewObject);
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
