// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMToJsonCallback.h"
#include "VerseVM/VVMWriteBarrier.h"
#include "Misc/VerseTypeConstraintFlags.h"

#include <new>

namespace Verse
{
struct VCppClassInfo;

template <typename T>
struct TGlobalHeapPtr;

// Represents Verse types, which may be independent of object shape, and independent of C++ type.
struct AUTORTFM_DISABLE VType : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);

protected:
	COREUOBJECT_API explicit VType(FAllocationContext Context, VEmergentType* Type);
};

struct AUTORTFM_DISABLE VTrivialType : VType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VType);

	COREUOBJECT_API static TGlobalHeapPtr<VTrivialType> Singleton;

	static void Initialize(FAllocationContext Context);

private:
	VTrivialType(FAllocationContext Context);
};

#define DECLARE_PRIMITIVE_TYPE_BODY(Name)                                                                                                                                            \
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VType);                                                                                                                           \
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;                                                                             \
                                                                                                                                                                                     \
	COREUOBJECT_API static TGlobalHeapPtr<V##Name##Type> Singleton;                                                                                                                  \
                                                                                                                                                                                     \
	static constexpr bool SerializeIdentity = false;                                                                                                                                 \
	static void SerializeLayout(FAllocationContext Context, V##Name##Type*& This, FStructuredArchiveVisitor& Visitor);                                                               \
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);                                                                                              \
                                                                                                                                                                                     \
	static void Initialize(FAllocationContext Context);                                                                                                                              \
                                                                                                                                                                                     \
	TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs); \
	VValue FromJSONImpl(FRunningContext, const FJsonValue&, EValueJSONFormat, FFromJsonCallback);                                                                                    \
                                                                                                                                                                                     \
private:                                                                                                                                                                             \
	V##Name##Type(FAllocationContext Context)

#define DECLARE_PRIMITIVE_TYPE(Name)              \
	struct AUTORTFM_DISABLE V##Name##Type : VType \
	{                                             \
		DECLARE_PRIMITIVE_TYPE_BODY(Name);        \
	}

#define DECLARE_STRUCTURAL_TYPE(Name, Fields)                                                                                                                                            \
	struct AUTORTFM_DISABLE V##Name##Type : VType                                                                                                                                        \
	{                                                                                                                                                                                    \
		DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VType);                                                                                                                           \
		COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;                                                                             \
                                                                                                                                                                                         \
		VRestValue Fields(DECLARE_STRUCTURAL_TYPE_FIELD);                                                                                                                                \
                                                                                                                                                                                         \
		static V##Name##Type& New(FAllocationContext Context, Fields(DECLARE_STRUCTURAL_TYPE_PARAM))                                                                                     \
		{                                                                                                                                                                                \
			return *new (Context.AllocateFastCell(sizeof(V##Name##Type))) V##Name##Type(Context, Fields(NAME_STRUCTURAL_TYPE_PARAM));                                                    \
		}                                                                                                                                                                                \
                                                                                                                                                                                         \
		static constexpr bool SerializeIdentity = false;                                                                                                                                 \
		static void SerializeLayout(FAllocationContext Context, V##Name##Type*& This, FStructuredArchiveVisitor& Visitor);                                                               \
		void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);                                                                                              \
                                                                                                                                                                                         \
		TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs); \
		VValue FromJSONImpl(FRunningContext, const FJsonValue&, EValueJSONFormat, FFromJsonCallback);                                                                                    \
                                                                                                                                                                                         \
	protected:                                                                                                                                                                           \
		V##Name##Type(FAllocationContext& Context, Fields(DECLARE_STRUCTURAL_TYPE_PARAM), VEmergentType* EmergentType)                                                                   \
			: VType(Context, EmergentType)                                                                                                                                               \
			, Fields(INIT_STRUCTURAL_TYPE_FIELD)                                                                                                                                         \
		{                                                                                                                                                                                \
		}                                                                                                                                                                                \
                                                                                                                                                                                         \
	private:                                                                                                                                                                             \
		V##Name##Type(FAllocationContext& Context, Fields(DECLARE_STRUCTURAL_TYPE_PARAM))                                                                                                \
			: V##Name##Type(Context, Fields(NAME_STRUCTURAL_TYPE_PARAM), &GlobalTrivialEmergentType.Get(Context))                                                                        \
		{                                                                                                                                                                                \
		}                                                                                                                                                                                \
	};

#define DECLARE_STRUCTURAL_TYPE_FIELD(Name) Name
#define DECLARE_STRUCTURAL_TYPE_PARAM(Name) VValue In##Name
#define NAME_STRUCTURAL_TYPE_PARAM(Name) In##Name
#define INIT_STRUCTURAL_TYPE_FIELD(Name) Name(Context, In##Name)

struct AUTORTFM_DISABLE VAnyType : VType
{
	DECLARE_PRIMITIVE_TYPE_BODY(Any);

public:
	bool SubsumesImpl(FAllocationContext, VValue);
};

DECLARE_PRIMITIVE_TYPE(Void);
DECLARE_PRIMITIVE_TYPE(Comparable);
DECLARE_PRIMITIVE_TYPE(Logic);
DECLARE_PRIMITIVE_TYPE(Rational);
DECLARE_PRIMITIVE_TYPE(Char8);
DECLARE_PRIMITIVE_TYPE(Char32);
DECLARE_PRIMITIVE_TYPE(Range);

// The type of types, or metatype.  The range of types bounded above by
// `PositiveType`, further restricted to the types satisfying `Constraints`.
struct AUTORTFM_DISABLE VTypeType : VType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VType);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	VRestValue PositiveType;
	ETypeConstraintFlags Constraints;

	static VTypeType& New(FAllocationContext Context, VValue InPositiveType, ETypeConstraintFlags InConstraints)
	{
		return *new (Context.AllocateFastCell(sizeof(VTypeType))) VTypeType(Context, InPositiveType, InConstraints);
	}

	static constexpr bool SerializeIdentity = false;
	static void SerializeLayout(FAllocationContext Context, VTypeType*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs);
	VValue FromJSONImpl(FRunningContext, const FJsonValue&, EValueJSONFormat, FFromJsonCallback);

private:
	VTypeType(FAllocationContext& Context, VValue InPositiveType, ETypeConstraintFlags InConstraints)
		: VType(Context, &GlobalTrivialEmergentType.Get(Context))
		, PositiveType(Context, InPositiveType)
		, Constraints(InConstraints)
	{
	}
};

#define TYPE_FIELDS(Field) Field(ElementType)
DECLARE_STRUCTURAL_TYPE(Array, TYPE_FIELDS)
#undef TYPE_FIELDS

#define TYPE_FIELDS(Field) Field(ElementType)
DECLARE_STRUCTURAL_TYPE(Generator, TYPE_FIELDS)
#undef TYPE_FIELDS

#define TYPE_FIELDS(Field) Field(KeyType), Field(ValueType)
DECLARE_STRUCTURAL_TYPE(WeakMap, TYPE_FIELDS)
#undef TYPE_FIELDS

#define TYPE_FIELDS(Field) Field(ValueType)
DECLARE_STRUCTURAL_TYPE(Pointer, TYPE_FIELDS)
#undef TYPE_FIELDS

DECLARE_PRIMITIVE_TYPE(Reference);

#define TYPE_FIELDS(Field) Field(ValueType)
DECLARE_STRUCTURAL_TYPE(Option, TYPE_FIELDS)
#undef TYPE_FIELDS

DECLARE_PRIMITIVE_TYPE(Function);
DECLARE_PRIMITIVE_TYPE(Persistable);

#undef DECLARE_PRIMITIVE_TYPE
#undef DECLARE_STRUCTURAL_TYPE
#undef DECLARE_STRUCTURAL_TYPE_FIELD
#undef DECLARE_STRUCTURAL_TYPE_PARAM
#undef NAME_STRUCTURAL_TYPE_PARAM
#undef INIT_STRUCTURAL_TYPE_FIELD

struct AUTORTFM_DISABLE VMapType : VWeakMapType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VWeakMapType);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VMapType& New(FAllocationContext Context, VValue KeyType, VValue ValueType)
	{
		return *new (Context.AllocateFastCell(sizeof(VMapType))) VMapType(Context, KeyType, ValueType);
	}

	static constexpr bool SerializeIdentity = false;
	static void SerializeLayout(FAllocationContext Context, VMapType*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs);
	VValue FromJSONImpl(FRunningContext, const FJsonValue&, EValueJSONFormat, FFromJsonCallback);

private:
	VMapType(FAllocationContext& Context, VValue KeyType, VValue ValueType)
		: VWeakMapType(Context, KeyType, ValueType, &GlobalTrivialEmergentType.Get(Context))
	{
	}
};

} // namespace Verse
#endif // WITH_VERSE_VM
