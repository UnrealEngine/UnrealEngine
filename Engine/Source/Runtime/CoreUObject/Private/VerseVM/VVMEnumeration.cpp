// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMEnumeration.h"
#include "Async/ExternalMutex.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMEnumerator.h"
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

void VEnumeration::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	Builder << GetName();
}

VEnumeration::VEnumeration(FAllocationContext Context, VPackage* InScope, VArray* InAttributeIndices, VArray* InAttributes, UEnum* InImportEnum, VArray* InName, VArray* InUEMangledName, bool bInNative, const TArray<VEnumerator*>& InEnumerators)
	: VNamedType(Context, &GlobalTrivialEmergentType.Get(Context), InScope, InAttributeIndices, InAttributes, InImportEnum, InName, InUEMangledName, bInNative)
	, NumEnumerators(InEnumerators.Num())
{
	for (VEnumerator* Enumerator : InEnumerators)
	{
		V_DIE_UNLESS(Enumerator->GetIntValue() >= 0 && Enumerator->GetIntValue() < int32(NumEnumerators));
		new (&Enumerators[Enumerator->GetIntValue()]) TWriteBarrier<VEnumerator>(Context, Enumerator);
	}
}

UEnum* VEnumeration::CreateUEType(FAllocationContext Context)
{
	ensure(!HasUEType()); // Caller must ensure that this is not already set

	// Create the new UEnumeration/UScriptStruct object

	IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
	check(Environment);

	// Create package for the enumeration
	FPackageInfo PackageInfo = GetOrCreateUPackage(Context);

	// Create the UE enum
	UVerseEnum* UeEnum = NewObject<UVerseEnum>(PackageInfo.Package, PackageInfo.TypeFName, RF_Public /* | RF_Transient*/);
	SetUEType(Context, UeEnum);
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
	UeEnum->Initialize(FUtf8String(GetName()), MoveTemp(NameValuePairs), UEnum::ECppForm::EnumClass);
	UeEnum->CppType = FString(PackageInfo.TypeName);

	return UeEnum;
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
