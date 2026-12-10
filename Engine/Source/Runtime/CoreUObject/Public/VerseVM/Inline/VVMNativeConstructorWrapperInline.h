// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMNativeConstructorWrapper.h"

#include "AutoRTFM.h"
#include "VerseVM/Inline/VVMNativeStructInline.h"
#include "VerseVM/Inline/VVMShapeInline.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMVerseClass.h"

namespace Verse
{
inline bool VNativeConstructorWrapper::CreateFieldCached(FAllocationContext Context, FCreateFieldCacheCase Cache)
{
	bool bNewField = EmergentTypeOffset != Cache.NextEmergentTypeOffset;
	switch (Cache.Kind)
	{
		case FCreateFieldCacheCase::EKind::NativeStruct:
		{
			VNativeStruct& NativeStruct = WrappedObject().template StaticCast<VNativeStruct>();
			VShape* Shape = NativeStruct.GetEmergentType()->Shape.Get();
			const VShape::VEntry& Field = Shape->GetField(Cache.FieldIndex);
			if (bNewField)
			{
				SetEmergentType(Context, FHeap::EmergentTypeOffsetToPtr(Cache.NextEmergentTypeOffset));
				if (Field.IsProperty())
				{
					void* Data = NativeStruct.GetData(*NativeStruct.GetEmergentType()->CppClassInfo);
					InitializeProperty(Context, Field, Data);
				}
			}
			break;
		}
		case FCreateFieldCacheCase::EKind::UObject:
		{
			UObject* Object = WrappedObject().ExtractUObject();
			// TODO(SOL-9782): Prefabs always declare their superclass as `entity`, which can be wrong.
			// To compensate, use GetShapeForLoadField to use a superclass shape if necessary.
			VShape& Shape = UVerseClass::GetShapeForLoadField(Context, Object->GetClass());
			const VShape::VEntry& Field = Shape.GetField(Cache.FieldIndex);
			if (bNewField)
			{
				SetEmergentType(Context, FHeap::EmergentTypeOffsetToPtr(Cache.NextEmergentTypeOffset));
				if (Field.IsProperty())
				{
					InitializeProperty(Context, Field, Object);
				}
			}
			break;
		}
	}
	return bNewField;
}

inline bool VNativeConstructorWrapper::CreateField(FAllocationContext Context, VUniqueString& FieldName, FCreateFieldCacheCase* OutCacheCase)
{
	if (VNativeStruct* NativeStruct = WrappedObject().DynamicCast<VNativeStruct>())
	{
		if (VShape* Shape = NativeStruct->GetEmergentType()->Shape.Get())
		{
			int32 FieldIndex = Shape->GetFieldIndex(FieldName);
			const VShape::VEntry& Field = Shape->GetField(FieldIndex);
			if (Field.IsProperty() || Field.IsAccessor())
			{
				if (IsFieldCreated(FieldIndex))
				{
					if (OutCacheCase)
					{
						OutCacheCase->Kind = FCreateFieldCacheCase::EKind::NativeStruct;
						OutCacheCase->FieldIndex = FieldIndex;
						OutCacheCase->NextEmergentTypeOffset = FHeap::EmergentTypePtrToOffset(GetEmergentType());
					}
					return false;
				}
				VEmergentType* NewType = GetEmergentType()->MarkFieldAsCreated(Context, FieldIndex);
				SetEmergentType(Context, NewType);
				if (OutCacheCase)
				{
					OutCacheCase->Kind = FCreateFieldCacheCase::EKind::NativeStruct;
					OutCacheCase->FieldIndex = FieldIndex;
					OutCacheCase->NextEmergentTypeOffset = FHeap::EmergentTypePtrToOffset(NewType);
				}

				if (Field.IsProperty())
				{
					void* Data = NativeStruct->GetData(*NativeStruct->GetEmergentType()->CppClassInfo);
					InitializeProperty(Context, Field, Data);
				}
				return true;
			}
		}
	}
	else if (UObject* Object = WrappedObject().ExtractUObject())
	{
		// TODO(SOL-9782): Prefabs always declare their superclass as `entity`, which can be wrong.
		// To compensate, use GetShapeForLoadField to use a superclass shape if necessary.
		VShape& Shape = UVerseClass::GetShapeForLoadField(Context, Object->GetClass());

		int32 FieldIndex = Shape.GetFieldIndex(FieldName);
		const VShape::VEntry& Field = Shape.GetField(FieldIndex);
		if (Field.IsProperty() || Field.IsAccessor())
		{
			if (IsFieldCreated(FieldIndex))
			{
				if (OutCacheCase)
				{
					OutCacheCase->Kind = FCreateFieldCacheCase::EKind::UObject;
					OutCacheCase->FieldIndex = FieldIndex;
					OutCacheCase->NextEmergentTypeOffset = FHeap::EmergentTypePtrToOffset(GetEmergentType());
				}
				return false;
			}
			VEmergentType* NewType = GetEmergentType()->MarkFieldAsCreated(Context, FieldIndex);
			SetEmergentType(Context, NewType);
			if (OutCacheCase)
			{
				OutCacheCase->Kind = FCreateFieldCacheCase::EKind::UObject;
				OutCacheCase->FieldIndex = FieldIndex;
				OutCacheCase->NextEmergentTypeOffset = FHeap::EmergentTypePtrToOffset(NewType);
			}

			if (Field.IsProperty())
			{
				InitializeProperty(Context, Field, Object);
			}
			return true;
		}
	}
	V_DIE("Could not create field for imported class/struct!");
	return false;
}

inline void VNativeConstructorWrapper::InitializeProperty(FAllocationContext Context, const VShape::VEntry& Field, void* Data)
{
	if (GUObjectLeniency)
	{
		Field.UProperty->InitializeValue_InContainer(Data);
		if (Field.Type == EFieldType::FVerseProperty)
		{
			Field.UProperty->ContainerPtrToValuePtr<VRestValue>(Data)->Reset(0);
		}
	}
	else
	{
		FOpResult Result = Context.Close([&Field, Data] { Field.UProperty->InitializeValue_InContainer(Data); });
		V_DIE_UNLESS(Result.IsReturn());
		if (Field.Type == EFieldType::FVerseProperty)
		{
			Field.UProperty->ContainerPtrToValuePtr<VRestValue>(Data)->ResetTransactionally(Context, 0);
		}
	}
}

inline VValue VNativeConstructorWrapper::WrappedObject() const
{
	return NativeObject.Get();
}
} // namespace Verse
#endif // WITH_VERSE_VM
