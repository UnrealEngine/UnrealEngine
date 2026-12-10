// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMUnionVariantTag.h"
#include "Templates/TypeHash.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMUnion.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VUnionVariantTag);
TGlobalTrivialEmergentTypePtr<&VUnionVariantTag::StaticCppClassInfo> VUnionVariantTag::GlobalTrivialEmergentType;

template <typename TVisitor>
void VUnionVariantTag::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Name, TEXT("Name"));
	Visitor.Visit(Union, TEXT("Union"));
}

uint32 VUnionVariantTag::GetTypeHashImpl()
{
	return PointerHash(this);
}

void VUnionVariantTag::AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth)
{
	if (VUnion* MyUnion = GetUnion())
	{
		MyUnion->AppendQualifiedName(Builder);
	}
	Builder << UTF8TEXT('.');
	Builder << GetName()->AsStringView();
}

TSharedPtr<FJsonValue> VUnionVariantTag::ToJSONImpl(FRunningContext Context, EValueJSONFormat Format, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback Callback, uint32 RecursionDepth, FJsonObject* Defs)
{
	FUtf8String String{GetUnion()->GetFullName()};
	String += "::";
	VUniqueString* ShortName = GetName();
	String.Append(ShortName->GetData<UTF8CHAR>(), ShortName->Num());
	return MakeShared<TJsonValueString<UTF8CHAR>>(::MoveTemp(String));
}

void VUnionVariantTag::SerializeLayout(FAllocationContext Context, VUnionVariantTag*& This, FStructuredArchiveVisitor& Visitor)
{
	if (Visitor.IsLoading())
	{
		This = &VUnionVariantTag::New(Context, nullptr);
	}
}

void VUnionVariantTag::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	Visitor.Visit(Name, TEXT("Name"));
	Visitor.Visit(Union, TEXT("Union"));
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
