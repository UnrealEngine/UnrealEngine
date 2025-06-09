// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/Inline/VVMNativeStructInline.h"
#include "VerseVM/Inline/VVMVerseClassInline.h"
#include "VerseVM/VVMNativeConstructorWrapper.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse
{
inline void VNativeConstructorWrapper::InitializeField(FAllocationContext Context, VUniqueString& FieldName)
{
	if (VNativeStruct* NativeStruct = WrappedObject().DynamicCast<VNativeStruct>())
	{
		VEmergentType* EmergentType = NativeStruct->GetEmergentType();
		if (VShape* Shape = EmergentType->Shape.Get())
		{
			const VShape::VEntry* Field = Shape->GetField(FieldName);
			if (Field->IsProperty())
			{
				Field->UProperty->InitializeValue_InContainer(NativeStruct->GetData(*EmergentType->CppClassInfo));
			}
		}
		else
		{
			V_DIE("Cannot initialize a field of an imported struct");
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
				Field->UProperty->InitializeValue_InContainer(UEObject);
			}
		}
		else
		{
			V_DIE("Cannot initialize a field of an imported class");
		}
	}
}

inline bool VNativeConstructorWrapper::CreateField(FAllocationContext Context, VUniqueString& FieldName)
{
	VValue Entry = FieldsCreated->Find(Context, FieldName);
	if (Entry.IsUninitialized())
	{
		MarkFieldAsCreated(Context, FieldName);
		InitializeField(Context, FieldName);
		return true;
	}
	return false;
}

inline void VNativeConstructorWrapper::MarkFieldAsCreated(FAllocationContext Context, VUniqueString& FieldName)
{
	FieldsCreated->Add(Context, FieldName, GlobalTrue());
}

inline VValue VNativeConstructorWrapper::WrappedObject() const
{
	return NativeObject.Get();
}
} // namespace Verse
#endif // WITH_VERSE_VM
