// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/Inline/VVMNativeStructInline.h"
#include "VerseVM/Inline/VVMVerseClassInline.h"
#include "VerseVM/VVMNativeConstructorWrapper.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse
{

inline bool VNativeConstructorWrapper::CreateField(FAllocationContext Context, VUniqueString& FieldName)
{
	if (VNativeStruct* NativeStruct = WrappedObject().template DynamicCast<VNativeStruct>())
	{
		if (VShape* Shape = NativeStruct->GetEmergentType()->Shape.Get())
		{
			FSetElementId FieldIndex = Shape->Fields.FindId({Context, FieldName});
			const VShape::VEntry& Field = Shape->Fields.Get(FieldIndex).Value;
			const bool bIsAccessor = Field.Type == EFieldType::Constant && Field.Value.Get().IsCellOfType<VAccessor>();
			if (Field.IsProperty() || bIsAccessor)
			{
				if (IsFieldCreated(FieldIndex.AsInteger()))
				{
					return false;
				}
				SetEmergentType(Context, GetEmergentType()->MarkFieldAsCreated(Context, FieldIndex.AsInteger()));
				if (Field.IsProperty())
				{
					Field.UProperty->InitializeValue_InContainer(NativeStruct->GetData(*NativeStruct->GetEmergentType()->CppClassInfo));
				}
				return true;
			}
		}
	}
	else if (UObject* UEObject = WrappedObject().ExtractUObject(); UEObject)
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(UEObject->GetClass()))
		{
			VShape& Shape = VerseClass->Shape.Get(Context).StaticCast<VShape>();
			FSetElementId FieldIndex = Shape.Fields.FindId({Context, FieldName});
			const VShape::VEntry& Field = Shape.Fields.Get(FieldIndex).Value;
			const bool bIsAccessor = Field.Type == EFieldType::Constant && Field.Value.Get().IsCellOfType<VAccessor>();
			if (Field.IsProperty() || bIsAccessor)
			{
				if (IsFieldCreated(FieldIndex.AsInteger()))
				{
					return false;
				}
				SetEmergentType(Context, GetEmergentType()->MarkFieldAsCreated(Context, FieldIndex.AsInteger()));

				if (Field.IsProperty())
				{
					Field.UProperty->InitializeValue_InContainer(UEObject);
				}
				return true;
			}
		}
	}
	V_DIE("Could not create field for imported class/struct!");
	return false;
}

inline int32 VNativeConstructorWrapper::GetFieldIndex(FAllocationContext Context, VUniqueString& FieldName)
{
	if (VNativeStruct* NativeStruct = WrappedObject().DynamicCast<VNativeStruct>())
	{
		VEmergentType* EmergentType = NativeStruct->GetEmergentType();
		if (VShape* Shape = EmergentType->Shape.Get())
		{
			const VShape::VEntry* Field = Shape->GetField(FieldName);
			if (Field->IsProperty())
			{
				return Shape->GetFieldIndex(Context, FieldName);
			}
		}
	}
	else if (UObject* UEObject = WrappedObject().ExtractUObject(); UEObject)
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(UEObject->GetClass()))
		{
			VShape& Shape = VerseClass->Shape.Get(Context).StaticCast<VShape>();
			const VShape::VEntry* Field = Shape.GetField(FieldName);
			if (Field->IsProperty())
			{
				return Shape.GetFieldIndex(Context, FieldName);
			}
		}
	}
	return -1;
}

inline VValue VNativeConstructorWrapper::WrappedObject() const
{
	return NativeObject.Get();
}
} // namespace Verse
#endif // WITH_VERSE_VM
