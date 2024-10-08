// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMTupleType.h"
#include "VerseVM/VVMEngineEnvironment.h"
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
	Visitor.Visit(UEMangledName, TEXT("UEMangledName"));

	TWriteBarrier<VPropertyType>* ElementTypes = GetElementTypes();
	if constexpr (TVisitor::bIsAbstractVisitor)
	{
		uint64 NumElementsScratch = NumElements;
		Visitor.BeginArray(TEXT("ElementTypes"), NumElementsScratch);
		for (uint32 Index = 0; Index < NumElements; ++Index)
		{
			Visitor.Visit(ElementTypes[Index], TEXT("ElementType"));
		}
		Visitor.EndArray();

		uint64 NumAssociatedUStructs = AssociatedUStructs.Num();
		Visitor.BeginMap(TEXT("AssociatedUStructs"), NumAssociatedUStructs);
		for (auto It = AssociatedUStructs.CreateIterator(); It; ++It)
		{
			Visitor.VisitPair([&Visitor, &It] {
				if (Visitor.IsMarked(It->Key.Get(), TEXT("Key")))
				{
					Visitor.Visit(It->Value, TEXT("Value"));
				}
			});
		}
		Visitor.EndMap();
	}
	else
	{
		for (uint32 Index = 0; Index < NumElements; ++Index)
		{
			Visitor.Visit(ElementTypes[Index], TEXT("ElementType"));
		}

		UE::FExternalMutex ExternalMutex(Mutex);
		UE::TUniqueLock Lock(ExternalMutex);
		Visitor.Visit(AssociatedUStructs, TEXT("AssociatedUStructs"));
	}
}

UVerseStruct* VTupleType::CreateUStruct(FAllocationContext Context, VPackage* Scope)
{
	IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
	check(Environment);

	// Create package for the struct
	EVersePackageType PackageType;
	FString PackageName = Verse::FPackageName::GetUClassPackagePath(*Scope->GetName().AsString(), *FString(GetUEMangledName().AsStringView()), &PackageType);
	UPackage* Package = Scope->GetOrCreateUPackage(Context, *PackageName);

	// Create the UE struct
	UVerseStruct* UeStruct = NewObject<UVerseStruct>(Package, FName(GetUEMangledName().AsStringView()), RF_Public /* | RF_Transient*/);
	{
		UE::FExternalMutex ExternalMutex(Mutex);
		UE::TUniqueLock Lock(ExternalMutex);
		AssociatedUStructs.Add({Context, Scope}, {Context, UeStruct});
	}

	UeStruct->VerseClassFlags |= VCLASS_Tuple;

#if WITH_EDITOR
	UeStruct->SetMetaData(TEXT("IsBlueprintBase"), TEXT("false"));
#endif

	// Generate properties
	FField::FLinkedListBuilder PropertyListBuilder(&UeStruct->ChildProperties);
	for (uint32 Index = 0; Index < NumElements; ++Index)
	{
		FProperty* FieldProperty = Environment->CreateProperty(Context, Scope, UeStruct, FUtf8String::Printf("Elem%d", Index), GetElementTypes()[Index].Get(), true);
		PropertyListBuilder.AppendNoTerminate(*FieldProperty);
	}

	// Finalize struct
	UeStruct->Bind();
	UeStruct->StaticLink(/*bRelinkExistingProperties =*/true);

	return UeStruct;
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
