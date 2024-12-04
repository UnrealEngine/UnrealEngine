// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMEnumeration.h"
#include "Async/ExternalMutex.h"
#include "UObject/CoreRedirects.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMEnumerator.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMVerse.h"
#include "VerseVM/VVMVerseEnum.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VEnumeration)
TGlobalTrivialEmergentTypePtr<&VEnumeration::StaticCppClassInfo> VEnumeration::GlobalTrivialEmergentType;

template <typename TVisitor>
void VEnumeration::VisitReferencesImpl(TVisitor& Visitor)
{
	if constexpr (TVisitor::bIsAbstractVisitor)
	{
		uint64 ScratchNumEnumerators = NumEnumerators;
		Visitor.BeginArray(TEXT("Enumerators"), ScratchNumEnumerators);
		for (uint32 Index = 0; Index < NumEnumerators; ++Index)
		{
			Visitor.VisitObject(TEXT(""), [this, &Visitor, Index] {
				Visitor.Visit(Enumerators[Index], TEXT("Enumerator"));
			});
		}
		Visitor.EndArray();
	}
	else
	{
		for (uint32 Index = 0; Index < NumEnumerators; ++Index)
		{
			Visitor.Visit(Enumerators[Index], TEXT("Enumerator"));
		}
	}
}

VEnumeration::VEnumeration(FAllocationContext Context, VPackage* InPackage, VArray* InRelativePath, VArray* InEnumName, VArray* InAttributeIndices, VArray* InAttributes, UEnum* InImportEnum, bool bInNative, const TArray<VEnumerator*>& InEnumerators)
	: VNamedType(Context, &GlobalTrivialEmergentType.Get(Context), InPackage, InRelativePath, InEnumName, InAttributeIndices, InAttributes, InImportEnum, bInNative)
	, NumEnumerators(InEnumerators.Num())
{
	for (VEnumerator* Enumerator : InEnumerators)
	{
		V_DIE_UNLESS(Enumerator->GetIntValue() >= 0 && Enumerator->GetIntValue() < int32(NumEnumerators));
		new (&Enumerators[Enumerator->GetIntValue()]) TWriteBarrier<VEnumerator>(Context, Enumerator);
	}

	if (InImportEnum != nullptr)
	{
		if (UVerseEnum* UeEnum = Cast<UVerseEnum>(InImportEnum))
		{
			if (EnumHasAnyFlags(UeEnum->VerseEnumFlags, EVerseEnumFlags::UHTNative))
			{
				UeEnum->Enumeration.Set(Context, this);
			}
		}
	}
}

UEnum* VEnumeration::CreateUEType(FAllocationContext Context)
{
	ensure(!HasUEType()); // Caller must ensure that this is not already set

	// Create the new UEnumeration/UScriptStruct object

	IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
	check(Environment);

	// Create package for the enumeration
	UPackage* UePackage = Package->GetOrCreateUPackage(Context);

	AddRedirect(ECoreRedirectFlags::Type_Enum);

	TUtf8StringBuilder<Names::DefaultNameLength> UeName;
	AppendMangledName(UeName);

	TUtf8StringBuilder<Names::DefaultNameLength> QualifiedName;
	AppendQualifiedName(QualifiedName);

	// Create the UE enum
	UVerseEnum* UeEnum = NewObject<UVerseEnum>(UePackage, FName(UeName), RF_Public /* | RF_Transient*/);
	AssociatedUEType.Set(Context, UeEnum);
	UeEnum->Enumeration.Set(Context, this);
	if (IsNativeBound())
	{
		UeEnum->VerseEnumFlags |= EVerseEnumFlags::NativeBound;
	}

#if WITH_EDITOR
	UeEnum->SetMetaData(TEXT("IsBlueprintBase"), TEXT("false"));
#endif

	// Initialize the UVerseEnum
	TArray<TPair<FName, int64>> NameValuePairs;
	// TODO: Initialize the enumerator array - currently not used
	UeEnum->Initialize(FUtf8String(QualifiedName), MoveTemp(NameValuePairs), UEnum::ECppForm::EnumClass);
	UeEnum->CppType = FString(UeName);

	return UeEnum;
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
