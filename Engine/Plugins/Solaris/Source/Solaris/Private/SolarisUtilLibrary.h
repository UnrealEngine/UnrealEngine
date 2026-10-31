// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Object.h"
#include "VerseString.h"
#include <type_traits>

#include "SolarisUtilLibrary.generated.h"

// Forward declarations.
class UVerseClass;
class FFieldClass;
class FProperty;
class UFunction;

#if WITH_VERSE_BPVM

UCLASS()
class USolarisUtilLibrary : public UObject
{
	GENERATED_BODY()

public:

	UFUNCTION(CustomThunk) static bool IsNonNullObject(UObject* Object);

	// Conversions at the boundary of reflected UFunction calls, one per row of FSolarisReflectedTypeConversions: the
	// bytecode calls the UFunction, the run-time container copy calls the C++ body.
	UFUNCTION() static FString ConvertVerseStringToFString(const verse::string& VerseString) { return VerseStringToFString(VerseString); }
	UFUNCTION() static verse::string ConvertFStringToVerseString(const FString& String) { return FStringToVerseString(String); }
	UFUNCTION() static int64 ConvertI32ToI64(int32 Value) { return Value; }
	UFUNCTION() static int64 ConvertByteToI64(uint8 Value) { return Value; }
	UFUNCTION() static int64 ConvertI8ToI64(int8 Value) { return Value; }
	UFUNCTION() static int32 ConvertByteToI32(uint8 Value) { return Value; }
	UFUNCTION() static double ConvertF32ToF64(float Value) { return Value; }
	// Narrowing is unchecked: the Verse-side parameter types are range refinements, so the value is already in range.
	UFUNCTION() static uint8 ConvertI64ToByte(int64 Value) { return static_cast<uint8>(Value); }
	UFUNCTION() static int8 ConvertI64ToI8(int64 Value) { return static_cast<int8>(Value); }
	UFUNCTION() static int32 ConvertI64ToI32(int64 Value) { return static_cast<int32>(Value); }
	UFUNCTION() static uint8 ConvertI32ToByte(int32 Value) { return static_cast<uint8>(Value); }
	UFUNCTION() static float ConvertF64ToF32(double Value) { return static_cast<float>(Value); }
	UFUNCTION(CustomThunk) static bool HasInterface(UObject* Object, UVerseClass* InterfaceClass);
	UFUNCTION(CustomThunk) static void DynamicCastClassOrInterfaceType(UObject* Object, UVerseClass* TargetType);
	UFUNCTION(CustomThunk) static void CallFunction();
	UFUNCTION(CustomThunk) static void CallFinalFunctionWithContext();

	UFUNCTION(CustomThunk) static void MakeClassVarProxy();
	UFUNCTION(CustomThunk) static void WriteClassVar();
	UFUNCTION(CustomThunk) static void AccessStructMemberViaClassVarProxy();
	UFUNCTION(CustomThunk) static void CallClassVarProxyGetter();
	UFUNCTION(CustomThunk) static void CallClassVarProxySetter();
	UFUNCTION(CustomThunk) static void UnsafeCast();
	UFUNCTION(CustomThunk) static void DidClassVarProxyCallSucceed();
	UFUNCTION(CustomThunk) static void DestroyClassVarProxy();

	UFUNCTION(CustomThunk) static void PredictsGetVarRef();
	UFUNCTION(CustomThunk) static void PredictsGetVarValue();

	UFUNCTION(CustomThunk) static void InstanceFunction(UObject* Object, FName MethodName);

	UFUNCTION(CustomThunk) static bool MakeOptionFromValue(UObject* property, int64 value); // FProperty hidden in UObject pointer
	UFUNCTION(CustomThunk) static int64 MakeUnsetOption();
	UFUNCTION(CustomThunk) static bool IsOptionSet(int64 option); // int64 is a placeholder type for the actual value type
	UFUNCTION(CustomThunk) static int64 GetOptionValue(int64 option); // int64 is a placeholder type for the actual value type
	UFUNCTION(CustomThunk) static int64 ReplaceOptionValue(int64 ResultProperty, int64 Option, int64 Value);
	// A container copied element by element between the UE layout and the Verse one (SolarisReflectedConversion). The
	// source property arrives as EX_PropertyConst and its value is evaluated inline. The destination is a local of the
	// result's type: the result goes to the enclosing EX_Let or parameter when there is one, otherwise into that local,
	// so that a container thunk reading its operand by address finds it either way.
	UFUNCTION(CustomThunk) static int64 ConvertReflectedContainer(UObject* SourceProperty, int64 Destination, int64 Source); // FProperty hidden in UObject pointer; the int64s stand for the two layouts

	UFUNCTION(CustomThunk) static bool ReferenceIsValid(int64 reference);
	UFUNCTION(CustomThunk) static int64 Addressof(int64 value);
	UFUNCTION(CustomThunk) static int64 Dereference(int64 reference);
	UFUNCTION(CustomThunk) static void ResetStruct(int64 value); // Destroys and reinitializes a struct local in place; int64 stands in for the struct type

	UFUNCTION(CustomThunk) static int64 Validate(int64 Property, int64 Value); // Passes through the value, and checks for validity based on the associated property
	
	// Call all the $Block functions in sequence for dynamic archetypes
	UFUNCTION(CustomThunk) static void CallBlockFunctions(UObject* Object, UVerseClass* AncestorType);

	UFUNCTION(CustomThunk) static void DebugReportFunction(const FString FunctionName, const FString Qualifier);
	DECLARE_FUNCTION(execDebugReportFunction);

	UFUNCTION(CustomThunk) static bool CheckFunctionReportCVar();
	DECLARE_FUNCTION(execCheckFunctionReportCVar);

	DECLARE_FUNCTION(execIsNonNullObject);
	DECLARE_FUNCTION(execHasInterface);
	DECLARE_FUNCTION(execDynamicCastClassOrInterfaceType);
	DECLARE_FUNCTION(execCallFunction);
	DECLARE_FUNCTION(execCallFinalFunctionWithContext);
	DECLARE_FUNCTION(execCallVerseFunctionWithContext);

	DECLARE_FUNCTION(execMakeClassVarProxy);
	DECLARE_FUNCTION(execAccessStructMemberViaClassVarProxy);
	DECLARE_FUNCTION(execWriteClassVar);
	DECLARE_FUNCTION(execCallClassVarProxyGetter);
	DECLARE_FUNCTION(execCallClassVarProxySetter);
	DECLARE_FUNCTION(execUnsafeCast);
	DECLARE_FUNCTION(execDidClassVarProxyCallSucceed);
	DECLARE_FUNCTION(execDestroyClassVarProxy);

	DECLARE_FUNCTION(execPredictsGetVarRef);
	DECLARE_FUNCTION(execPredictsGetVarValue);

	DECLARE_FUNCTION(execInstanceFunction);

	DECLARE_FUNCTION(execMakeOptionFromValue);
	DECLARE_FUNCTION(execMakeUnsetOption);
	DECLARE_FUNCTION(execIsOptionSet);
	DECLARE_FUNCTION(execGetOptionValue);
	DECLARE_FUNCTION(execReplaceOptionValue);
	DECLARE_FUNCTION(execConvertReflectedContainer);

	DECLARE_FUNCTION(execReferenceIsValid);
	DECLARE_FUNCTION(execAddressof);
	DECLARE_FUNCTION(execDereference);
	DECLARE_FUNCTION(execResetStruct);

	DECLARE_FUNCTION(execValidate);

	DECLARE_FUNCTION(execCallBlockFunctions);

	DECLARE_FUNCTION(execUnboundFunction);

	UFUNCTION(CustomThunk) static void InstantiateObject(UClass* Class, int64 InstancingGraph);
	DECLARE_FUNCTION(execInstantiateObject);

	UFUNCTION(CustomThunk) static void AddPropertyToSubobjectExclusionList(int64 InstancingGraph, int64 Property);
	DECLARE_FUNCTION(execAddPropertyToSubobjectExclusionList);

	UFUNCTION(CustomThunk) static bool ObjectHasNoFlags(UObject* Object, int Flags);
	DECLARE_FUNCTION(execObjectHasNoFlags);

	UFUNCTION()
	static UObject* GetCurrentlyInstantiatedObject();

	/** What a reflected call passes for a hidden WorldContext parameter: the active content scope's world context, null without a scope. */
	UFUNCTION()
	static UObject* GetWorldContext();

	UFUNCTION()
	static void CheckAllocateVar(FName PropertyName);

	UFUNCTION(CustomThunk) static void CheckNativeInitializerConflict(UObject* Self, int64 DataMemberProperty);
	DECLARE_FUNCTION(execCheckNativeInitializerConflict);

private:
	static bool ValidateInternal(FProperty* Property, const void* Data);
};



/**
 * How a value crosses between the Verse layout and the UE layout of a reflected property. Verse has a single `int`
 * (int64), a single `float` (double), its own `string`, and stores an enum value in a byte; so int32, int8, uint8,
 * float, FString and enums with an int32 or int64 storage are converted in and out, and a container of such
 * elements, an option over an object, or a set (a Verse map of its elements to the empty tuple) is copied element by
 * element. Everything else has the same layout on both sides, the storage types among them (VerseScriptReflection.cpp):
 * an FName is a `name`, an FText a `text`, a soft pointer a `soft_object_reference`, each a Verse struct laid out as the
 * value, so an element of one is copied, not converted, when its container is. So is a nullable object reference, which
 * Verse sees as `?t`: the Verse option of an object is one pointer, null when unset, the engine's own layout for `T*`.
 * One table, indexed by the UE property
 * class, names each way's USolarisUtilLibrary::Convert* function: the UFunction the code generator wraps a crossing in,
 * and its C++ body for ConvertValue to apply to the elements of a container at run time.
 */
class FSolarisReflectedTypeConversions
{
public:
	/**
	 * One conversion between the UE layout and the Verse layout: the USolarisUtilLibrary::Convert* UFunction the
	 * bytecode calls, and the same conversion in C++. A container has no UFunction; Invoke converts its elements. Nor
	 * has an interface: the code generator converts one with the VM's own casts (FCodeGenerator::EmitConvertUEToVerse).
	 */
	struct FConversionFunc
	{
		using FunctionPtr = void (*)(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);

		UFunction* Function = nullptr;
		FunctionPtr Invoke = nullptr;
	};

	/** One row of the table: a UE property class, an optional refinement of it, and each way's conversion. */
	struct FEntry
	{
		FFieldClass* Class;
		bool (*Applies)(const FProperty*); // null: every property of the class
		FConversionFunc ToVerse;
		FConversionFunc FromVerse;

		bool IsContainer() const { return ToVerse.Function == nullptr; }
	};

	static const FSolarisReflectedTypeConversions& Get();

	/** The entry for the UE property's exact class, or null when it has the same layout on both sides. */
	const FEntry* FindEntry(const FProperty* Property) const;

	const FConversionFunc* FindConversionToVerse(const FProperty* Property) const;
	const FConversionFunc* FindConversionFromVerse(const FProperty* Property) const;

	/**
	 * Copies a value between the UE layout and the Verse layout of one property type. One of the two properties is the
	 * UE one; the Verse layout of every converted type has no entry, so the direction is read from whichever side has one.
	 */
	static void ConvertValue(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);

private:

	TArray<FEntry, TFixedAllocator<16>> Entries;

	FSolarisReflectedTypeConversions();

	// The C++ body of a USolarisUtilLibrary::Convert* UFunction as a conversion. The row already fixes the two types, so
	// the properties go unused; the second overload deduces them from the function pointer.
	template <auto Function>
	static void Apply(const FProperty*, void* Destination, const FProperty*, const void* Source)
	{
		Apply(Function, Destination, Source);
	}
	template <typename ResultType, typename ArgumentType>
	static void Apply(ResultType (*Function)(ArgumentType), void* Destination, const void* Source)
	{
		*static_cast<ResultType*>(Destination) = Function(*static_cast<const std::decay_t<ArgumentType>*>(Source));
	}

	// A container's elements convert one by one, each through ConvertValue.
	static void ConvertArray(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);
	static void ConvertMap(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);
	static void ConvertOptional(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);
	static void ConvertSet(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);
	// A TScriptInterface is the object and its interface pointer; the Verse side is the object alone.
	static void ConvertInterfaceToObject(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);
	static void ConvertObjectToInterface(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress);
};

#endif // WITH_VERSE_BPVM
