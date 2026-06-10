// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyReference.h"

IMPLEMENT_FIELD(FReferenceProperty)

FReferenceProperty::FReferenceProperty(FFieldVariant InOwner, const FName& InName)
	: FProperty(InOwner, InName)
{
}

void FReferenceProperty::LinkInternal(FArchive& Ar)
{
	SetElementSize(sizeof(FReferencePropertyValue));
	PropertyFlags |= (CPF_ZeroConstructor | CPF_NoDestructor | CPF_IsPlainOldData | CPF_HasGetValueTypeHash);
}

bool FReferenceProperty::Identical(TNotNull<const void*> Left, const void* Right, uint32 PortFlags) const
{
	if (Right)
	{
		FReferencePropertyHelper PropertyHelper;
		FReferencePropertyValue LeftPropertyValue;
		PropertyHelper.Get(Left, &LeftPropertyValue);
		FReferencePropertyValue RightPropertyValue;
		PropertyHelper.Get(Right, &RightPropertyValue);
		return
			LeftPropertyValue.Property == RightPropertyValue.Property &&
			LeftPropertyValue.PropertyAddress == RightPropertyValue.PropertyAddress;
	}
	return false;
}

void FReferenceProperty::SerializeItem(FStructuredArchive::FSlot Slot, TNotNull<void*> Value, void const* Defaults) const
{
	// we provide an implementation of SerializeItem here because it seems that we have 
	// some Verse coroutines that end up getting serialized and restored, and any reference
	// temporaries currently become members of the coroutine task object. However, it should
	// not be possible to suspend the code between the point where a ReferenceProperty
	// is written to, and when it is read from (which destructively clears it to zero),
	// so while this SerializeItem function may get called, it is a no-op because
	// there is nothing meaningful that should be done

	FReferencePropertyHelper PropertyHelper;

	if(Slot.GetUnderlyingArchive().IsLoading())
	{
		// initialize the property to null - this shouldn't be necessary,
		// but in case some invariants change this guards against the property
		// being left uninitialized
		PropertyHelper.Set(Value, nullptr, nullptr);
	}
	else
	{
		// if we're writing, we expect that we're in a state where the
		// reference has been invalidated
		FReferencePropertyValue PropertyValue;
		PropertyHelper.Get(Value, &PropertyValue);

		ensure(PropertyValue.Property == nullptr);
		ensure(PropertyValue.PropertyAddress == nullptr);
	}

	// the serialization system requires that we serialize -something-
	int32 DummyZero = 0;
	Slot << DummyZero;
}

void FReferenceProperty::ExportText_Internal(FString& ValueStr, TNotNull<const void*> PropertyValueOrContainer, EPropertyPointerType PointerType, const void* DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	check(false);
}

const TCHAR* FReferenceProperty::ImportText_Internal(const TCHAR* Buffer, TNotNull<void*> ContainerOrPropertyPtr, EPropertyPointerType PointerType, UObject* OwnerObject, int32 PortFlags, FOutputDevice* ErrorText) const
{
	check(false);
	return Buffer;
}

void FReferenceProperty::ClearValueInternal(void* Data) const
{
	memset(Data, 0, GetElementSize());
}

void FReferenceProperty::InitializeValueInternal(void* Data) const
{
	memset(Data, 0, GetElementSize());
}

void FReferenceProperty::DestroyValueInternal(void* Data) const
{
	memset(Data, 0, GetElementSize());
}

int32 FReferenceProperty::GetMinAlignment() const
{
	int32 Alignment = alignof(FReferencePropertyValue);
	return Alignment;
}
