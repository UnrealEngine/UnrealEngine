// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "UObject/UnrealType.h"

class UObject;

namespace UE::GraphDsl
{
	struct FDslForm;
}

namespace UE::GraphDsl::Props
{
	/**
	 * Converts between DSL forms and Unreal properties. Unsupported nested values reject their
	 * entire struct or container, and multi-step writes normally commit only after every value
	 * succeeds.
	 *
	 * Instanced-subobject class selectors are an exception because their owner callback may replace
	 * the live instance immediately. A later failure leaves that instance at the requested class's
	 * defaults. Hooks may define representations for selected struct types.
	 */

	enum class EReadResult : uint8
	{
		// OutForm contains the encoded property value.
		Value,
		// The value matches the supplied default; OutForm is not populated.
		AtDefault,
		// The value cannot be represented; OutError may describe the reason.
		Unsupported,
	};

	/** Result from an optional hook. NotHandled uses the shared mapping, Handled completes the
	 * operation, and Failed produces a write error or an unsupported read. */
	enum class EDslHookVerdict : uint8
	{
		NotHandled,
		Handled,
		Failed,
	};

	/**
	 * Optional domain-specific struct mapping. A struct claimed by IsCustomStruct uses the matching
	 * read or write hook at every nesting depth. The three primary callbacks must all be set when
	 * any type is claimed; IsCustomStructAtDefault is optional.
	 *
	 * The codec does not create temporary storage around the hook itself. An enclosing shared struct
	 * or container still makes the overall write all-or-nothing, but a top-level hook that can fail
	 * after mutation must restore the value itself.
	 */
	struct FDslPropertyCodecHooks
	{
		// True when the hook owns this struct type's form syntax.
		TFunction<bool(const UScriptStruct*)> IsCustomStruct;

		// Write a claimed struct from a form. Sets OutError and returns false on failure.
		TFunction<bool(const UScriptStruct* Struct, void* StructPtr, const FDslForm& Value, FString& OutError)> WriteCustomStruct;

		// Read a claimed struct into a form.
		TFunction<EReadResult(const UScriptStruct* Struct, const void* StructPtr, FDslForm& OutForm)> ReadCustomStruct;

		/** Optional default comparison for any struct property. A set result replaces
		 * FProperty::Identical; an unset result keeps the standard comparison. */
		TFunction<TOptional<bool>(const UScriptStruct* Struct, const void* StructPtr, const void* DefaultPtr)> IsCustomStructAtDefault;

		/** Optional state-dependent read representation, checked before IsCustomStruct. NotHandled
		 * continues to the custom or shared mapping; Failed reports Unsupported. OwnerProperty
		 * supplies property metadata when available. */
		TFunction<EDslHookVerdict(const UScriptStruct* Struct, const FProperty* OwnerProperty, const void* StructPtr, FDslForm& OutForm)> TryReadStruct;

		/** Optional form-dependent write representation, checked before IsCustomStruct. NotHandled
		 * continues to the custom or shared mapping. A hook that fails after mutation must restore
		 * the value. */
		TFunction<EDslHookVerdict(const UScriptStruct* Struct, const FProperty* OwnerProperty, void* StructPtr, const FDslForm& Value, FString& OutError)> TryWriteStruct;
	};

	/**
	 * Scratch storage for multi-step property writes: build the value here and commit it over the
	 * live value only when every step succeeded, so a failing write leaves the live value untouched.
	 */
	class FScratchValue
	{
	public:
		explicit FScratchValue(const FProperty* InProperty)
			: Property(InProperty)
			, Memory(FMemory::Malloc(InProperty->GetSize(), InProperty->GetMinAlignment()))
		{
			Property->InitializeValue(Memory);
		}
		~FScratchValue()
		{
			// Set/map scratch may die before Rehash; destruction walks elements without the hash.
			Property->DestroyValue(Memory);
			FMemory::Free(Memory);
		}
		FScratchValue(const FScratchValue&) = delete;
		FScratchValue& operator=(const FScratchValue&) = delete;

		/** Source and Destination may address one element of a static array. CopySingleValue avoids
		 * copying ArrayDim elements past that address. */
		void CopyFrom(const void* Source) { Property->CopySingleValue(Memory, Source); }
		void CommitTo(void* Destination) const { Property->CopySingleValue(Destination, Memory); }

		// Whole-array operations for the static-array wrapper that seeds and commits every element.
		void CopyAllFrom(const void* Source) { Property->CopyCompleteValue(Memory, Source); }
		void CommitAllTo(void* Destination) const { Property->CopyCompleteValue(Destination, Memory); }

		void* Get() { return Memory; }
		const void* Get() const { return Memory; }

	private:
		const FProperty* Property;
		void* Memory;
	};

	/** Scratch storage for one struct value. Constructed mode supplies the initialized baseline used
	 * by default comparisons. Zeroed mode skips construction and destruction and is valid only for
	 * flat POD layouts. */
	class FStructScratch
	{
	public:
		enum class EInit : uint8 { Constructed, Zeroed };

		explicit FStructScratch(const UScriptStruct& InStruct, EInit InMode = EInit::Constructed)
			: Struct(InStruct)
			, Mode(InMode)
			, Memory(FMemory::Malloc(FMath::Max(1, InStruct.GetStructureSize()), InStruct.GetMinAlignment()))
		{
			if (Mode == EInit::Constructed)
			{
				Struct.InitializeStruct(Memory);
			}
			else
			{
				FMemory::Memzero(Memory, FMath::Max(1, Struct.GetStructureSize()));
			}
		}
		~FStructScratch()
		{
			if (Mode == EInit::Constructed)
			{
				Struct.DestroyStruct(Memory);
			}
			FMemory::Free(Memory);
		}
		FStructScratch(const FStructScratch&) = delete;
		FStructScratch& operator=(const FStructScratch&) = delete;

		void* Get() { return Memory; }
		const void* Get() const { return Memory; }

	private:
		const UScriptStruct& Struct;
		EInit Mode;
		void* Memory;
	};

	/**
	 * Writes a property on Object. The caller is responsible for transaction setup and UI refresh.
	 * Instanced-subobject class changes notify a matching class selector so the owner can recreate
	 * the instance.
	 */
	GRAPHDSL_API bool WriteProperty(UObject* Object, FProperty* Property, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks = nullptr);

	// Writes raw memory, including property bags; instanced subobjects require an owner and fail.
	GRAPHDSL_API bool WritePropertyValue(FProperty* Property, void* ValuePtr, const FDslForm& Value, FString& OutError, const FDslPropertyCodecHooks* Hooks = nullptr);

	// Reads a property, returning AtDefault when it matches the compatible DefaultObject property.
	GRAPHDSL_API EReadResult ReadProperty(const UObject* Object, const FProperty* Property, const UObject* DefaultObject, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks = nullptr);

	// Reads a raw property address, optionally comparing it with DefaultValuePtr.
	GRAPHDSL_API EReadResult ReadPropertyValue(const FProperty* Property, const void* ValuePtr, const void* DefaultValuePtr, FDslForm& OutForm, FString& OutError, const FDslPropertyCodecHooks* Hooks = nullptr);

	/** Tests one property value against its default. Instanced subobjects compare editable content,
	 * structs may use the domain hook, and other values use FProperty::Identical. A null default is
	 * never equal. Writers use the same result for omission resets and change detection. */
	GRAPHDSL_API bool IsPropertyAtDefault(const FProperty* Property, const void* ValuePtr, const void* DefaultValuePtr, const FDslPropertyCodecHooks* Hooks = nullptr);
}
