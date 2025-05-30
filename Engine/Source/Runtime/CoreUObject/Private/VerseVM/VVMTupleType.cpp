// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMTupleType.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMVerse.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VTupleType);
TGlobalTrivialEmergentTypePtr<&VTupleType::StaticCppClassInfo> VTupleType::GlobalTrivialEmergentType;

template <typename TVisitor>
void VTupleType::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(MangledName, TEXT("MangledName"));
	Visitor.Visit(Elements, NumElements, TEXT("Elements"));

	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);
	Visitor.Visit(AssociatedUStructs, TEXT("AssociatedUStructs"));
}

void VTupleType::SerializeLayout(FAllocationContext Context, VTupleType*& This, FStructuredArchiveVisitor& Visitor)
{
	FUtf8String MangledNameString;
	int32 NumElements = 0;
	if (!Visitor.IsLoading())
	{
		MangledNameString = This->MangledName->AsStringView();
		NumElements = This->NumElements;
	}

	Visitor.Visit(MangledNameString, TEXT("MangledName"));
	Visitor.Visit(NumElements, TEXT("NumElements"));
	if (Visitor.IsLoading())
	{
		VUniqueString& MangledName = VUniqueString::New(Context, MangledNameString);
		bool bNew = false;
		This = &VTupleType::New(Context, *GlobalProgram, MangledName, NumElements, bNew);
	}
}

void VTupleType::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	// This will run regardless of whether this is the first package to deserialize this tuple,
	// but that's okay because they're the same element types for all packages.
	Visitor.Visit(Elements, NumElements, TEXT("Elements"));
}

VTupleType& VTupleType::New(FAllocationContext Context, VProgram& Program, VUniqueString& InMangledName, int32 InNumElements, bool& bOutNew)
{
	if (VTupleType* TupleTypeEntry = Program.LookupTupleType(Context, InMangledName))
	{
		bOutNew = false;
		return *TupleTypeEntry;
	}
	bOutNew = true;

	size_t NumBytes = offsetof(VTupleType, Elements) + InNumElements * sizeof(Elements[0]);
	VTupleType* TupleType = new (Context.Allocate(FHeap::DestructorSpace, NumBytes)) VTupleType(Context, InMangledName, InNumElements);
	Program.AddTupleType(Context, InMangledName, *TupleType);
	return *TupleType;
}

void VTupleType::AddUStruct(FAllocationContext Context, UPackage* Package, UVerseStruct* Struct)
{
	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);
	AssociatedUStructs.Add({Context, Package}, {Context, Struct});
}

UVerseStruct* VTupleType::CreateUStruct(FAllocationContext Context, VPackage* Scope, bool bIsInstanced)
{
	IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
	check(Environment);

	// Create package for the struct
	UPackage* Package = Scope->GetOrCreateUPackage(Context);

	// Create the UE struct
	UVerseStruct* UeStruct = NewObject<UVerseStruct>(Package, FName(MangledName->AsStringView()), RF_Public /* | RF_Transient*/);
	AddUStruct(Context, Package, UeStruct);

	UeStruct->VerseClassFlags |= VCLASS_Tuple;

#if WITH_EDITOR
	UeStruct->SetMetaData(TEXT("IsBlueprintBase"), TEXT("false"));
#endif

	// Generate properties
	FField::FLinkedListBuilder PropertyListBuilder(&UeStruct->ChildProperties);
	for (int32 Index = 0; Index < NumElements; ++Index)
	{
		VValue TypeValue = Elements[Index].Follow();
		V_DIE_IF(TypeValue.IsPlaceholder());

		VType& ElementType = TypeValue.StaticCast<VType>();
		FProperty* FieldProperty = Environment->CreateProperty(Context, Scope, UeStruct, FUtf8String::Printf("Elem%d", Index), FUtf8String::Printf("Elem%d", Index), &ElementType, true, bIsInstanced);
		PropertyListBuilder.AppendNoTerminate(*FieldProperty);
	}

	// Finalize struct
	UeStruct->Bind();
	UeStruct->StaticLink(/*bRelinkExistingProperties =*/true);

	return UeStruct;
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
