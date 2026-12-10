// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMUnionVariant.h"
#include "Templates/TypeHash.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMEqualInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMTextPrinting.h"
#include "VerseVM/VVMUnionVariantTag.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VUnionVariant);
TGlobalTrivialEmergentTypePtr<&VUnionVariant::StaticCppClassInfo> VUnionVariant::GlobalTrivialEmergentType;

template <typename TVisitor>
void VUnionVariant::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Tag, TEXT("Tag"));
	Visitor.Visit(Payload, TEXT("Payload"));
}

// First check if the Union Variant's tags are equal, if they are then compare their payload.
ECompares VUnionVariant::EqualImpl(FAllocationContext Context, VCell* Other, const TFunction<void(::Verse::VValue, ::Verse::VValue)>& HandlePlaceholder)
{
	if (VUnionVariant* OtherVariant = Other->DynamicCast<VUnionVariant>())
	{
		if (GetTag() != OtherVariant->GetTag())
		{
			return ECompares::Neq;
		}
		return VValue::Equal(Context, GetPayload(), OtherVariant->GetPayload(), HandlePlaceholder);
	}
	return ECompares::Neq;
}

uint32 VUnionVariant::GetTypeHashImpl()
{
	return HashCombine(PointerHash(GetTag()), GetTypeHash(GetPayload()));
}

void VUnionVariant::AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth)
{
	if (VUnionVariantTag* MyTag = GetTag())
	{
		MyTag->AppendToStringImpl(Context, Builder, Format, VisitedObjects, RecursionDepth);
	}
	if (!IsCellFormat(Format))
	{
		Builder << UTF8TEXT('(');
		GetPayload().AppendToString(Context, Builder, Format, VisitedObjects, RecursionDepth + 1);
		Builder << UTF8TEXT(')');
	}
}

TSharedPtr<FJsonValue> VUnionVariant::ToJSONImpl(FRunningContext Context, EValueJSONFormat Format, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback Callback, uint32 RecursionDepth, FJsonObject* Defs)
{
	// Minimal JSON shape: { "tag": <tag json>, "payload": <payload json> }.
	TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
	if (VUnionVariantTag* MyTag = GetTag())
	{
		Object->SetField(TEXT("tag"), MyTag->ToJSONImpl(Context, Format, VisitedObjects, Callback, RecursionDepth + 1, Defs));
	}
	Object->SetField(TEXT("payload"), GetPayload().ToJSON(Context, Format, VisitedObjects, Callback, RecursionDepth + 1, Defs));
	return MakeShared<FJsonValueObject>(Object);
}

void VUnionVariant::SerializeLayout(FAllocationContext Context, VUnionVariant*& This, FStructuredArchiveVisitor& Visitor)
{
	// On load we create a stub VUnionVariant; SerializeImpl populates Tag and Payload.
	if (Visitor.IsLoading())
	{
		This = &VUnionVariant::New(Context, nullptr, VValue());
	}
}

void VUnionVariant::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	Visitor.Visit(Tag, TEXT("Tag"));
	Visitor.Visit(Payload, TEXT("Payload"));
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
