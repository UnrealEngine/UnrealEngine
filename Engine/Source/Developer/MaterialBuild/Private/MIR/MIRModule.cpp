// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MIR/MIRModule.h"
#include "Containers/UnrealString.h"
#include "MIR/MIRValues.h"
#include "MIR/MIRTypes.h"

#if WITH_EDITOR

DEFINE_LOG_CATEGORY(LogMIR);

namespace MIR
{

FModule::FModule()
: MyUserData{ Allocator }
{
}

FModule::~FModule()
{
	Empty();
}

void FModule::Empty()
{
	UniformTables.Empty();
	FunctionHLSLs.Empty();
	FunctionGraphs.Empty();
	NumAllocatedFunctionIds = 0;
	InternedStrings.Empty();
	TupleTypes.Empty();
	EntryPoints.Empty();
	AnalyzedEntryPointsMask = 0;
	Values.Empty();
	MyUserData.Empty();
	Allocator.Flush();
}

int32 FModule::AddEntryPoint(FStringView Name, MIR::EStage Stage, int32 NumOutputsHint)
{
	uint32 Index = EntryPoints.Num();

	EntryPoints.Push({
		.Name = InternString(Name),
		.Stage = Stage,
		.RootBlock = {},
	});

	EntryPoints.Last().Outputs.Reserve(NumOutputsHint);

	return Index;
}

FUniformTableId FModule::AddUniformTable(const FUniformTableSettings& Settings)
{
	UniformTables.Push({ .Settings = Settings });
	return { UniformTables.Num() - 1 };
}

FStringView FModule::InternString(FStringView InString)
{
	// Precompute the hash first, to be used in both finding and inserting the string into the set of interned strings
	const uint32 KeyHash = FInternedStringKeyFuncs::GetKeyHash(InString);

	// Look for the string in the set of interned strings first, and return existing if found.
	const FStringView* ExistingString = InternedStrings.FindByHash(KeyHash, InString);
	if (ExistingString)
	{
		return *ExistingString;
	}

	// Copy the string into the module's memory.
	const FStringView View = MyUserData.NewString(InString);

	// Add the new string into the set of interned strings so future fetches of this string will result in the same unique string
	InternedStrings.AddByHash(KeyHash, View);

	return View;
}

TConstArrayView<FType> FModule::FTupleTypeKeyFuncs::GetSetKey(const FTupleType* TupleType)
{
	return TupleType->Elements;
}

bool FModule::FTupleTypeKeyFuncs::Matches(TConstArrayView<FType> A, TConstArrayView<FType> B)
{
	if (A.Num() != B.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < A.Num(); ++Index)
	{
		if (A[Index] != B[Index])
		{
			return false;
		}
	}
	return true;
}

uint32 FModule::FTupleTypeKeyFuncs::GetKeyHash(TConstArrayView<FType> Key)
{
	uint32 Hash = ::GetTypeHash(Key.Num());
	for (const FType& Element : Key)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Element));
	}
	return Hash;
}

const FTupleType* FModule::FindOrAddTupleType(TConstArrayView<FType> Elements)
{
	const uint32 KeyHash = FTupleTypeKeyFuncs::GetKeyHash(Elements);
	if (const FTupleType* const* Existing = TupleTypes.FindByHash(KeyHash, Elements))
	{
		return *Existing;
	}

	for (const FType& Element : Elements)
	{
		checkf(Element.IsStorable() && !(Element.IsPrimitive() && Element.GetPrimitive().IsColumnVector()), TEXT("Tuple elements must be storable and not column vectors, got '%s'."), *Element.GetSpelling());
	}

	// The descriptor and its elements live in the module allocator, as FType is trivially destructible.
	FType* StoredElements = reinterpret_cast<FType*>(Allocator.PushBytes(sizeof(FType) * Elements.Num(), alignof(FType)));
	FMemory::Memcpy(StoredElements, Elements.GetData(), sizeof(FType) * Elements.Num());

	int32* FirstLeafComponents = reinterpret_cast<int32*>(Allocator.PushBytes(sizeof(int32) * Elements.Num(), alignof(int32)));
	FTupleType* TupleType = new (Allocator.PushBytes(sizeof(FTupleType), alignof(FTupleType))) FTupleType{
		.Elements = TConstArrayView<FType>{ StoredElements, Elements.Num() },
		.FirstLeafComponents = TConstArrayView<int32>{ FirstLeafComponents, Elements.Num() },
	};

	// Lay out the leaf components of the elements in order, nested aggregates and tuples contributing their own leaf
	// components.
	for (int32 Index = 0; Index < Elements.Num(); ++Index)
	{
		FirstLeafComponents[Index] = TupleType->NumLeafComponents;
		TupleType->NumLeafComponents += TupleType->GetElementNumLeafComponents(Index);
	}
	checkf(TupleType->NumLeafComponents <= MaxLeafComponentsPerValue, TEXT("Tuple type has %d leaf components, more than the %d a component mask holds."), TupleType->NumLeafComponents, MaxLeafComponentsPerValue);
	TupleTypes.AddByHash(KeyHash, TupleType);
	return TupleType;
}

void FModule::AddFunctionHLSL(const MIR::FFunctionHLSL* Function)
{
	FunctionHLSLs.Add(Function);
}

void FModule::AddFunctionGraph(MIR::FFunctionGraph const* InFunction)
{
	FunctionGraphs.Add(InFunction);
}

uint16 FModule::AllocateFunctionUniqueId()
{
	check(NumAllocatedFunctionIds < MAX_uint16);
	return ++NumAllocatedFunctionIds;
}


} // namespace MIR

#endif // #if WITH_EDITOR
