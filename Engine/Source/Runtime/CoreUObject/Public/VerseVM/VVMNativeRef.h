// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "UObject/VerseValueProperty.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMNativeStruct.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

struct AUTORTFM_DISABLE VNativeRef : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	// The source this ref was projected from. Either a UObject, a VNativeStruct, or another VNativeRef.
	TWriteBarrier<VValue> Base;

	// The time this ref was projected from Base. A ref may have been invalidated if Base.Epoch < Context.GetWriteEpoch().
	uint64 Epoch;

	// The associated property or element index within Base; Type says which member is live.
	union
	{
		FProperty* UProperty;
		int32 Index;
	};

	// Indicates which member of the above union is active--and correspondingly, what this native reference points to.
	enum class EType : uint8
	{
		FProperty,
		Index,
	};
	EType Type;

	// Whether this ref projects into a predicts field of a UObject, whose writes must mark it dirty.
	bool bPredicts;

	/**
	 * Subscripts the native container this ref points at, returning FOpResult::Return with a VNativeRef for the element rather than its value.
	 * Argument is an index for an array or verse string, and a key for a map.
	 * Returns FOpResult::Fail for an out-of-range index, or for a key absent from the map.
	 * When bSet is true, a missing key is inserted instead of failing, which invalidates existing refs to that map's elements.
	 * If an error occurs while accessing the native container, generates a runtime error and then returns FOpResult::Error.
	 * Asserts if the property is not an FArrayProperty, FVerseStringProperty, or FMapProperty; callers must guarantee the ref points to a container.
	 */
	FOpResult Call(FAllocationContext Context, VValue Argument, bool bSet);

	/**
	 * Removes KeyValue from the native map this ref points at, keeping the remaining pairs in insertion order.
	 * Returns FOpResult::Return whether or not the key was present; removing an absent key does nothing.
	 * A removal invalidates existing refs to that map's elements, and marks the root field dirty if it is <predicts>.
	 * If an error occurs while accessing the native map, generates a runtime error and then returns FOpResult::Error.
	 * If KeyValue can't be converted to the map's key type, returns the non-Return result of that conversion.
	 * Asserts if the property is not an FMapProperty; callers must guarantee the ref points to a map.
	 */
	FOpResult Remove(FAllocationContext Context, VValue KeyValue);

	/**
	 * Returns a freshly-allocated, VValue-based copy of the struct's field data.
	 * If an error occurs while accessing the native struct, returns an uninitialized VValue.
	 * Asserts if the property is not an FStructProperty; callers must guarantee the ref points to a struct containing a FieldName.
	 */
	VValue LoadField(FAllocationContext Context, VUniqueString& FieldName);

	COREUOBJECT_API FOpResult Get(FAllocationContext Context);

	/**
	 * Returns FOpResult::Return with an int VValue holding the container length.
	 * Reads Num() directly from the native FScriptArrayHelper/FScriptMapHelper — no copy.
	 * If an error occurs while accessing the native field, generates a runtime error and then returns FOpResult::Error.
	 * Asserts if the property is not an FArrayProperty or FMapProperty; callers must guarantee the ref points to a container.
	 */
	COREUOBJECT_API FOpResult GetLength(FAllocationContext Context);

	/**
	 * Returns FOpResult::Return on success, with a freshly-allocated, VValue-based copy of the property data in the result's Value.
	 * If an error occurs while accessing the native field, generates a runtime error and then returns FOpResult::Error.
	 */
	COREUOBJECT_API static FOpResult Get(FAllocationContext Context, const void* Container, FProperty* Property);

	/**
	 * Returns a freshly-allocated, VValue-based copy of the property data.
	 * If an error occurs while accessing the native field, returns an uninitialized VValue.
	 */
	COREUOBJECT_API static VValue Peek(FAllocationContext Context, const void* Container, FProperty* Property);

	/**
	 * Returns FOpResult::Return on success, with a freshly-allocated, VValue-based copy of the struct in the result's Value.
	 * If an error occurs while accessing the struct, generates a runtime error and then returns FOpResult::Error.
	 */
	COREUOBJECT_API static FOpResult GetStruct(FAllocationContext Context, const void* Data, UScriptStruct* Struct);

	/**
	 * Returns FOpResult::Return on success, with a freshly-allocated, VValue-based copy of the struct.
	 * If an error occurs while accessing the native field, returns an uninitialized VValue.
	 */
	COREUOBJECT_API static VValue PeekStruct(FAllocationContext Context, const void* Data, UScriptStruct* Struct);

	COREUOBJECT_API FOpResult Set(FAllocationContext Context, VValue Value);

	template <EWriteMode WriteMode, typename BaseType>
	COREUOBJECT_API static FOpResult Set(FAllocationContext Context, BaseType Base, FProperty* BaseProperty, void* Container, FProperty* Property, VValue Value);

	static VNativeRef& New(FAllocationContext Context, UObject* Base, FProperty* Property, bool bInPredicts)
	{
		return *new (Context.AllocateFastCell(sizeof(VNativeRef))) VNativeRef(Context, Base, Property, bInPredicts);
	}

	static VNativeRef& New(FAllocationContext Context, VNativeStruct* Base, FProperty* Property)
	{
		return *new (Context.AllocateFastCell(sizeof(VNativeRef))) VNativeRef(Context, *Base, Property, false);
	}

	static VNativeRef& New(FAllocationContext Context, VNativeRef* Base, FProperty* Property)
	{
		return *new (Context.AllocateFastCell(sizeof(VNativeRef))) VNativeRef(Context, *Base, Property, Base->bPredicts);
	}

	static VNativeRef& New(FAllocationContext Context, VNativeRef* Base, int32 Index)
	{
		return *new (Context.AllocateFastCell(sizeof(VNativeRef))) VNativeRef(Context, *Base, Index, Base->bPredicts);
	}

	FOpResult FreezeImpl(FAllocationContext Context, VTask* Task);

private:
	void NotifyPredictsWrite(FAllocationContext Context, VValue Base, FProperty* BaseProperty);

	TPair<void*, FProperty*> GetData(FAllocationContext Context, VValue& OutBase, FProperty*& OutBaseProperty);

	/**
	 * Like GetData, but generates a runtime error when an invalidated native ref is accessed.
	 * TODO(SOL-9925): remove this method.
	 */
	TPair<void*, FProperty*> GetDataOrRaiseRuntimeError(FAllocationContext Context, VValue& OutRootBase, FProperty*& OutRootProperty);

	VNativeRef(FAllocationContext Context, VValue InBase, FProperty* InProperty, bool bInPredicts)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, Base(Context, InBase)
		, Epoch(Context.GetWriteEpoch())
		, UProperty(InProperty)
		, Type(EType::FProperty)
		, bPredicts(bInPredicts)
	{
		SetIsDeeplyMutable();
	}

	VNativeRef(FAllocationContext Context, VValue InBase, int32 InIndex, bool bInPredicts)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, Base(Context, InBase)
		, Epoch(Context.GetWriteEpoch())
		, Index(InIndex)
		, Type(EType::Index)
		, bPredicts(bInPredicts)
	{
		SetIsDeeplyMutable();
	}
};

extern template FOpResult VNativeRef::Set<EWriteMode::Transactional>(FAllocationContext Context, UObject* Base, FProperty* BaseProperty, void* Container, FProperty* Property, VValue Value);
extern template FOpResult VNativeRef::Set<EWriteMode::Transactional>(FAllocationContext Context, VNativeStruct* Base, FProperty* BaseProperty, void* Container, FProperty* Property, VValue Value);
extern template FOpResult VNativeRef::Set<EWriteMode::NonTransactional>(FAllocationContext Context, std::nullptr_t Base, FProperty* BaseProperty, void* Container, FProperty* Property, VValue Value);

} // namespace Verse
#endif
