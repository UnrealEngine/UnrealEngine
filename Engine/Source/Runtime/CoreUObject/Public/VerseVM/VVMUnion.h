// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMNamedType.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{
struct VUnionVariant;
struct VUniqueString;

// A discriminated union type
struct VUnion : VNamedType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VNamedType);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	int32 NumVariants;

	COREUOBJECT_API VUnionVariant& GetVariantChecked(int32 Index) const;

	// The variant declared under `Name`, or null if this union declares none.
	COREUOBJECT_API VUnionVariant* FindVariant(const VUniqueString& Name) const;

	AUTORTFM_DISABLE COREUOBJECT_API static VUnion& New(FAllocationContext Context, VPackage* Package, VArray* RelativePath, VArray* UnionName, const TArray<VUnionVariant*>& Variants);

	AUTORTFM_DISABLE static void SerializeLayout(FAllocationContext Context, VUnion*& This, FStructuredArchiveVisitor& Visitor);
	AUTORTFM_DISABLE void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	// No ToJSONImpl: a union value is written by VUnionVariant::ToJSONImpl, and the inherited
	// VCell::ToJSONImpl already declines to describe the type itself.
	AUTORTFM_DISABLE COREUOBJECT_API VValue FromJSONImpl(FRunningContext, const FJsonValue&, EValueJSONFormat, FFromJsonCallback);

private:
	AUTORTFM_DISABLE COREUOBJECT_API VUnion(FAllocationContext Context, VPackage* InPackage, VArray* InRelativePath, VArray* InUnionName, const TArray<VUnionVariant*>& InVariants);
	AUTORTFM_DISABLE COREUOBJECT_API VUnion(FAllocationContext Context, int32 InNumVariants);

	TWriteBarrier<VUnionVariant> Variants[];
};

} // namespace Verse
#endif // WITH_VERSE_VM
