// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/StringFwd.h"
#include "VVMCell.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMUnionVariantTag.h"
#include "VVMValue.h"
#include "VVMWriteBarrier.h"

namespace Verse
{
enum class EValueStringFormat;

struct AUTORTFM_DISABLE VUnionVariant : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	VUnionVariantTag* GetTag() const { return Tag.Get(); }
	VValue GetPayload() const { return Payload.Get().Follow(); }

	static VUnionVariant& New(FAllocationContext Context, VUnionVariantTag* InTag, VValue InPayload)
	{
		return *new (Context.AllocateFastCell(sizeof(VUnionVariant))) VUnionVariant(Context, InTag, InPayload);
	}

	COREUOBJECT_API ECompares EqualImpl(FAllocationContext Context, VCell* Other, const TFunction<void(::Verse::VValue, ::Verse::VValue)>& HandlePlaceholder);
	COREUOBJECT_API uint32 GetTypeHashImpl();
	COREUOBJECT_API void AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth);
	COREUOBJECT_API TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs);
	static void SerializeLayout(FAllocationContext Context, VUnionVariant*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

private:
	VUnionVariant(FAllocationContext Context, VUnionVariantTag* InTag, VValue InPayload)
		: VHeapValue(Context, &GlobalTrivialEmergentType.Get(Context))
		, Tag(Context, InTag)
		, Payload(Context, InPayload)
	{
	}

	TWriteBarrier<VUnionVariantTag> Tag;
	TWriteBarrier<VValue> Payload;
};

} // namespace Verse
#endif // WITH_VERSE_VM
