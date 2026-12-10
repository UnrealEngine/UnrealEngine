// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/OpaqueNativeProperty.h"

#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

#include "Misc/Crc.h"
#include "UObject/PropertyTag.h"

namespace UE
{

IMPLEMENT_FIELD(FOpaqueNativeProperty)

FOpaqueNativeProperty::FOpaqueNativeProperty(FFieldVariant InOwner, const FName& InName)
	: Super(InOwner, InName)
{
}

FOpaqueNativeProperty::FOpaqueNativeProperty(FFieldVariant InOwner, const FName& InName, FPropertyTypeName InTypeName)
	: Super(InOwner, InName)
	, TypeName(InTypeName)
{
}

FName FOpaqueNativeProperty::GetID() const
{
	return TypeName.GetName();
}

void FOpaqueNativeProperty::SaveTypeName(FPropertyTypeNameBuilder& Type) const
{
	Type.AddType(TypeName);
}

bool FOpaqueNativeProperty::LoadTypeName(FPropertyTypeName Type, const FPropertyTag* Tag)
{
	if (TypeName.IsEmpty())
	{
		TypeName = Type;
		return true;
	}
	return Type == TypeName;
}

bool FOpaqueNativeProperty::CanSerializeFromTypeName(FPropertyTypeName Type) const
{
	return Type == TypeName;
}

bool FOpaqueNativeProperty::UseBinaryOrNativeSerialization(const FArchive& Ar) const
{
	return true;
}

void FOpaqueNativeProperty::SerializeItem(FStructuredArchive::FSlot Slot, TNotNull<void*> Value, void const* Defaults) const
{
	FArchive& Ar = Slot.GetUnderlyingArchive();
	TArray<uint8>& Bytes = *static_cast<TArray<uint8>*>(static_cast<void*>(Value));
	if (Ar.IsTextFormat())
	{
		Slot.EnterStream();
		return;
	}
	Slot.EnterStream();
	if (Ar.IsLoading())
	{
		// The payload has no structure this program can read; its extent is the tag's.
		const FPropertyTag* Tag = FPropertyTagScope::GetCurrentPropertyTag();
		if (!Tag || Tag->Size < 0)
		{
			Ar.SetError();
			return;
		}
		Bytes.SetNumUninitialized(Tag->Size);
		Ar.Serialize(Bytes.GetData(), Bytes.Num());
	}
	else if (Ar.IsSaving())
	{
		Ar.Serialize(Bytes.GetData(), Bytes.Num());
		FPropertyTagScope::NotifySerializeType(Ar, EPropertyTagSerializeType::BinaryOrNative);
	}
}

FString FOpaqueNativeProperty::GetCPPType(FString* ExtendedTypeText, uint32 CPPExportFlags) const
{
	return TEXT("TArray<uint8>");
}

void FOpaqueNativeProperty::ExportText_Internal(FString& ValueStr, TNotNull<const void*> PropertyValueOrContainer, EPropertyPointerType PointerType, const void* DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	const TArray<uint8>& Bytes = *static_cast<const TArray<uint8>*>(PointerType == EPropertyPointerType::Container ? ContainerPtrToValuePtr<void>(PropertyValueOrContainer) : static_cast<const void*>(PropertyValueOrContainer));
	ValueStr += FString::Printf(TEXT("(NativeData=%d,Crc=%08X)"), Bytes.Num(), FCrc::MemCrc32(Bytes.GetData(), Bytes.Num()));
}

const TCHAR* FOpaqueNativeProperty::ImportText_Internal(const TCHAR* Buffer, TNotNull<void*> ContainerOrPropertyPtr, EPropertyPointerType PointerType, UObject* OwnerObject, int32 PortFlags, FOutputDevice* ErrorText) const
{
	// The bytes have no text form to read back.
	return nullptr;
}

uint32 FOpaqueNativeProperty::GetValueTypeHashInternal(const void* Src) const
{
	const TArray<uint8>& Bytes = *static_cast<const TArray<uint8>*>(Src);
	return FCrc::MemCrc32(Bytes.GetData(), Bytes.Num());
}

} // UE

#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
