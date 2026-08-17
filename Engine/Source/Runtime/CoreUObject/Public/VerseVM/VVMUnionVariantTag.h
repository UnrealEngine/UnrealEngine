// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/StringFwd.h"
#include "VVMCell.h"
#include "VVMEnumeration.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMWriteBarrier.h"

namespace Verse
{
enum class EValueStringFormat;
struct VEnumeration;
struct VUniqueString;

// A first-class union variant tag, e.g. `some_union.Number` before it is applied to a payload.
// Calling one builds a VUnionVariant value; it is matched by cell identity, not by ordinal.
struct VUnionVariantTag : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	VUniqueString* GetName() const { return Name.Get(); }
	VEnumeration* GetUnion() const { return Union.Get(); }

	void SetUnion(FAccessContext Context, VEnumeration* InUnion)
	{
		checkf(!Union.Get(), TEXT("Cannot set VUnionVariantTag::Union after it is initialized."));
		Union.Set(Context, InUnion);
	}

	AUTORTFM_DISABLE static VUnionVariantTag& New(FAllocationContext Context, VUniqueString* InName)
	{
		return *new (Context.AllocateFastCell(sizeof(VUnionVariantTag))) VUnionVariantTag(Context, InName);
	}

	AUTORTFM_DISABLE COREUOBJECT_API void AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth);
	COREUOBJECT_API TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs);
	AUTORTFM_DISABLE static void SerializeLayout(FAllocationContext Context, VUnionVariantTag*& This, FStructuredArchiveVisitor& Visitor);
	AUTORTFM_DISABLE void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

private:
	COREUOBJECT_API uint32 GetTypeHashImpl();

	AUTORTFM_DISABLE VUnionVariantTag(FAllocationContext Context, VUniqueString* InName)
		: VHeapValue(Context, &GlobalTrivialEmergentType.Get(Context))
		, Name(Context, InName)
	{
	}

	TWriteBarrier<VUniqueString> Name;
	TWriteBarrier<VEnumeration> Union;
};

} // namespace Verse
#endif // WITH_VERSE_VM
