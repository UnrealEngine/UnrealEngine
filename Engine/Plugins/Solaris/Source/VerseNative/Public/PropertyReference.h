// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/UnrealType.h"
#include "Misc/Optional.h"

#define UE_API VERSENATIVE_API

//
// A property that stores a reference to other data - internally stores a FReferencePropertyValue
//
struct FReferencePropertyValue
{
	FProperty* Property;
	uint8* PropertyAddress;
};

class FReferenceProperty : public FProperty
{
	DECLARE_FIELD_API(FReferenceProperty, FProperty, CASTCLASS_None, UE_API)

public:

	UE_API FReferenceProperty(FFieldVariant InOwner, const FName& InName);

	// FProperty interface
	UE_API virtual void LinkInternal(FArchive& Ar) override;
	UE_API virtual bool Identical(TNotNull<const void*> A, const void* B, uint32 PortFlags) const override;
	UE_API virtual void SerializeItem(FStructuredArchive::FSlot Slot, TNotNull<void*> Value, void const* Defaults) const override;
	UE_API virtual void ExportText_Internal(FString& ValueStr, TNotNull<const void*> PropertyValueOrContainer, EPropertyPointerType PointerType, const void* DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const override;
	UE_API virtual const TCHAR* ImportText_Internal(const TCHAR* Buffer, TNotNull<void*> ContainerOrPropertyPtr, EPropertyPointerType PointerType, UObject* OwnerObject, int32 PortFlags, FOutputDevice* ErrorText) const override;
	UE_API virtual void ClearValueInternal(void* Data) const override;
	UE_API virtual void InitializeValueInternal(void* Data) const override;
	UE_API virtual void DestroyValueInternal(void* Data) const override;
	UE_API virtual int32 GetMinAlignment() const override;
	virtual FString GetCPPType( FString* ExtendedTypeText=NULL, uint32 CPPExportFlags=0 ) const override { return TEXT("FReferencePropertyValue"); }
	virtual bool HasIntrusiveUnsetOptionalState() const override
	{
		return false;
	}
	// End of FProperty interface
};

struct FReferencePropertyHelper
{
	inline void Set(void* Data, FProperty* SrcProperty, void* SrcPointer) const
	{
		FReferencePropertyValue* DstPropertyValue = static_cast<FReferencePropertyValue*>(Data);
		DstPropertyValue->Property = SrcProperty;
		DstPropertyValue->PropertyAddress = static_cast<uint8*>(SrcPointer);
	}

	inline void Get(const void* Data, FReferencePropertyValue* DstPropertyValue) const
	{
		const FReferencePropertyValue* SrcPropertyValue = static_cast<const FReferencePropertyValue*>(Data);
		*DstPropertyValue = *SrcPropertyValue;
	}
};

#undef UE_API
