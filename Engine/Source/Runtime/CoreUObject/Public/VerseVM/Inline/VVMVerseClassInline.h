// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "UObject/VerseValueProperty.h"
#include "VerseVM/VVMAccessor.h"
#include "VerseVM/VVMFunction.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMNativeConstructorWrapper.h"
#include "VerseVM/VVMNativeConverter.h"
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/VVMNativeRef.h"
#include "VerseVM/VVMVerseClass.h"

inline Verse::FOpResult UVerseClass::LoadField(Verse::FAllocationContext Context, UObject* Object, Verse::VUniqueString& FieldName, Verse::VValue Self)
{
	using namespace Verse;

	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");

	VShape* Shape = [&Context, Object]() -> VShape* {
		UClass* UEClass = Object->GetClass();
		for (;;)
		{
			if (UVerseClass* Class = Cast<UVerseClass>(UEClass))
			{
				return &Class->Shape.Get(Context).StaticCast<VShape>();
			}
			if (VShape* Shape = GlobalProgram.Get()->LookupShape(Context, UEClass))
			{
				return Shape;
			}

			// TODO: Once we can maintain a weak map of UObjects to VShapes, we can cache superclass results instead
			// of walking up the superclass chain each time a field access is performed. #jira SOL-8667
			UEClass = UEClass->GetSuperClass();
			V_DIE_UNLESS(UEClass);
		}
	}();

	const VShape::VEntry* Field = Shape->GetField(FieldName);

	switch (Field->Type)
	{
		case EFieldType::FProperty:
			return VNativeRef::Get(Context, Object, Field->UProperty);
		case EFieldType::FPropertyVar:
			V_RETURN(VNativeRef::New(Context, Object, Field->UProperty));
		case EFieldType::FVerseProperty:
		{
			VRestValue& Slot = *Field->UProperty->ContainerPtrToValuePtr<VRestValue>(Object);

			if (LIKELY(Slot.CanDefQuickly()) && GUObjectArray.IsDisregardForGC(Object))
			{
				VValue Placeholder = Slot.Get(Context);
				Placeholder.AsPlaceholder().AddRef(Context);
				V_RETURN(Placeholder);
			}

			V_RETURN(Slot.Get(Context));
		}
		case EFieldType::Constant:
		{
			VValue FieldValue = Field->Value.Get();

			// Self is passed in as a separate parameter because it may be a placeholder for a partially-constructed
			// native object.
			if (Self.IsUninitialized())
			{
				Self = Object;
			}

			// Bind methods and accessors to Self- they are stored without it to enable more shape sharing.
			// Ignore function which are already bound, which are just fields of function type.
			if (VFunction* Function = FieldValue.DynamicCast<VFunction>(); Function && !Function->HasSelf())
			{
				V_RETURN(Function->Bind(Context, Self));
			}
			else if (VNativeFunction* NativeFunction = FieldValue.DynamicCast<VNativeFunction>(); NativeFunction && !NativeFunction->HasSelf())
			{
				V_RETURN(NativeFunction->Bind(Context, Self));
			}
			else if (VAccessor* Accessor = FieldValue.DynamicCast<VAccessor>())
			{
				V_RETURN(VAccessorRef::New(Context, Self, *Accessor));
			}
			V_RETURN(FieldValue);
		}
		case EFieldType::Offset:
		default:
			VERSE_UNREACHABLE();
	}
}

#endif // WITH_VERSE_VM
