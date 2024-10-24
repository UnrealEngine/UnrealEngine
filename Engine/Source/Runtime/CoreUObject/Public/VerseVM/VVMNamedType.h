// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Templates/Casts.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMType.h"

class UField;

namespace Verse
{
struct VPackage;

// Abstract base class for VClass and VEnumeration
struct VNamedType : VType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VType);

	FUtf8StringView GetName() const { return Name.Get() != nullptr ? Name->AsStringView() : FUtf8StringView(); }
	FUtf8StringView GetUEMangledName() const { return UEMangledName.Get() != nullptr ? UEMangledName->AsStringView() : FUtf8StringView(); }
	COREUOBJECT_API FUtf8StringView GetBaseName() const;
	VPackage* GetScope() const { return Scope.Get(); }
	bool IsNativeBound() const { return bNativeBound; }

	bool HasUEType() const { return !!AssociatedUEType; }
	template <class SubTypeOfUStruct>
	SubTypeOfUStruct* GetUEType() const; // Returns nullptr if it's not there
	template <class SubTypeOfUStruct>
	SubTypeOfUStruct* GetUETypeChecked() const; // Fails if it's not there

protected:
	COREUOBJECT_API VNamedType(FAllocationContext Context, VEmergentType* EmergentType, VPackage* InScope, VArray* InAttributeIndices, VArray* InAttributes, UField* InImportType, VArray* InName, VArray* InUEMangledName, bool bInNativeBound);

	COREUOBJECT_API void SetUEType(FAllocationContext Context, UField* UEType);

	// Helper function for CreateUEType() implementations
	struct FPackageInfo
	{
		UPackage* Package;
		FUtf8StringView TypeName;
		FName TypeFName;
	};
	COREUOBJECT_API FPackageInfo GetOrCreateUPackage(FAllocationContext Context) const;

private:
	/// The package this type is in
	TWriteBarrier<VPackage> Scope;

protected:
	// Attributes holds all the attributes for this type and its members, flattened into one array.
	// Each entry of AttributeIndices is the starting index of a group in Attributes.
	// AttributeIndices has one extra element at the end, to simplify lookup.
	TWriteBarrier<VArray> AttributeIndices;
	TWriteBarrier<VArray> Attributes;

private:
	TWriteBarrier<VArray> Name;
	TWriteBarrier<VArray> UEMangledName;

	bool bNativeBound;

	/// An associated UClass/UScriptStruct/UEnum allows this VNamedType to create UObject/VNativeStruct/FEnumProperty instances
	TWriteBarrier<VValue> AssociatedUEType;
};

template <class SubTypeOfUField>
inline SubTypeOfUField* VNamedType::GetUEType() const
{
	return Cast<SubTypeOfUField>(AssociatedUEType.Get().AsUObject());
}
template <class SubTypeOfUField>
inline SubTypeOfUField* VNamedType::GetUETypeChecked() const
{
	return CastChecked<SubTypeOfUField>(AssociatedUEType.Get().AsUObject());
}
} // namespace Verse
#endif // WITH_VERSE_VM
