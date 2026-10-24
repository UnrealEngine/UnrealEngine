// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"

class FLifetimeProperty;

namespace UE::CoreUObject::Private
{

////////////////////////////////////////////////////////////////////////////////////////////////////

// Function pointer types for partial lifecycle
using FPartialConstructorFunc = void(void* PartialMemory);
using FPartialDestructorFunc = void(void* PartialMemory);
using FPartialBeginDestroyFunc = void(void* PartialMemory);
using FPartialGetLifetimeReplicatedPropsFunc = void(void* PartialMemory, TArray<FLifetimeProperty>& OutLifetimeProps);

////////////////////////////////////////////////////////////////////////////////////////////////////

// Partial registration node (intrusive linked list). This is on purpose not in namespace in order to keep codegen files small (less text)
struct FPartialClass
{
	const TCHAR* Name = nullptr;
	int32 Size = 0;
	int32 Alignment = 0;

#if UE_WITH_CONSTINIT_UOBJECT
	UClass* Class = nullptr;
	FProperty* FirstProperty = nullptr;
	UField* FirstChild = nullptr;
	UField* EndChild = nullptr; // This is the first field _after_ the fields owned by this partial
#else
	UClass* (*Class)(ETypeConstructPhase) = nullptr;
	const UECodeGen_Private::FPropertyParamsBase* const* Properties = nullptr;
	int32 NumProperties = 0;

	UFunction* (**FunctionConstructors)(ETypeConstructPhase) = nullptr;  // Array of function construction function pointers (for UFunction creation)
	int32 NumFunctions = 0;
	const void* NativeFunctions = nullptr;  // Array of FClassNativeFunction (for native binding registration). Events without a native implementation have none
	int32 NumNativeFunctions = 0;
#endif

	// Interfaces implemented by the partial struct. Offsets are relative to the start of the partial
#if UE_WITH_CONSTINIT_UOBJECT
	UE::CodeGen::ConstInit::FClassImplementedInterface* Interfaces = nullptr; // Not const since the class pointers are fixed up in non-monolithic builds
#else
	const UECodeGen_Private::FImplementedInterfaceParams* Interfaces = nullptr;
#endif
	int32 NumInterfaces = 0;

	int32* PartialOffsetPtr = nullptr; // Pointer to the native partial struct's static PartialOffset member (for fast access when calling GetPartial<Type>())

	// The partial derives from a partial of a base class and is constructed in its place in objects of the owner class.
	// It shares the base partial's memory and PartialOffset member, so it can't add data members of its own.
	bool bOverridesBasePartial = false;

	FPartialConstructorFunc* Constructor = nullptr;
	FPartialBeginDestroyFunc* BeginDestroy = nullptr;
	FPartialDestructorFunc* Destructor = nullptr; // Null for trivially destructible partials
	FPartialGetLifetimeReplicatedPropsFunc* GetLifetimeReplicatedProps = nullptr;

	// Runtime-assigned offset from start of partial region (in bytes)
	// This is the offset from NativePropertiesSize to the start of this partial
	mutable int32 PartialOffset = MAX_int32;

	// Runtime-assigned base class partial that this partial is constructed in place of (when bOverridesBasePartial is set)
	FPartialClass* OverriddenPartial = nullptr;

	// Runtime-assigned when a partial of a subclass overrides this partial, so objects of that subclass construct the override instead
	mutable bool bIsOverridden = false;

	// Intrusive linked list - next partial for the same class
	FPartialClass* NextPartial = nullptr;

	// This call will link in the partial into the class (sorted by alignment/name)
	void LinkToClass(UClass& PartialClass);
};

////////////////////////////////////////////////////////////////////////////////////////////////////

// Run the constructors for partial classes associated with this object/class.
// Does not do anything with properties added by the partials as those are in the list owned by the extended class
// Callers check Class.HasPartials() first so that classes without partials don't pay for the call
void ConstructPartials(const UClass& Class, UObject* Obj);
void BeginDestroyPartials(const UClass& Class, UObject* Obj);
// UNIMPLEMENTED: IsReadyForFinishDestroy/FinishDestroy
void DestructPartials(const UClass& Class, UObject* Obj);
void CallPartialsGetLifetimeReplicatedProps(const UClass& Class, UObject* Obj, TArray<FLifetimeProperty>& OutLifetimeProps);

// Append the interfaces implemented by the class's own partials to Class.Interfaces, offset by the partial location.
// Must run after the partials have been laid out and before anything looks up functions on the class.
void AddPartialInterfaces(UClass& Class);

////////////////////////////////////////////////////////////////////////////////////////////////////

} // UE::CoreUObject::Private