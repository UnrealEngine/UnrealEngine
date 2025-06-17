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
			const VShape::VEntry* Field = Shape->GetField(FieldName);
			if (Field->IsProperty())
			{
				if (IsFieldCreated(Field->UProperty->GetIndexInOwner()))
				{
					return false;
				}
				Field->UProperty->InitializeValue_InContainer(NativeStruct->GetData(*NativeStruct->GetEmergentType()->CppClassInfo));
				SetEmergentType(Context, GetEmergentType()->MarkFieldAsCreated(Context, Field->UProperty->GetIndexInOwner()));
				return true;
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
				if (IsFieldCreated(Field->UProperty->GetIndexInOwner()))
				{
					return false;
				}
				Field->UProperty->InitializeValue_InContainer(UEObject);
				SetEmergentType(Context, GetEmergentType()->MarkFieldAsCreated(Context, Field->UProperty->GetIndexInOwner()));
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
				return Field->UProperty->GetIndexInOwner();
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
				return Field->UProperty->GetIndexInOwner();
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
