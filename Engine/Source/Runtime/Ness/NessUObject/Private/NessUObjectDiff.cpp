// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectDiffInternal.h"
#include "NessInternalPrivateMemberPtr.h"
#include "NessRoundtripTest.h"
#include "NessSaveOverridableInternal.h"
#include "NessUObjectBindingsInternal.h"
#include "Algo/Transform.h"
#include "Containers/StringFwd.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/InstancedStructContainer.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/FastReferenceCollector.h"
#include "UObject/FieldPathProperty.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Object.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/Package.h"
#include "UObject/SparseDelegate.h"
#include "UObject/UnrealType.h"

// Temp hacks for non-intrusive prototype
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FFieldPath_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FFieldPath, ResolvedOwner,	TWeakObjectPtr<UStruct>);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FFieldPath, Path,			TArray<FName>);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FOverriddenPropertyNodeIdDiff_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FOverriddenPropertyNodeID, Object, TWeakObjectPtr<const UObject>);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FMulticastDelegate_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FMulticastScriptDelegate, InvocationList, FMulticastScriptDelegate::InvocationListType);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

namespace UE::Ness
{

template<uint64 Mask>
static bool HasAnyCastClassFlags(uint64 Flags)
{
	return (Mask & Flags) != 0;
}

static constexpr int32 AlwaysSanitizeNumber = 0xFFFFFFFF;

// Inspired by UObjectBaseUtility::GetPathName,
// Generate the object path name while purging NessRoundtrip and BP TRASH_ numbering schemes
static void GetSanitizedPathName(const UObject* Object, FStringBuilderBase& Out, int32 InstanceNumber, const UObject* StopOuter = nullptr)
{
	const UObject* Outer = Object->GetOuter();
	if (Outer && Outer != StopOuter)
	{
		GetSanitizedPathName(Outer, Out, InstanceNumber, StopOuter);

		// SUBOBJECT_DELIMITER_CHAR is used to indicate that this object's outer is not a UPackage
		if (Outer->GetClass() != UPackage::StaticClass() && Outer->GetOuter()->GetClass() == UPackage::StaticClass())
		{
			Out << SUBOBJECT_DELIMITER_CHAR;
		}
		else
		{
			Out << TEXT('.');
		}	
	}
	FName ObjectName = Object->GetFName();
	TStringBuilder<128> PlainName;
	ObjectName.GetDisplayNameEntry()->AppendNameToString(PlainName);
	const int32 Number = NAME_INTERNAL_TO_EXTERNAL(ObjectName.GetNumber());
	const bool bUsePlainName = InstanceNumber == AlwaysSanitizeNumber || InstanceNumber == Number;

	if (bUsePlainName)
	{
		ObjectName.GetDisplayNameEntry()->AppendNameToString(Out);
	}
	else
	{
		ObjectName.AppendString(Out);
	}
}

static FString GetSanitizedPathName(const UObject* Object, int32 InstanceNumber, const UObject* StopOuter = nullptr)
{
	if (Object)
	{
		TStringBuilder<256> Out;
		GetSanitizedPathName(Object, Out, InstanceNumber, StopOuter);
		return FString(FStringView(Out));
	}
	return {};
}

static FAnsiStringView ToString(EDiffObjectNodeType Type)
{
	FAnsiStringView Types[5] = { ("NotInA"), ("NotInB"), ("Class"), ("Object"), ("Property") };
	return Types[(uint8)Type];
}

// Slow FName based IsChildOf implementation that does not require any dependencies
static bool IsChildOf(const UStruct* Struct, FName BaseName)
{
	for (const UStruct* It : Struct->GetSuperStructIterator())
	{
		if (It->GetFName() == BaseName)
		{
			return true;
		}
	}
	return false;
}

static void AddDiff(FDiffObjectNode DiffNode, FDiffObjectContext& Ctx)
{
	Ctx.Diffs.Emplace(MoveTemp(DiffNode));
}

static bool ShouldIgnoreDiff(const FProperty* Property, const FDiffObjectFilter& Flt)
{
	const FName PropertyName = Property->GetFName();
	const UStruct* OwnerStruct = Property->GetOwnerStruct();

	// 1. Silence diffs for missing owner structs and unique runtime derived properties

	if (Flt.IgnoreStructs.Contains(OwnerStruct->GetFName()))
	{
		return true;
	}

	if (Flt.IgnorePropertiesForStructs.Contains(TPair<FName, FName>{ PropertyName, OwnerStruct->GetFName() }))
	{
		return true;
	}

	// 2. Silence diffs for unique runtime derived properties for some specific base classes

	if (const FName* BaseName = Flt.IgnorePropertiesForBases.Find(PropertyName))
	{
		return IsChildOf(OwnerStruct, *BaseName);
	}

	// 3. Silence diffs for missing structs in struct properties (inside containers)
	
	TArray<FName, TInlineAllocator<2>> StructNames;
	if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
	{
		StructNames.Add(StructProp->Struct->GetFName());
	}
	else if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
	{
		if (const FStructProperty* InnerProp = CastField<FStructProperty>(ArrayProp->Inner))
		{
			StructNames.Add(InnerProp->Struct->GetFName());
		}
	}
	else if (const FSetProperty* SetProp = CastField<FSetProperty>(Property))
	{
		if (const FStructProperty* ElementProp = CastField<FStructProperty>(SetProp->ElementProp))
		{
			StructNames.Add(ElementProp->Struct->GetFName());
		}
	}
	else if (const FMapProperty* MapProp = CastField<FMapProperty>(Property))
	{
		if (const FStructProperty* KeyProp = CastField<FStructProperty>(MapProp->GetKeyProperty()))
		{
			StructNames.Add(KeyProp->Struct->GetFName());
		}
		if (const FStructProperty* ValueProp = CastField<FStructProperty>(MapProp->GetValueProperty()))
		{
			StructNames.Add(ValueProp->Struct->GetFName());
		}
	}
	for (FName StructName : StructNames)
	{
		if (Flt.IgnoreStructs.Contains(StructName))
		{
			return true;
		}
	}

	return false;
}

static bool IgnoreDiff(const void* A, const void* B, const FProperty* Property, FDiffObjectContext& Ctx)
{
	if (ShouldIgnoreDiff(Property, Ctx.Filter))
	{
		// place breakpoint(s) here
		++Ctx.NumIgnoredDiffs;
		return true;
	}
	return false;
}

///////////////////////////////////////////////////////////////////////////////

bool DiffProperties(const void* A, const void* B, const FProperty* Property, FDiffObjectContext& Ctx);

bool DiffObjectReferences(const UObject* A, const UObject* B, FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (!A || !B)
	{
		// place breakpoint here
		const UClass* Class = A ? A->GetClass() : B->GetClass();
		AddDiff({ EDiffObjectNodeType::Object, A, B, Class }, Ctx);
		return true;
	}

	const UClass* Class = A->GetClass();

	bool bAlreadyInSet;
	Ctx.Visited.Add({A, B}, &bAlreadyInSet);
	if (bAlreadyInSet)
	{
		return false;
	}

	if (Class != B->GetClass())
	{
		// Treat dynamic (non-native) classes as equal if their sanitized paths are equal.
		if (Class->HasAnyClassFlags(CLASS_Native) ||
			B->GetClass()->HasAnyClassFlags(CLASS_Native) ||
			DiffObjectReferences(Class, B->GetClass(), Ctx))
		{
			AddDiff({ EDiffObjectNodeType::Class, A, B, Class }, Ctx);
			return true;
		}
	}

	const UPackage* TransientPackage = GetTransientPackage();
	const bool bBothTransient = A->GetPackage() == TransientPackage && B->GetPackage() == TransientPackage;

	TStringBuilder<256> PathA;
	TStringBuilder<256> PathB;
	GetSanitizedPathName(A, PathA, bBothTransient ? AlwaysSanitizeNumber : Ctx.InstanceNumberA, nullptr);
	GetSanitizedPathName(B, PathB, bBothTransient ? AlwaysSanitizeNumber : Ctx.InstanceNumberB, nullptr);
	bool bDiff = FStringView(PathA) != FStringView(PathB);
	if (bDiff)
	{
		// place breakpoint here
		AddDiff({ EDiffObjectNodeType::Object, A, B, Class }, Ctx);
	}
	return bDiff;
}

bool DiffConstStructView(const FConstStructView A, const FConstStructView B, FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (A.GetScriptStruct() != B.GetScriptStruct())
	{
		return true;
	}

	if (!A.GetScriptStruct())
	{
		return false;
	}

	return DiffStructs(A.GetMemory(), B.GetMemory(), A.GetScriptStruct(), Ctx);
}

bool DiffInstancedStructs(const FInstancedStruct* A, const FInstancedStruct* B, const FStructProperty* Property, FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (!A || !B)
	{
		return true;
	}

	if (DiffConstStructView(FConstStructView(*A), FConstStructView(*B), Ctx))
	{
		return true;
	}
	
	return false;
}

bool DiffInstancedStructContainer(const FInstancedStructContainer* A, const FInstancedStructContainer* B, const FStructProperty* Property, FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (!A || !B)
	{
		return true;
	}

	if (A->Num() != B->Num())
	{
		return true;
	}

	for (int32 Index = 0; Index < A->Num(); ++Index)
	{
		if (DiffConstStructView((*A)[Index], (*B)[Index], Ctx))
		{
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property, static_cast<uint64>(Index) }, Ctx);
			return true;
		}
	}

	return false;
}

bool DiffInstancedPropertyBag(const FInstancedPropertyBag* A, const FInstancedPropertyBag* B, const FStructProperty* Property, FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (!A || !B)
	{
		return true;
	}

	if (DiffConstStructView(A->GetValue(), B->GetValue(), Ctx))
	{
		return true;
	}

	return false;
}

bool DiffSoftObjectPaths(const FSoftObjectPath* A, const FSoftObjectPath* B, const FStructProperty* Property, FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (!A || !B)
	{
		return true;
	}

	bool bDiff;
	bool bIsInA = A->GetLongPackageFName() == Ctx.RootA->GetFName();
	bool bIsInB = B->GetLongPackageFName() == Ctx.RootB->GetFName();
	if (bIsInA & bIsInB)
	{
		bDiff = A->GetAssetFName() != B->GetAssetFName() || A->GetSubPathUtf8String() != B->GetSubPathUtf8String();
	}
	else if (bIsInA | bIsInB)
	{
		bDiff = true;
	}
	else
	{
		bDiff = *A != *B;
	}
	return bDiff;
}

bool DiffObjects(const UObject* A, const UObject* B, FDiffObjectContext& Ctx)
{
	if (A == B)
	{
		return false;
	}

	if (!A || !B)
	{
		const UClass* Class = A ? A->GetClass() : B->GetClass();
		AddDiff({ EDiffObjectNodeType::Object, A, B, Class }, Ctx);
		return true;
	}

	const UClass* Class = A->GetClass();

	if (Class != B->GetClass())
	{
		// Treat dynamic (non-native) classes as equal if their properties are equal.
		if (Class->HasAnyClassFlags(CLASS_Native) ||
			B->GetClass()->HasAnyClassFlags(CLASS_Native) ||
			DiffObjectReferences(Class, B->GetClass(), Ctx) ||
			DiffStructs(Class, B->GetClass(), Class->GetClass(), Ctx)
		)
		{
			AddDiff({ EDiffObjectNodeType::Class, A, B, Class }, Ctx);
			return true;
		}
	}

	if (DiffStructs(A, B, Class, Ctx))
	{
		AddDiff({ EDiffObjectNodeType::Object, A, B, Class }, Ctx);
		return true;
	}

	return false;
}

TMap<UScriptStruct*, FDiffStructFunction> CreateCustomDiffStructFunctions(const TMap<UScriptStruct*, FDiffStructFunction>& DiffStructFunctions)
{
	TMap<UScriptStruct*, FDiffStructFunction> Mapping;
	auto AddFunction = [&Mapping]<typename T>(bool(*TypedDiffStructFunction)(const T*, const T*, const FStructProperty*, FDiffObjectContext&))
	{
		Mapping.Add(TBaseStructure<T>::Get(),
					[TypedDiffStructFunction](const void* A, const void* B, const FStructProperty* Property, FDiffObjectContext& Ctx)
					{
						return TypedDiffStructFunction(static_cast<const T*>(A), static_cast<const T*>(B), Property, Ctx);
					});
	};
	AddFunction(&DiffSoftObjectPaths);
	AddFunction(&DiffInstancedStructs);
	AddFunction(&DiffInstancedStructContainer);
	AddFunction(&DiffInstancedPropertyBag);
	Mapping.Append(DiffStructFunctions);
	
	return Mapping;
}

FDiffObjectContext CreateDefaultDiffObjectContext(const UObject* RootA, const UObject* RootB, const FDiffObjectFilter& Filter, const TMap<UScriptStruct*, FDiffStructFunction>& DiffStructFunctions, int32 InstanceNumberA, int32 InstanceNumberB)
{
	return FDiffObjectContext { RootA, RootB, Filter, CreateCustomDiffStructFunctions(DiffStructFunctions), InstanceNumberA, InstanceNumberB };
}

bool DiffStructProperties(const void* A, const void* B, const FStructProperty* Property, FDiffObjectContext& Ctx)
{
	const UScriptStruct* ScriptStruct = Property->Struct;
	if (const FDiffStructFunction* DiffStructFunction = Ctx.DiffStructFunctions.Find(ScriptStruct))
	{
		if ((*DiffStructFunction)(A, B, Property, Ctx))
		{
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
			return true;
		}

		return false;
	}

	// see ScriptStruct->CompareScriptStruct(A, B, /*PortFlags*/ 0);
	if (ScriptStruct->StructFlags & STRUCT_IdenticalNative)
	{
		if (Ctx.Filter.BypassNativeIdenticalStructs.Contains(ScriptStruct->GetFName()))
		{
			; // fall through to default struct diffing doing one property at a time
		}
		else
		{
			bool bResult;
			if (ScriptStruct->GetCppStructOps()->Identical(A, B, /*PortFlags*/0, bResult))
			{
				if (!bResult)
				{
					if (IgnoreDiff(A, B, Property, Ctx))
					{
						return false;
					}
					AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
				}
				return !bResult;
			}
		}
	}
	if (DiffStructs(A, B, ScriptStruct, Ctx))
	{
		if (IgnoreDiff(A, B, Property, Ctx))
		{
			Ctx.Diffs.Reset();
			return false;
		}

		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}
	return false;
}

bool DiffObjectProperties(const void* A, const void* B, const FObjectPropertyBase* Property, FDiffObjectContext& Ctx)
{
	const UObject* ValueA = Property->GetObjectPropertyValue(A);
	const UObject* ValueB = Property->GetObjectPropertyValue(B);
	if (DiffObjectReferences(ValueA, ValueB, Ctx))
	{
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}
	return false;
}

bool DiffArrayProperties(const void* A, const void* B, const FArrayProperty* Property, FDiffObjectContext& Ctx)
{
	FScriptArrayHelper ArrayA(Property, A);
	FScriptArrayHelper ArrayB(Property, B);

	if (ArrayA.Num() != ArrayB.Num())
	{
		if (IgnoreDiff(A, B, Property, Ctx))
		{
			return false;
		}
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}

	for (int32 I = 0; I < ArrayA.Num(); I++)
	{
		const void* ValueA = ArrayA.GetRawPtr(I);
		const void* ValueB = ArrayB.GetRawPtr(I);
		if (DiffProperties(ValueA, ValueB, Property->Inner, Ctx))
		{
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property, static_cast<uint64>(I) }, Ctx);
			return true;
		}
	}

	return false;
}

// Match container elements one-to-one using diff semantics rather than value type hash/equality.
// Note: O(N^2), but in reality it will mostly be N.
class FUnorderedElementMatcher
{
public:
	FUnorderedElementMatcher(FDiffObjectContext& InContext, int32 NumElements)
	: Context(InContext)
	, ProbeContext{InContext.RootA, InContext.RootB, InContext.Filter, InContext.DiffStructFunctions,
		InContext.InstanceNumberA, InContext.InstanceNumberB, InContext.SkippedObjects}
	{
		UnmatchedIndices.Reserve(NumElements);
	}

	void AddElement(int32 InternalIndex)
	{
		UnmatchedIndices.Add(InternalIndex);
	}

	// Consumes and returns the internal index of a matching element, or INDEX_NONE if missing
	int32 ConsumeElement(TFunctionRef<bool(int32, FDiffObjectContext&)> Matches)
	{
		for (int32 Index = 0; Index < UnmatchedIndices.Num(); ++Index)
		{
			ProbeContext.Visited.Reset();
			ProbeContext.Diffs.Reset();
			ProbeContext.OverrideDiffs.Reset();
			ProbeContext.NumIgnoredDiffs = 0;
			ProbeContext.PortFlags = Context.PortFlags;
			const int32 InternalIndex = UnmatchedIndices[Index];
			if (Matches(InternalIndex, ProbeContext))
			{
				Context.NumIgnoredDiffs += ProbeContext.NumIgnoredDiffs;
				UnmatchedIndices.RemoveAt(Index);
				return InternalIndex;
			}
		}
		return INDEX_NONE;
	}

private:
	FDiffObjectContext& Context;
	FDiffObjectContext ProbeContext;
	TArray<int32> UnmatchedIndices;
};

static bool DiffSemanticSet(const void* A, const void* B, const FSetProperty* Property, FDiffObjectContext& Ctx)
{
	FScriptSetHelper SetA(Property, A);
	FScriptSetHelper SetB(Property, B);
	FUnorderedElementMatcher Matcher(Ctx, SetB.Num());
	for (FScriptSetHelper::FIterator ItB(SetB); ItB; ++ItB)
	{
		Matcher.AddElement(ItB.GetInternalIndex());
	}

	uint64 IdxA = 0;
	for (FScriptSetHelper::FIterator ItA(SetA); ItA; ++ItA, ++IdxA)
	{
		const void* ValueA = SetA.GetElementPtr(ItA);
		const int32 IndexB = Matcher.ConsumeElement([&](int32 Candidate, FDiffObjectContext& ProbeContext)
		{
			return !DiffProperties(ValueA, SetB.GetElementPtr(Candidate), Property->ElementProp, ProbeContext);
		});
		if (IndexB == INDEX_NONE)
		{
			if (IgnoreDiff(A, B, Property, Ctx))
			{
				return false;
			}
			// Diff against the first element to report a property path to the mismatching leaf
			DiffProperties(ValueA, SetB.GetElementPtr(FScriptSetHelper::FIterator(SetB)), Property->ElementProp, Ctx);
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property, IdxA }, Ctx);
			return true;
		}
	}
	return false;
}

static bool CanUseValueTypeHash(const FProperty* Property, const FDiffObjectContext& Ctx)
{
	return HasAnyCastClassFlags<CASTCLASS_FNumericProperty | CASTCLASS_FBoolProperty |
		CASTCLASS_FEnumProperty | CASTCLASS_FNameProperty | CASTCLASS_FStrProperty>(Property->GetCastFlags()) &&
		Property->HasAnyPropertyFlags(CPF_HasGetValueTypeHash) &&
		!ShouldIgnoreDiff(Property, Ctx.Filter);
}

bool DiffSetProperties(const void* A, const void* B, const FSetProperty* Property, FDiffObjectContext& Ctx)
{
	FScriptSetHelper SetA(Property, A);
	FScriptSetHelper SetB(Property, B);
	if (SetA.Num() != SetB.Num())
	{
		if (IgnoreDiff(A, B, Property, Ctx))
		{
			return false;
		}
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}

	if (!CanUseValueTypeHash(Property->ElementProp, Ctx))
	{
		return DiffSemanticSet(A, B, Property, Ctx);
	}

	uint64 IdxA = 0;
	for (FScriptSetHelper::FIterator ItA(SetA); ItA; ++ItA, ++IdxA)
	{
		const void* ValueA = SetA.GetElementPtr(ItA);
		if (SetB.FindElementIndexFromHash(ValueA) == INDEX_NONE)
		{
			if (IgnoreDiff(A, B, Property, Ctx))
			{
				return false;
			}
			// Diff against the first valid element to report the mismatching leaf.
			DiffProperties(ValueA, SetB.GetElementPtr(FScriptSetHelper::FIterator(SetB)), Property->ElementProp, Ctx);
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property, IdxA }, Ctx);
			return true;
		}
	}
	return false;
}

// Match complete entries: semantic equality can collapse multiple distinct native keys.
static bool DiffSemanticMap(const void* A, const void* B, const FMapProperty* Property, FDiffObjectContext& Ctx)
{
	FScriptMapHelper MapA(Property, A);
	FScriptMapHelper MapB(Property, B);
	FUnorderedElementMatcher Matcher(Ctx, MapB.Num());
	for (FScriptMapHelper::FIterator ItB(MapB); ItB; ++ItB)
	{
		Matcher.AddElement(ItB.GetInternalIndex());
	}

	uint64 Idx = 0;
	for (FScriptMapHelper::FIterator ItA(MapA); ItA; ++ItA, ++Idx)
	{
		int32 MatchingKeyIndex = INDEX_NONE;
		const int32 IndexB = Matcher.ConsumeElement([&](int32 Candidate, FDiffObjectContext& ProbeContext)
		{
			if (DiffProperties(MapA.GetKeyPtr(ItA), MapB.GetKeyPtr(Candidate), Property->KeyProp, ProbeContext))
			{
				return false;
			}
			MatchingKeyIndex = Candidate;
			return !DiffProperties(MapA.GetValuePtr(ItA), MapB.GetValuePtr(Candidate), Property->ValueProp, ProbeContext);
		});
		if (IndexB == INDEX_NONE)
		{
			if (IgnoreDiff(A, B, Property, Ctx))
			{
				return false;
			}
			if (MatchingKeyIndex != INDEX_NONE)
			{
				DiffProperties(MapA.GetValuePtr(ItA), MapB.GetValuePtr(MatchingKeyIndex), Property->ValueProp, Ctx);
			}
			else
			{
				// Diff against the first valid key to report a property path to the mismatching leaf
				DiffProperties(MapA.GetKeyPtr(ItA), MapB.GetKeyPtr(FScriptMapHelper::FIterator(MapB)), Property->KeyProp, Ctx);
			}
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property, Idx }, Ctx);
			return true;
		}
	}
	return false;
}

bool DiffMapProperties(const void* A, const void* B, const FMapProperty* Property, FDiffObjectContext& Ctx)
{
	FScriptMapHelper MapA(Property, A);
	FScriptMapHelper MapB(Property, B);
	if (MapA.Num() != MapB.Num())
	{
		if (IgnoreDiff(A, B, Property, Ctx))
		{
			return false;
		}
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}

	if (!CanUseValueTypeHash(Property->KeyProp, Ctx))
	{
		return DiffSemanticMap(A, B, Property, Ctx);
	}

	uint64 Idx = 0;
	for (FScriptMapHelper::FIterator ItA(MapA); ItA; ++ItA, ++Idx)
	{
		const void* KeyA = MapA.GetKeyPtr(ItA);
		const int32 IndexB = MapB.FindMapPairIndexFromHash(KeyA);
		if (IndexB == INDEX_NONE)
		{
			if (IgnoreDiff(A, B, Property, Ctx))
			{
				return false;
			}
			// Diff against the first valid key to report the mismatching leaf.
			DiffProperties(KeyA, MapB.GetKeyPtr(FScriptMapHelper::FIterator(MapB)), Property->KeyProp, Ctx);
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property, Idx }, Ctx);
			return true;
		}
		if (DiffProperties(MapA.GetValuePtr(ItA), MapB.GetValuePtr(IndexB), Property->ValueProp, Ctx))
		{
			if (IgnoreDiff(A, B, Property, Ctx))
			{
				Ctx.Diffs.Reset();
				return false;
			}
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property, Idx }, Ctx);
			return true;
		}
	}
	return false;
}

bool DiffInterfaceProperties(const void* A, const void* B, const FInterfaceProperty* Property, FDiffObjectContext& Ctx)
{
	const FScriptInterface* InterfaceA = (FScriptInterface*)A;
	const FScriptInterface* InterfaceB = (FScriptInterface*)B;
	const UObject* ObjectA = InterfaceA->GetObject();
	const UObject* ObjectB = InterfaceB->GetObject();
	if (DiffObjectReferences(ObjectA, ObjectB, Ctx))
	{
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}
	return false;
}

bool DiffDelegateProperties(const void* A, const void* B, const FDelegateProperty* Property, FDiffObjectContext& Ctx)
{
	const FScriptDelegate* DelegateA = (const FScriptDelegate*)A;
	const FScriptDelegate* DelegateB = (const FScriptDelegate*)B;
	if (DelegateA->GetFunctionName() != DelegateB->GetFunctionName() ||
		DiffObjectReferences(DelegateA->GetUObject(), DelegateB->GetUObject(), Ctx))
	{
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}
	return false;
}

bool DiffMulticastInvocationLists(const FMulticastScriptDelegate* A, const FMulticastScriptDelegate* B, const FProperty* Property, FDiffObjectContext& Ctx)
{
	using namespace FMulticastDelegate_Private;
	using FInvocationList = FMulticastScriptDelegate::InvocationListType;
	using FInvocation = FInvocationList::ElementType;
	const FInvocationList& ListA = (*A).*_InvocationList;
	const FInvocationList& ListB = (*B).*_InvocationList;

	if (ListA.Num() + ListB.Num() == 0)
	{
		return false;
	}

	const FInvocation* EndA = ListA.GetData() + ListA.Num();
	const FInvocation* EndB = ListB.GetData() + ListB.Num();
	for (const FInvocation* ItA = ListA.GetData(), *ItB = ListB.GetData(); true; ++ItA, ++ItB)
	{
		for (; ItA != EndA && ItA->IsCompactable(); ++ItA) {}
		for (; ItB != EndB && ItB->IsCompactable(); ++ItB) {}

		if (ItA == EndA || ItB == EndB)
		{
			if (ItA != EndA || ItB != EndB)
			{
				AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
				return true;
			}
			return false;
		}

		if (ItA->GetFunctionName() != ItB->GetFunctionName() ||
			DiffObjectReferences(ItA->GetUObject(), ItB->GetUObject(), Ctx))
		{
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
			return true;
		}
	}
}

bool DiffMulticastInlineDelegateProperties(const void* A, const void* B, const FMulticastInlineDelegateProperty* Property, FDiffObjectContext& Ctx)
{
	const FMulticastScriptDelegate* DelegateA = static_cast<const FMulticastScriptDelegate*>(A);
	const FMulticastScriptDelegate* DelegateB = static_cast<const FMulticastScriptDelegate*>(B);
	return DiffMulticastInvocationLists(DelegateA, DelegateB, Property, Ctx);
}

bool DiffMulticastSparseDelegateProperties(const void* A, const void* B, const FMulticastSparseDelegateProperty* Property, FDiffObjectContext& Ctx)
{
	const FMulticastScriptDelegate* DelegateA = Property->GetMulticastDelegate(A);
	const FMulticastScriptDelegate* DelegateB = Property->GetMulticastDelegate(B);
	if (DelegateA && DelegateB)
	{
		return DiffMulticastInvocationLists(DelegateA, DelegateB, Property, Ctx);
	}
	if (!!DelegateA != !!DelegateB)
	{
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}
	return false;
}

bool DiffFieldPathProperties(const void* A, const void* B, const FFieldPathProperty* Property, FDiffObjectContext& Ctx)
{
	using namespace FFieldPath_Private;
	const FFieldPath& ValueA = FFieldPathProperty::GetPropertyValue(A);
	const FFieldPath& ValueB = FFieldPathProperty::GetPropertyValue(B);
	if (ValueA.*_Path != ValueB.*_Path)
	{
		if (IgnoreDiff(A, B, Property, Ctx))
		{
			return false;
		}
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}

	const UObject* OwnerA = (ValueA.*_ResolvedOwner).Get();
	const UObject* OwnerB = (ValueB.*_ResolvedOwner).Get();
	if (DiffObjectReferences(OwnerA, OwnerB, Ctx))
	{
		AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
		return true;
	}
	return false;
}

bool DiffProperties(const void* A, const void* B, const FProperty* Property, FDiffObjectContext& Ctx)
{
	uint64 Flags = Property->GetCastFlags();

	if (HasAnyCastClassFlags<CASTCLASS_FStructProperty>(Flags))
	{
		if (DiffStructProperties(A, B, static_cast<const FStructProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FObjectPropertyBase>(Flags))
	{
		if (DiffObjectProperties(A, B, static_cast<const FObjectPropertyBase*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FArrayProperty>(Flags))
	{
		if (DiffArrayProperties(A, B, static_cast<const FArrayProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FSetProperty>(Flags))
	{
		if (DiffSetProperties(A, B, static_cast<const FSetProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FMapProperty>(Flags))
	{
		if (DiffMapProperties(A, B, static_cast<const FMapProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FInterfaceProperty>(Flags))
	{
		if (DiffInterfaceProperties(A, B, static_cast<const FInterfaceProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FDelegateProperty>(Flags))
	{
		if (DiffDelegateProperties(A, B, static_cast<const FDelegateProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FMulticastInlineDelegateProperty>(Flags))
	{
		if (DiffMulticastInlineDelegateProperties(A, B, static_cast<const FMulticastInlineDelegateProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FMulticastSparseDelegateProperty>(Flags))
	{
		if (DiffMulticastSparseDelegateProperties(A, B, static_cast<const FMulticastSparseDelegateProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else if (HasAnyCastClassFlags<CASTCLASS_FFieldPathProperty>(Flags))
	{
		if (DiffFieldPathProperties(A, B, static_cast<const FFieldPathProperty*>(Property), Ctx))
		{
			return true;
		}
	}
	else
	{
		if (!Property->Identical(A, B, PPF_DeepComparison))
		{
			if (IgnoreDiff(A, B, Property, Ctx))
			{
				return false;
			}
			AddDiff({ EDiffObjectNodeType::Property, A, B, Property }, Ctx);
			return true;
		}
	}
	return false;
}

bool DiffStructs(const void* A, const void* B, const UStruct* Struct, FDiffObjectContext& Ctx)
{
	const static FName ClassDefaultObject{"ClassDefaultObject"};
	for (FProperty* Property = Struct->PropertyLink; Property; Property = Property->PropertyLinkNext)
	{
		const bool bShouldCompareProperty = Property->ShouldPort(Ctx.PortFlags);
		if (!bShouldCompareProperty)
		{
			continue;
		}
		// don't compare the CDO property for classes to prevent infinite recursion
		if (Property->GetFName() == ClassDefaultObject && Struct->IsChildOf<UClass>())
		{
			continue;
		}
		const void* ValueA = Property->ContainerPtrToValuePtr<void>(A);
		const void* ValueB = Property->ContainerPtrToValuePtr<void>(B);
		if (DiffProperties(ValueA, ValueB, Property, Ctx))
		{
			return true;
		}
	}
	return false;
}

static bool EqualOverrideIds(const FOverriddenPropertyNodeID& A, const FOverriddenPropertyNodeID& B, const FDiffObjectContext& Ctx)
{
	using namespace FOverriddenPropertyNodeIdDiff_Private;
	const UObject* ObjectA = (A.*_Object).Get();
	const UObject* ObjectB = (B.*_Object).Get();

	if (ObjectA || ObjectB)
	{
		TStringBuilder<256> PathA;
		if (ObjectA)
		{
			GetSanitizedPathName(ObjectA, PathA, Ctx.InstanceNumberA);
		}
		
		TStringBuilder<256> PathB;
		if (ObjectB)
		{
			GetSanitizedPathName(ObjectB, PathB, Ctx.InstanceNumberB);
		}

		return PathA.ToView() == PathB.ToView();
	}
	else
	{
		return A == B;
	}
}

struct FDiffNodeContext
{
	FDiffNodeContext(const UObject* A, const FDiffObjectContext& InObjCtx)
	: ObjectA(A)
	, CurrentStruct(A->GetClass())
	, ObjCtx(InObjCtx)
	{}

	const UObject* ObjectA = nullptr;
	UStruct* CurrentStruct = nullptr;
	const FDiffObjectContext& ObjCtx;
	FPropertyVisitorPath VisitorPath;
};

FDiffNodeContext MakeNewContext(const FOverriddenPropertyNode& SubNodeA, const FDiffNodeContext& Ctx)
{
	const UObject* SubA = Ctx.ObjectA;
	{
		using namespace FOverriddenPropertyNodeIdDiff_Private;
		SubA = (SubNodeA.GetNodeID().*_Object).Get();
	}
	FDiffNodeContext NewCtx(SubA ? SubA : Ctx.ObjectA, Ctx.ObjCtx);
	NewCtx.VisitorPath = Ctx.VisitorPath;
	FName PropertyName = GetOverridePropertyName(SubNodeA);
	FProperty* Prop = Ctx.CurrentStruct->FindPropertyByName(PropertyName);
	if (Prop)
	{
		FPropertyVisitorInfo PropInfo(Prop, Ctx.CurrentStruct);
		NewCtx.VisitorPath.Push(PropInfo);
		if (FStructProperty* StructProp = CastField<FStructProperty>(Prop))
		{
			NewCtx.CurrentStruct = StructProp->Struct;
		}
	}
	return NewCtx;
}

static bool DiffOverrideNodes(const FOverriddenPropertyNode& A, const FOverriddenPropertyNode& B, FDiffNodeContext& Ctx)
{
	EOverriddenPropertyOperation OpA = A.GetOperation();
	EOverriddenPropertyOperation OpB = B.GetOperation();

	if (EqualOverrideIds(A.GetNodeID(), B.GetNodeID(), Ctx.ObjCtx))
	{
		const TArray<FOverriddenPropertyNode>& SubNodesA = A.GetSubPropertyNodes();
		const TArray<FOverriddenPropertyNode>& SubNodesB = B.GetSubPropertyNodes();

		if (OpA == OpB)
		{
			if (SubNodesA.Num() == SubNodesB.Num())
			{
				int Index = 0;

				for (const FOverriddenPropertyNode& SubNodeA : SubNodesA)
				{
					// The sub-nodes might be in different order so find a match. This
					// could be optimized, however, the sub-node count is generally low.
					const FOverriddenPropertyNode* SubNodeB = nullptr;
					for (const FOverriddenPropertyNode& Test : SubNodesB)
					{
						if (EqualOverrideIds(SubNodeA.GetNodeID(), Test.GetNodeID(), Ctx.ObjCtx))
						{
							SubNodeB = &Test;
							break;
						}
					}

					if (SubNodeB)
					{
						FDiffNodeContext NewCtx = MakeNewContext(SubNodeA, Ctx);
						if (DiffOverrideNodes(SubNodeA, *SubNodeB, NewCtx))
						{
							return true;
						}
					}
					else
					{
						return true;
					}
				}
			}
			else
			{
				return true;
			}
		}
		// Don't consider semantically identical overridden state between 'all overridden modified' and 'replaced'
		// TPS doesn't reconstruct the state on load and hence needs to mark struct only modified in all overridden state
		// to handle schema changes
		else if (OpA == EOverriddenPropertyOperation::Modified && 
			OpB == EOverriddenPropertyOperation::Replace)
		{
			EOverriddenState State = FOverridableManager::Get().GetOverriddenState(
				const_cast<UObject*>(Ctx.ObjectA),
				[](TNotNull<const FProperty*> Property) { return ShouldBind(Property); }, // ignore skipped properties (e.g., deprecated)
				Ctx.VisitorPath,
				nullptr,
				true, 											// ignore added
				[](TNotNull<const UObject*>) { return false; }  // ignore subobjects
			);
			if (State != EOverriddenState::AllOverridden)
			{
				return true;
			}
		}
		else
		{
			return true;
		}
	}
	else
	{
		return true;
	}

	return false;
}

static bool DiffOverrides(const FOverriddenPropertySet* A, const FOverriddenPropertySet* B, FDiffNodeContext& Ctx)
{
	if (A && B)
	{
		return DiffOverrideNodes(A->GetRootOverriddenPropertyNode(), B->GetRootOverriddenPropertyNode(), Ctx);
	}
	
	// When both overrides are NULL then the object does not support
	// overridable serialization and should not be considered a diff.
	return A != B;
}

// FastReferenceCollector Processor
struct FPackageReferenceProcessor : public FSimpleReferenceProcessorBase
{
	const UObject* Root;
	TSet<const UObject*>& Visited;
	TFunctionRef<void(UObject*)> VisitObject;

	FPackageReferenceProcessor(const UObject* InRoot, TSet<const UObject*>& InVisited, TFunctionRef<void(UObject*)> InVisitObject)
	: Root(InRoot), Visited(InVisited), VisitObject(InVisitObject)
	{}

	FORCEINLINE void HandleTokenStreamObjectReference(FWorkerContext& Context, UObject* ReferencingObject, UObject*& Object, FMemberId, EOrigin, bool)
	{
		if (!Object || Object == Root || !Object->IsIn(Root))
		{
			return;
		}
		bool bAlreadyInSet = false;
		Visited.Add(Object, &bAlreadyInSet);
		if (bAlreadyInSet)
		{
			return;
		}

		VisitObject(Object);
		Context.ObjectsToSerialize.Add<Options>(Object);
	}
};

bool DiffObjects(FDiffObjectContext& Ctx)
{
	TMap<FString, const UObject*> ObjectsA;
	TMap<FString, const UObject*> ObjectsB;

	TSet<FString> SkippedPathNames;
	if (Ctx.SkippedObjects)
	{
		// The skip set spans all packages; only objects under RootB can match, so filter before
		// paying for the sanitized path name.
		Algo::TransformIf(*Ctx.SkippedObjects, SkippedPathNames,
			[&Ctx](const UObject* SkippedObject) { return SkippedObject->IsIn(Ctx.RootB); },
			[&Ctx](const UObject* SkippedObject) { return GetSanitizedPathName(SkippedObject, Ctx.InstanceNumberB, Ctx.RootB); });
	}

	auto FillObjectMapFromRoots = [&SkippedPathNames](const UObject* Root, int32 InstanceNumber, TMap<FString, const UObject*>& OutObjects)
	{
		OutObjects.Reserve(256);
		TSet<const UObject*> Visited;
		TArray<UObject*> InitialObjects;

		auto VisitObject = [&OutObjects, Root, InstanceNumber, &SkippedPathNames](UObject* Object)
		{
			const FString SanitizedPathName = GetSanitizedPathName(Object, InstanceNumber, Root);
			if (!SkippedPathNames.Contains(SanitizedPathName))
			{
				// Colliding keys silently drop objects from the diff, e.g. same-base TRASH_ siblings
				checkf(!OutObjects.Contains(SanitizedPathName), TEXT("'%s' and '%s' both sanitize to '%s' and can't be matched"),
					*OutObjects[SanitizedPathName]->GetPathName(), *Object->GetPathName(), *SanitizedPathName);
				OutObjects.Emplace(SanitizedPathName, Object);
			}
		};

		ForEachObjectWithOuter(Root, [&InitialObjects, &Visited, &VisitObject](UObject* Obj)
		{
			if (Obj->HasAnyFlags(RF_Standalone|RF_HasExternalPackage))
			{
				InitialObjects.Add(Obj);
				VisitObject(Obj);
				Visited.Add(Obj);
			}
		});

		if (InitialObjects.IsEmpty())
		{
			return;
		}

		FPackageReferenceProcessor Processor(Root, Visited, VisitObject);
		FSimpleReferenceProcessorBase::FWorkerContext WorkerCtx;
		WorkerCtx.SetInitialObjectsUnpadded(InitialObjects);
		CollectReferences(Processor, WorkerCtx);
	};

	FillObjectMapFromRoots(Ctx.RootA, Ctx.InstanceNumberA, ObjectsA);
	FillObjectMapFromRoots(Ctx.RootB, Ctx.InstanceNumberB, ObjectsB);

	FOverridableManager& OverrideManager = FOverridableManager::Get();

	for (const TPair<FString, const UObject*>& PairA : ObjectsA)
	{
		const UObject* A = PairA.Value;
		const UObject** B = ObjectsB.Find(PairA.Key);
		if (!B)
		{
			AddDiff({ EDiffObjectNodeType::NotInB, A, nullptr, A->GetClass() }, Ctx);
			return true;
		}

		Ctx.Visited.Reset();

		FDiffNodeContext NodeCtx(A, Ctx);
		if (DiffOverrides(OverrideManager.GetOverriddenProperties(A), OverrideManager.GetOverriddenProperties(*B), NodeCtx))
		{
			Ctx.OverrideDiffs.Emplace(A, *B);
		}

		// todo: Ness does not handle Ar.IsSerializingDefaults() for CDOs yet, uncomment to report these transient property diffs.
		Ctx.PortFlags = 0; // A->HasAnyFlags(RF_ClassDefaultObject) ? PPF_IncludeTransient : 0;
		if (DiffObjects(A, *B, Ctx))
		{
			return true;
		}
	}

	for (const TPair<FString, const UObject*>& PairB : ObjectsB)
	{
		const UObject* B = PairB.Value;
		const UObject** A = ObjectsA.Find(PairB.Key);
		if (!A)
		{
			AddDiff({ EDiffObjectNodeType::NotInA, nullptr, B, B->GetClass() }, Ctx);
			return true;
		}
	}
	return false;
}

///////////////////////////////////////////////////////////////////////////////

const FDiffObjectNode* GetObjectDiffNode(const FDiffObjectContext& Ctx)
{
	for (const FDiffObjectNode& Node : Ctx.Diffs)
	{
		if (Node.Type == EDiffObjectNodeType::Object || Node.Type == EDiffObjectNodeType::Class)
		{
			return &Node;
		}
	}
	return nullptr;
}

void PrintDiff(FUtf8StringBuilderBase& Out, const FDiffObjectContext& Ctx)
{
	check(Ctx.Diffs.Num());
	const FDiffObjectNode& LeafNode = Ctx.Diffs[0];
	const FDiffObjectNode& RootNode = Ctx.Diffs.Last();

	// Build DiffType:('ValueA' != 'ValueB') string from the first/innermost node
	if (LeafNode.Type == EDiffObjectNodeType::Property)
	{
		const FProperty* Property = LeafNode.GetProperty();
		FString A;
		FString B;
		Property->ExportTextItem_Direct(A, LeafNode.A, nullptr, (UObject*)Ctx.RootA, PPF_None, nullptr);
		Property->ExportTextItem_Direct(B, LeafNode.B, nullptr, (UObject*)Ctx.RootB, PPF_None, nullptr);
		Out << Property->GetClass()->GetFName();
		Out << ": ('";
		A.ReplaceInline(TEXT("\r\n"), TEXT(" "));
		B.ReplaceInline(TEXT("\r\n"), TEXT(" "));
		Out << A << "' != '" << B;
	}
	else
	{
		// Append diff type
		Out << ToString(LeafNode.Type);
		Out << ": ('";
		const UObject* A = static_cast<const UObject*>(LeafNode.A);
		const UObject* B = static_cast<const UObject*>(LeafNode.B);
		Out << (A ? A->GetFullName() : "<null>");
		Out << "' != '";
		Out << (B ? B->GetFullName() : "<null>");
	}
	Out << "') in ";

	// Build path root element from the last/outermost UObject
	check(RootNode.Type != EDiffObjectNodeType::Property);
	if (&LeafNode != &RootNode)
	{
		const UObject* A = static_cast<const UObject*>(RootNode.A);
		const UObject* B = static_cast<const UObject*>(RootNode.B);
		if (const UClass* Class = RootNode.GetClass())
		{
			Out << (A ? A->GetName() : B->GetName());
			Out << ':';
			Out << Class->GetPrefixCPP() << Class->GetName();
		}
	}

	// Build path chain based on all property nodes
	bool bPrintPropertyPath = true;
	for (const FDiffObjectNode& Diff : ReverseIterate(Ctx.Diffs))
	{
		if (Diff.Type != EDiffObjectNodeType::Property && Diff.Type != EDiffObjectNodeType::Class)
		{
			// all intermediate diff nodes should be properties
			check(&Diff == &LeafNode || &Diff == &RootNode);
			continue;
		}
		// Append .CPPMemberName:CPPMemberType to path string
		// skip for inner properties coming after a range property, they just repeat the same type info again
		if (bPrintPropertyPath)
		{
			if (Diff.Type == EDiffObjectNodeType::Property)
			{
				const FProperty* Property = Diff.GetProperty();
				FString ExtendedTypeText;
				FString TypeText = Property->GetCPPType(&ExtendedTypeText);
				Out << '.';
				Out << Property->GetFName();
				Out << ':';
				Out << TypeText << ExtendedTypeText;
			}
			else
			{
				check(Diff.Type == EDiffObjectNodeType::Class);
				Out << ".Class:";
				Out << Diff.GetClass()->GetFName();
			}
		}
		// Append range index
		if (Diff.Idx != ~0ull)
		{
			Out << "[" << Diff.Idx << "]";
			bPrintPropertyPath = false;
		}
		else
		{
			bPrintPropertyPath = true;
		}
	}
}

} // namespace UE::Ness
