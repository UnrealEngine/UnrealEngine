// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/StringFwd.h"
#include "VVMCell.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMUnion.h"
#include "VVMWriteBarrier.h"

namespace Verse
{
enum class EValueStringFormat;
struct VUnion;
struct VUniqueString;

// A first-class union variant tag, e.g. `some_union.Number` before it is applied to a payload.
// Calling one builds a VUnionVariant value; it is matched by cell identity, not by ordinal.
struct AUTORTFM_DISABLE VUnionVariantTag : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	VUniqueString* GetName() const { return Name.Get(); }
	VUnion* GetUnion() const { return Union.Get(); }

	void SetUnion(FAccessContext Context, VUnion* InUnion)
	{
		checkf(!Union.Get(), TEXT("Cannot set VUnionVariantTag::Union after it is initialized."));
		Union.Set(Context, InUnion);
	}

	static VUnionVariantTag& New(FAllocationContext Context, VUniqueString* InName)
	{
		return *new (Context.AllocateFastCell(sizeof(VUnionVariantTag))) VUnionVariantTag(Context, InName);
	}

	COREUOBJECT_API void AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth);
	COREUOBJECT_API TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs);
	static void SerializeLayout(FAllocationContext Context, VUnionVariantTag*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

private:
	COREUOBJECT_API uint32 GetTypeHashImpl();

	VUnionVariantTag(FAllocationContext Context, VUniqueString* InName)
		: VHeapValue(Context, &GlobalTrivialEmergentType.Get(Context))
		, Name(Context, InName)
	{
	}

	TWriteBarrier<VUniqueString> Name;
	TWriteBarrier<VUnion> Union;
};

} // namespace Verse
#endif // WITH_VERSE_VM
