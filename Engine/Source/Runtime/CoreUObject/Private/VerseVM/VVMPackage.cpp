// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMPackage.h"
#include "Containers/AnsiString.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "Templates/Casts.h"
#include "UObject/Package.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMProgram.h"
#include "VerseVM/VVMTupleType.h"
#include "VerseVM/VVMVerse.h"
#include "VerseVM/VVMWeakCellMap.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VPackage);
TGlobalTrivialEmergentTypePtr<&VPackage::StaticCppClassInfo> VPackage::GlobalTrivialEmergentType;

UPackage* VPackage::GetUPackage(const TCHAR* UEPackageName) const
{
	return GetUPackageInternal(StringCast<UTF8CHAR>(UEPackageName));
}

UPackage* VPackage::GetOrCreateUPackage(FAllocationContext Context, const TCHAR* UEPackageName)
{
	auto Utf8PackageName = StringCast<UTF8CHAR>(UEPackageName);
	UPackage* Package = GetUPackageInternal(Utf8PackageName);
	if (Package == nullptr)
	{
		IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
		ensure(Environment);
		FString ScratchSpace;
		Package = Environment->CreateUPackage(Context, UEPackageName);
		UPackages.AddValue(Context, Utf8PackageName, VValue(Package));
	}
	return Package;
}

void VPackage::NotifyUsedTupleType(FAllocationContext Context, VTupleType* TupleType)
{
	if (!UsedTupleTypes)
	{
		UsedTupleTypes.Set(Context, VWeakCellMap::New(Context));
	}
	UsedTupleTypes->Add(Context, TupleType, TupleType);
}

void VPackage::NotifyUsedImport(FAllocationContext Context, VNamedType* TypeWithImport)
{
	if (!UsedImports)
	{
		UsedImports.Set(Context, &VMutableArray::New(Context, 0, 8, EArrayType::VValue));
	}
	UsedImports->AddValue(Context, *TypeWithImport);
	Program->AddImport(Context, *TypeWithImport);
}

UPackage* VPackage::GetUPackage(uint32 Index) const
{
	VValue PackageValue = UPackages.GetValue(Index);
	return PackageValue.IsUObject() ? CastChecked<UPackage>(PackageValue.AsUObject()) : nullptr;
}

UPackage* VPackage::GetUPackageInternal(FUtf8StringView UEPackageName) const
{
	VValue PackageValue = UPackages.Lookup(UEPackageName);
	return PackageValue.IsUObject() ? Cast<UPackage>(PackageValue.AsUObject()) : nullptr;
}

template <typename TVisitor>
void VPackage::VisitReferencesImpl(TVisitor& Visitor)
{
	Definitions.Visit(Visitor, TEXT("Definitions"));
	if (FVersionedDigest* DigestVariant = DigestVariants[(int)EDigestVariant::PublicAndEpicInternal].GetPtrOrNull())
	{
		Visitor.Visit(DigestVariant->Code, TEXT("PublicAndEpicInternalDigest.Code"));
	}
	if (FVersionedDigest* DigestVariant = DigestVariants[(int)EDigestVariant::PublicOnly].GetPtrOrNull())
	{
		Visitor.Visit(DigestVariant->Code, TEXT("PublicOnlyDigest.Code"));
	}
	Visitor.Visit(Program, TEXT("Program"));
	Visitor.Visit(PackageName, TEXT("PackageName"));
	Visitor.Visit(UsedTupleTypes, TEXT("UsedTupleTypes"));
	Visitor.Visit(UsedImports, TEXT("UsedImports"));
	UPackages.Visit(Visitor, TEXT("UPackages"));
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
