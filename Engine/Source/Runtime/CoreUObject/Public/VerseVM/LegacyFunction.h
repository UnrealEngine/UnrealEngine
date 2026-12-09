// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Misc/NotNull.h"
#include "Serialization/StructuredArchiveSlots.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMVerseClass.h"

struct FObjectInstancingGraph;

namespace Verse
{
// A Verse function value as stored in uncooked assets (and the BPVM and editor builds at runtime).
// A pair of the receiver UObject and the mangled name of a UFunction in its UClass.
//
// Under BPVM, FVerseFunction wraps this type.
// FVerseFunctionProperty exposes this type to UObject reflection.
struct FLegacyFunction
{
	FLegacyFunction() = default;
	FLegacyFunction(const FLegacyFunction&) = default;

	FLegacyFunction(UObject* InContext, const FName& InFunction)
		: SelfObject(InContext)
		, FunctionName(InFunction)
	{
	}

	FLegacyFunction& operator=(FLegacyFunction Right)
	{
		Swap(Right);
		return *this;
	}

	~FLegacyFunction()
	{
		SelfObject = nullptr;
		FunctionName = NAME_None;
	}

	void Swap(FLegacyFunction& Right)
	{
		::Swap(SelfObject, Right.SelfObject);
		::Swap(FunctionName, Right.FunctionName);
	}

	friend bool operator==(const FLegacyFunction& Left, const FLegacyFunction& Right)
	{
		return Left.SelfObject == Right.SelfObject && Left.FunctionName == Right.FunctionName;
	}

	friend uint32 GetTypeHash(const FLegacyFunction& Other)
	{
		return HashCombine(GetTypeHash(Other.SelfObject), GetTypeHash(Other.FunctionName));
	}

	friend void operator<<(FStructuredArchiveSlot Slot, FLegacyFunction& Function)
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

	COREUOBJECT_API void InstanceSubobjects(FLegacyFunction const* DefaultFunction, TNotNull<UObject*> Owner, FObjectInstancingGraph* InstanceGraph);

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

	FName GetFunctionName() const
	{
		return FunctionName;
	}

	FName GetUFunctionName() const
	{
		return FunctionName;
	}

	COREUOBJECT_API void AppendDiagnosticString(FUtf8StringBuilderBase& Builder, uint32 RecursionDepth) const;

	TObjectPtr<UObject> SelfObject;

	// FindFunction rewrites this in place when it resolves an unmangled name, so a pair can carry
	// either form until something looks the function up.
	mutable FName FunctionName{NAME_None};
};

// Needs to be declared to support compilation by VC in non-standards-compliant mode.
// See https://docs.microsoft.com/en-us/cpp/build/reference/permissive-standards-conformance
uint32 GetTypeHash(const FLegacyFunction&);

} // namespace Verse

Expose_TNameOf(Verse::FLegacyFunction)
