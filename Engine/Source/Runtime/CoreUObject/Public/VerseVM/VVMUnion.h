// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
struct AUTORTFM_DISABLE VUnion : VNamedType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VNamedType);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	int32 NumVariants;

	COREUOBJECT_API VUnionVariant& GetVariantChecked(int32 Index) const;

	// The variant declared under `Name`, or null if this union declares none.
	COREUOBJECT_API VUnionVariant* FindVariant(const VUniqueString& Name) const;

	COREUOBJECT_API static VUnion& New(FAllocationContext Context, VPackage* Package, VArray* RelativePath, VArray* UnionName, const TArray<VUnionVariant*>& Variants);

	static void SerializeLayout(FAllocationContext Context, VUnion*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	// No ToJSONImpl: a union value is written by VUnionVariant::ToJSONImpl, and the inherited
	// VCell::ToJSONImpl already declines to describe the type itself.
	VValue FromJSONImpl(FRunningContext, const FJsonValue&, EValueJSONFormat, FFromJsonCallback);

private:
	COREUOBJECT_API VUnion(FAllocationContext Context, VPackage* InPackage, VArray* InRelativePath, VArray* InUnionName, const TArray<VUnionVariant*>& InVariants);
	COREUOBJECT_API VUnion(FAllocationContext Context, int32 InNumVariants);

	TWriteBarrier<VUnionVariant> Variants[];
};

} // namespace Verse
#endif // WITH_VERSE_VM
