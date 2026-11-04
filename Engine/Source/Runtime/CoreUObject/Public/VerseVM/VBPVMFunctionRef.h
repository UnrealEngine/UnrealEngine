// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"
#include "Serialization/StructuredArchiveSlots.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMVerseClass.h"

struct FObjectInstancingGraph;

//
// A Verse function value as BPVM represents it: the object the function is bound to, plus the
// mangled name of a UFunction on that object's class.
//
// VerseNative's FVerseFunction derives from this and adds the machinery to call one.
// FVerseFunctionProperty is declared over this type, so anything it describes must keep this layout.
//
struct FVerseFunctionRef
{
	FVerseFunctionRef() = default;
	FVerseFunctionRef(const FVerseFunctionRef&) = default;

	FVerseFunctionRef(UObject* InContext, const FName& InFunction)
		: SelfObject(InContext)
		, FunctionName(InFunction)
	{
	}

	FVerseFunctionRef& operator=(FVerseFunctionRef Right)
	{
		Swap(Right);
		return *this;
	}

	~FVerseFunctionRef()
	{
		SelfObject = nullptr;
		FunctionName = NAME_None;
	}

	void Swap(FVerseFunctionRef& Right)
	{
		::Swap(SelfObject, Right.SelfObject);
		::Swap(FunctionName, Right.FunctionName);
	}

	friend bool operator==(const FVerseFunctionRef& Left, const FVerseFunctionRef& Right)
	{
		return Left.SelfObject == Right.SelfObject && Left.FunctionName == Right.FunctionName;
	}

	friend uint32 GetTypeHash(const FVerseFunctionRef& Other)
	{
		return HashCombine(GetTypeHash(Other.SelfObject), GetTypeHash(Other.FunctionName));
	}

	friend void operator<<(FStructuredArchiveSlot Slot, FVerseFunctionRef& Function)
	{
		FStructuredArchiveRecord Record = Slot.EnterRecord();
		Record << SA_VALUE(TEXT("Object"), Function.SelfObject);
		Record << SA_VALUE(TEXT("Function"), Function.FunctionName);
	}

	bool IsValid() const
	{
		return static_cast<bool>(FindFunction());
	}

	// Resolves the pair to the UFunction it names, rewriting FunctionName to its mangled form if it
	// was stored unmangled. Returns nullptr for a pair that names nothing resolvable, which includes
	// a wholly empty pair.
	UFunction* FindFunction() const
	{
		if (!SelfObject || FunctionName.IsNone())
		{
			return nullptr;
		}
		if (UFunction* Function = SelfObject->FindFunction(FunctionName))
		{
			return Function;
		}
		if (UVerseClass* VerseClass = Cast<UVerseClass>(SelfObject->GetClass()))
		{
			FunctionName = VerseClass->GetFunctionMangledName(FunctionName);
		}
		if (FunctionName.IsNone())
		{
			return nullptr;
		}
		return SelfObject->FindFunction(FunctionName);
	}

	// Looks the name up on the class, then its mangled form if the class is a UVerseClass.
	static UFunction* FindFunction(UClass* Class, FName InFunctionName)
	{
		if (UFunction* Function = Class->FindFunctionByName(InFunctionName))
		{
			return Function;
		}
		if (UVerseClass* VerseClass = Cast<UVerseClass>(Class))
		{
			const FName MangledName = VerseClass->GetFunctionMangledName(InFunctionName);
			if (!MangledName.IsNone())
			{
				return Class->FindFunctionByName(MangledName);
			}
		}
		return nullptr;
	}

	COREUOBJECT_API void InstanceSubobjects(FVerseFunctionRef const* DefaultFunction, TNotNull<UObject*> Owner, FObjectInstancingGraph* InstanceGraph);

	COREUOBJECT_API bool CanBeCalledFromPredicts() const;

	// Walks the chain of coercion wrappers back to the name the function was originally declared
	// under. Returns the current name for a function that is not a coercion.
	COREUOBJECT_API FName CoercedOriginalFunctionName() const;

	void AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(SelfObject);
	}

	UObject* GetUObject() const
	{
		return SelfObject;
	}

	TObjectPtr<UObject>& GetUObjectPtr()
	{
		return SelfObject;
	}

	FName GetFunctionName() const
	{
		return FunctionName;
	}

	FName GetUFunctionName() const
	{
		return FunctionName;
	}

	TObjectPtr<UObject> SelfObject;

	// FindFunction rewrites this in place when it resolves an unmangled name, so a pair can carry
	// either form until something looks the function up.
	mutable FName FunctionName{NAME_None};
};

// Needs to be declared to support compilation by VC in non-standards-compliant mode.
// See https://docs.microsoft.com/en-us/cpp/build/reference/permissive-standards-conformance
uint32 GetTypeHash(const FVerseFunctionRef&);

Expose_TNameOf(FVerseFunctionRef)
