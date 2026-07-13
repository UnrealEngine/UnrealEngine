// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_BPVM
#include "UObject/UnrealType.h"
#include "VerseFunction.h"

// Forward declaration.
namespace UE { namespace Verse { struct FRuntimeTypeFunction; } }

/**
 * Describes a pointer to a function bound to an Object.
 */
 // need to break this out a different type so that the DECLARE_CASTED_CLASS_INTRINSIC macro can digest the comma
typedef TProperty<FVerseFunction, FProperty> FVerseFunctionProperty_Super;

class FVerseFunctionProperty : public FVerseFunctionProperty_Super
{
	DECLARE_FIELD_API(FVerseFunctionProperty, FVerseFunctionProperty_Super, CASTCLASS_None, VERSENATIVE_API)

	/** Points to the source delegate function (the function declared with the delegate keyword) used in the declaration of this delegate property. */
	TObjectPtr<UFunction> SignatureFunction;
public:

	typedef FVerseFunctionProperty_Super::TTypeFundamentals TTypeFundamentals;
	typedef TTypeFundamentals::TCppType TCppType;

	FVerseFunctionProperty(FFieldVariant InOwner, const FName& InName)
		: FVerseFunctionProperty_Super(InOwner, InName)
	{
	}

	VERSENATIVE_API FVerseFunctionProperty(FFieldVariant InOwner, const UECodeGen_Private::FGenericPropertyParams& Prop);

#if UE_WITH_CONSTINIT_UOBJECT
	explicit consteval FVerseFunctionProperty(UE::CodeGen::ConstInit::FPropertyParams InBaseParams, UE::CodeGen::ConstInit::TObjectRefParam<UFunction> InSignatureFunction)
		: Super(InBaseParams)
		, SignatureFunction(InSignatureFunction)
	{}
#endif

	// UObject interface
	VERSENATIVE_API virtual void Serialize(FArchive& Ar) override;
	VERSENATIVE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	// End of UObject interface

	// Field interface
	VERSENATIVE_API virtual void PostDuplicate(const FField& InField) override;

	// FProperty interface
	VERSENATIVE_API virtual FString GetCPPType(FString* ExtendedTypeText, uint32 CPPExportFlags) const override;
	VERSENATIVE_API virtual bool Identical(TNotNull<const void*> A, const void* B, uint32 PortFlags) const override;
	VERSENATIVE_API virtual void SerializeItem(FStructuredArchive::FSlot Slot, TNotNull<void*> Value, void const* Defaults) const override;
	VERSENATIVE_API virtual bool NetSerializeItem(FArchive& Ar, UPackageMap* Map, TNotNull<void*> Data, TArray<uint8>* MetaData = NULL) const override;
protected:
	VERSENATIVE_API virtual void ExportText_Internal(FString& ValueStr, TNotNull<const void*> PropertyValueOrContainer, EPropertyPointerType PropertyPointerType, const void* DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const override;
	VERSENATIVE_API virtual const TCHAR* ImportText_Internal(const TCHAR* Buffer, TNotNull<void*> ContainerOrPropertyPtr, EPropertyPointerType PropertyPointerType, UObject* OwnerObject, int32 PortFlags, FOutputDevice* ErrorText) const override;
public:
	VERSENATIVE_API virtual bool ContainsObjectReference(TArray<const FStructProperty*>& EncounteredStructProps, EPropertyObjectReferenceType InReferenceType = EPropertyObjectReferenceType::Strong) const override;
	VERSENATIVE_API virtual void EmitReferenceInfo(UE::GC::FSchemaBuilder& Schema, int32 BaseOffset, TArray<const FStructProperty*>& EncounteredStructProps, UE::GC::FPropertyStack& DebugPath) override;
	VERSENATIVE_API virtual void InstanceSubobjects(void* Data, void const* DefaultData, TNotNull<UObject*> Owner, struct FObjectInstancingGraph* InstanceGraph) override;
	VERSENATIVE_API virtual bool SameType(const FProperty* Other) const override;
	VERSENATIVE_API virtual EConvertFromTypeResult ConvertFromType(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot, uint8* Data, const UStruct* DefaultsStruct, const uint8* Defaults) override;
#if WITH_EDITORONLY_DATA
	VERSENATIVE_API virtual void AppendSchemaHash(FBlake3& Builder, bool bSkipEditorOnly) const override;
#endif
	// End of FProperty interface

private:
	friend struct UE::Verse::FRuntimeTypeFunction;

	/**
	 * Imports a FVerseFunction as "object.function", or "function" (self is object) from a text buffer
	 *
	 * @param	Function			The function to import data into
	 * @param	SignatureFunction	The delegate property's signature function, used to validate the function's signature.
	 * @param	Buffer				The text buffer to import from
	 * @param	Parent				The property object's parent object
	 * @param	ErrorText			Output device for emitting errors and warnings
	 *
	 * @return	The adjusted text buffer pointer on success, or NULL on failure
	 */
	static VERSENATIVE_API const TCHAR* ImportValueFromText(FVerseFunction& Function, const UFunction* SignatureFunction, const TCHAR* Buffer, UObject* Parent, FOutputDevice* ErrorText);

	/** Exports a FVerseFunction as "object.function" */
	static VERSENATIVE_API void ExportValueToText(FString& OutputString, const FVerseFunction& Function, UObject* Parent);
};
#endif
