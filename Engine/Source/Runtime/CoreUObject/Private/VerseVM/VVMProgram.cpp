// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMProgram.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMMap.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VProgram);
TGlobalTrivialEmergentTypePtr<&VProgram::StaticCppClassInfo> VProgram::GlobalTrivialEmergentType;

template <typename TVisitor>
void VProgram::VisitReferencesImpl(TVisitor& Visitor)
{
	PackageMap.Visit(Visitor, TEXT("PackageMap"));
	TupleTypeMap.Visit(Visitor, TEXT("TupleTypeMap"));
	Visitor.Visit(ImportMap, TEXT("ImportMap"));
	Visitor.Visit(Intrinsics, TEXT("Intrinsics"));
}

void VProgram::ResetPackages(FAllocationContext Context)
{
	PackageMap.Reset(Context);
	TupleTypeMap.Reset(Context);
	ImportMap.Reset();
}

void VProgram::AddImport(FAllocationContext Context, VNamedType& TypeWithImport)
{
	if (!ImportMap)
	{
		ImportMap.Set(Context, &VMapBase::New<VMutableMap>(Context, 32));
	}

	ImportMap->Add(Context, VValue(TypeWithImport.GetUETypeChecked<UField>()), VValue(TypeWithImport));
}

Verse::VNamedType* VProgram::LookupImport(FAllocationContext Context, UField* ImportedType) const
{
	if (!ImportMap)
	{
		return nullptr;
	}

	VValue FoundImport = ImportMap->Find(Context, VValue(ImportedType));
	if (!FoundImport)
	{
		return nullptr;
	}

	return &FoundImport.StaticCast<VNamedType>();
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
