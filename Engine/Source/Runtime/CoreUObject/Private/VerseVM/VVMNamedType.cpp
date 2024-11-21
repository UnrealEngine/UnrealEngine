// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMNamedType.h"
#include "UObject/Class.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMProgram.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VNamedType)

template <typename TVisitor>
void VNamedType::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Name, TEXT("Name"));
	Visitor.Visit(UEMangledName, TEXT("UEMangledName"));
	Visitor.Visit(Scope, TEXT("Scope"));
	Visitor.Visit(AssociatedUEType, TEXT("AssociatedUEType"));
	Visitor.Visit(AttributeIndices, TEXT("AttributeIndices"));
	Visitor.Visit(Attributes, TEXT("Attributes"));
}

FUtf8StringView VNamedType::GetBaseName() const
{
	FUtf8StringView ScratchName = GetName();
	if (ScratchName.Len() > 0)
	{
		int StartOfName = ScratchName.Find(":)");
		StartOfName = StartOfName == INDEX_NONE ? 0 : StartOfName + 2;
		int EndOfName = ScratchName.Find("(", StartOfName);
		EndOfName = EndOfName == INDEX_NONE ? ScratchName.Len() : EndOfName;
		ScratchName = ScratchName.SubStr(StartOfName, EndOfName - StartOfName);
	}
	return ScratchName;
}

VNamedType::VNamedType(FAllocationContext Context, VEmergentType* EmergentType, VPackage* InScope, VArray* InAttributeIndices, VArray* InAttributes, UField* InImportType, VArray* InName, VArray* InUEMangledName, bool bInNativeBound)
	: VType(Context, EmergentType)
	, Scope(Context, InScope)
	, AttributeIndices(Context, InAttributeIndices)
	, Attributes(Context, InAttributes)
	, Name(Context, InName)
	, UEMangledName(Context, InUEMangledName)
	, bNativeBound(bInNativeBound)
{
	if (InImportType != nullptr)
	{
		SetUEType(Context, InImportType);
		Scope->NotifyUsedImport(Context, this);
	}
}

void VNamedType::SetUEType(FAllocationContext Context, UField* UEType)
{
	AssociatedUEType.Set(Context, UEType);
}

VNamedType::FPackageInfo VNamedType::GetOrCreateUPackage(FAllocationContext Context) const
{
	UPackage* Package = nullptr;
	FUtf8StringView TypeName;
	if (Scope)
	{
		// If we do have a scope, the package name might be influenced by the qualified/mangled class name.
		FUtf8StringView QualifiedTypeName = UEMangledName ? UEMangledName->AsStringView() : GetBaseName();
		V_DIE_UNLESS(QualifiedTypeName.Len() > 0);
		EVersePackageType PackageType;
		FString PackageName = Verse::FPackageName::GetUClassPackagePath(*Scope->GetName().AsString(), *FString(QualifiedTypeName), &PackageType);
		Package = Scope->GetOrCreateUPackage(Context, *PackageName);
		TypeName = PackageType == EVersePackageType::VNI ? QualifiedTypeName : GetBaseName();
	}
	else
	{
		// If we have no scope, then use the transient package and the raw class name
		Package = GetTransientPackage();
		TypeName = GetBaseName();
	}

	return {Package, TypeName, FName(TypeName)};
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
