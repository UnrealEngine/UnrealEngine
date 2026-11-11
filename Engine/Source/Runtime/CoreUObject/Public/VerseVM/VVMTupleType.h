// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Templates/SharedPointerFwd.h"
#include "VerseVM/VVMType.h"
#include "VerseVM/VVMVerseStruct.h"

class UVerseStruct;

namespace Verse
{
struct VProgram;
struct VUniqueString;

struct AUTORTFM_DISABLE VTupleType : VType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VType);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	VUniqueString& GetMangledName() const { return *MangledName.Get(); }
	TArrayView<TWriteBarrier<VValue>> GetElements() { return {Elements, NumElements}; }

	UVerseStruct* GetOrCreateUStruct(FAllocationContext Context, UPackage* Package, bool bIsInstanced);
	COREUOBJECT_API void AddUStruct(FAllocationContext Context, UPackage* Package, UVerseStruct* Struct);
	void RemoveUStruct(FAccessContext Context, UPackage* Package);
	COREUOBJECT_API bool HasUStruct(FAccessContext Context, UPackage* Package);

	COREUOBJECT_API static VTupleType& New(FAllocationContext Context, VProgram& Program, VUniqueString& InMangledName, int32 InNumElements, bool& bOutNew);

	static constexpr bool SerializeIdentity = false;
	static void SerializeLayout(FAllocationContext Context, VTupleType*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth = 0, FJsonObject* Defs = nullptr);
	VValue FromJSONImpl(FRunningContext, const FJsonValue&, EValueJSONFormat, FFromJsonCallback);

private:
	VTupleType(FAllocationContext Context, VUniqueString& InMangledName, int32 InNumElements)
		: VType(Context, &GlobalTrivialEmergentType.Get(Context))
		, MangledName(Context, InMangledName)
		, NumElements(InNumElements)
	{
		for (int32 Index = 0; Index < NumElements; ++Index)
		{
			new (&Elements[Index]) TWriteBarrier<VValue>();
		}
	}

	COREUOBJECT_API UVerseStruct* CreateUStruct(FAllocationContext Context, UPackage* Package, bool bIsInstanced);

	TWriteBarrier<VUniqueString> MangledName;

	// TODO(SOL-8667): This should be a weak map, but the UE GC does not support those.
	TMap<TObjectPtr<UPackage>, TObjectPtr<UVerseStruct>> NativeTypes;

	int32 NumElements;
	TWriteBarrier<VValue> Elements[];
};

inline UVerseStruct* VTupleType::GetOrCreateUStruct(FAllocationContext Context, UPackage* Package, bool bIsInstanced)
{
	if (TObjectPtr<UVerseStruct>* Entry = NativeTypes.Find(Package))
	{
		return CastChecked<UVerseStruct>(Entry->Get());
	}

	return CreateUStruct(Context, Package, bIsInstanced);
}
} // namespace Verse
#endif // WITH_VERSE_VM
