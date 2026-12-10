// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMUnion.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMType.h"
#include "VerseVM/VVMUnionVariant.h"
#include "VerseVM/VVMUnionVariantTag.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VUnion)
TGlobalTrivialEmergentTypePtr<&VUnion::StaticCppClassInfo> VUnion::GlobalTrivialEmergentType;

VUnion& VUnion::New(FAllocationContext Context, VPackage* Package, VArray* RelativePath, VArray* UnionName, const TArray<VUnionVariant*>& Variants)
{
	return *new (Context.AllocateFastCell(sizeof(VUnion) + Variants.Num() * sizeof(TWriteBarrier<VUnionVariant>))) VUnion(Context, Package, RelativePath, UnionName, Variants);
}

VUnionVariant& VUnion::GetVariantChecked(int32 Index) const
{
	checkSlow(Index >= 0 && Index < NumVariants);
	return *Variants[Index].Get();
}

VUnionVariant* VUnion::FindVariant(const VUniqueString& Name) const
{
	for (auto I = Variants, Last = I + NumVariants; I != Last; ++I)
	{
		VUnionVariant* Variant = I->Get();
		V_DIE_UNLESS(Variant);
		VUnionVariantTag* Tag = Variant->GetTag();
		V_DIE_UNLESS(Tag);

		if (Tag->GetName() == &Name)
		{
			return Variant;
		}
	}
	return nullptr;
}

template <typename TVisitor>
void VUnion::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Variants, NumVariants, TEXT("Variants"));
}

void VUnion::SerializeLayout(FAllocationContext Context, VUnion*& This, FStructuredArchiveVisitor& Visitor)
{
	int32 NumVariants = 0;
	if (!Visitor.IsLoading())
	{
		NumVariants = This->NumVariants;
	}

	Visitor.Visit(NumVariants, TEXT("NumVariants"));
	if (Visitor.IsLoading())
	{
		This = new (Context.AllocateFastCell(sizeof(VUnion) + NumVariants * sizeof(TWriteBarrier<VUnionVariant>))) VUnion(Context, NumVariants);
	}
}

void VUnion::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	VNamedType::SerializeImpl(Context, Visitor);
	Visitor.Visit(Variants, NumVariants, TEXT("Variants"));
}

VValue VUnion::FromJSONImpl(FRunningContext Context, const FJsonValue& JsonValue, EValueJSONFormat Format, FFromJsonCallback Callback)
{
	if (VValue Result = Callback(Context, JsonValue, *this))
	{
		return Result;
	}

	// A union value is written as {"tag": <tag>, "payload": <payload>}.
	const TSharedPtr<FJsonObject>* Object;
	if (!JsonValue.TryGetObject(Object))
	{
		return VValue();
	}
	TSharedPtr<FJsonValue> TagJson = (*Object)->TryGetField(TEXT("tag"));
	if (!TagJson)
	{
		return VValue();
	}
	FUtf8String QualifiedTag;
	if (!TagJson->TryGetUtf8String(QualifiedTag))
	{
		return VValue();
	}

	const int32 Separator = QualifiedTag.Find("::");
	if (Separator == INDEX_NONE)
	{
		return VValue();
	}
	const FUtf8StringView TagView{QualifiedTag};
	if (TagView.Left(Separator) != FUtf8StringView{GetFullName()})
	{
		return VValue();
	}

	VUnionVariant* Variant = FindVariant(VUniqueString::New(Context, TagView.RightChop(Separator + 2)));
	if (!Variant)
	{
		return VValue();
	}
	// A variant in a union's table holds its declared payload type in the payload slot.
	VType* PayloadType = Variant->GetPayload().DynamicCast<VType>();
	if (!PayloadType)
	{
		return VValue();
	}

	TSharedPtr<FJsonValue> PayloadJson = (*Object)->TryGetField(TEXT("payload"));
	if (!PayloadJson)
	{
		return VValue();
	}
	VValue Payload = PayloadType->FromJSON(Context, *PayloadJson, Format, Callback);
	if (!Payload)
	{
		return VValue();
	}
	return VUnionVariant::New(Context, Variant->GetTag(), Payload);
}

VUnion::VUnion(FAllocationContext Context, VPackage* InPackage, VArray* InRelativePath, VArray* InUnionName, const TArray<VUnionVariant*>& InVariants)
	: VNamedType(Context, &GlobalTrivialEmergentType.Get(Context), InPackage, InRelativePath, InUnionName, nullptr, nullptr, VValue(), /*bNativeBound=*/false)
	, NumVariants(InVariants.Num())
{
	for (int32 Index = 0; Index < NumVariants; ++Index)
	{
		new (&Variants[Index]) TWriteBarrier<VUnionVariant>(Context, InVariants[Index]);
	}
}

VUnion::VUnion(FAllocationContext Context, int32 InNumVariants)
	: VNamedType(Context, &GlobalTrivialEmergentType.Get(Context))
	, NumVariants(InNumVariants)
{
	for (int32 Index = 0; Index < NumVariants; ++Index)
	{
		new (&Variants[Index]) TWriteBarrier<VUnionVariant>{};
	}
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
