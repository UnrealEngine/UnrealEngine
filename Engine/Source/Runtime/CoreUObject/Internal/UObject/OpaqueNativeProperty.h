// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/PropertyTypeName.h"
#include "UObject/UnrealType.h"

#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

#define UE_API COREUOBJECT_API

namespace UE
{

/**
 * Stands in, on a type built from the unknown property tree, for a property whose values were
 * written by a native serializer that is not linked into this program. The value is the payload
 * as it was loaded; saving writes it back unchanged under the type name and tag flag it was
 * loaded with. The loader routes the tag to this property because GetID and
 * CanSerializeFromTypeName answer for the recorded type.
 */
class FOpaqueNativeProperty : public TProperty_WithEqualityAndSerializer<TArray<uint8>, FProperty>
{
	DECLARE_FIELD_API(FOpaqueNativeProperty, (TProperty_WithEqualityAndSerializer<TArray<uint8>, FProperty>), CASTCLASS_None, UE_API)

public:
	UE_API FOpaqueNativeProperty(FFieldVariant InOwner, const FName& InName);
	UE_API FOpaqueNativeProperty(FFieldVariant InOwner, const FName& InName, FPropertyTypeName InTypeName);

	/** The type name the values were saved under, which they are saved under again. */
	inline FPropertyTypeName GetTypeName() const { return TypeName; }

	// FProperty interface.
	UE_API virtual FName GetID() const override;
	UE_API virtual void SaveTypeName(FPropertyTypeNameBuilder& Type) const override;
	UE_API virtual bool LoadTypeName(FPropertyTypeName Type, const FPropertyTag* Tag) override;
	UE_API virtual bool CanSerializeFromTypeName(FPropertyTypeName Type) const override;
	UE_API virtual bool UseBinaryOrNativeSerialization(const FArchive& Ar) const override;
	UE_API virtual void SerializeItem(FStructuredArchive::FSlot Slot, TNotNull<void*> Value, void const* Defaults) const override;
	UE_API virtual FString GetCPPType(FString* ExtendedTypeText, uint32 CPPExportFlags) const override;
	UE_API virtual void ExportText_Internal(FString& ValueStr, TNotNull<const void*> PropertyValueOrContainer, EPropertyPointerType PointerType, const void* DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const override;
	UE_API virtual const TCHAR* ImportText_Internal(const TCHAR* Buffer, TNotNull<void*> ContainerOrPropertyPtr, EPropertyPointerType PointerType, UObject* OwnerObject, int32 PortFlags, FOutputDevice* ErrorText) const override;
	UE_API virtual uint32 GetValueTypeHashInternal(const void* Src) const override;

private:
	FPropertyTypeName TypeName;
};

} // UE

#undef UE_API

#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
