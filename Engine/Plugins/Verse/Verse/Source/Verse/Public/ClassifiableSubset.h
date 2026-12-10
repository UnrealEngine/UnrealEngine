// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Verse.h"
#include "VerseDiagnostic.h"
#include "ClassifiableSubset.generated.h"

#define UE_API VERSE_API

class FClassifiableSubsetCustomization;
struct FVerseValue;

namespace verse
{
class Verse_Verse_org_Verse_module_impl;
class diagnostic;
class classifiable_subset;
class classifiable_subset_var;
class classifiable_subset_key;
}

namespace verse
{

UCLASS(MinimalAPI, Verse = (name = "classifiable_subset", module = "Verse"))
class classifiable_subset : public UObject VINTERFACES(verse::Idiagnosable)
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, override, read_only))
	UE_API virtual TNonNullPtr<verse::diagnostic> GetDiagnostic() override;

	using ElementKeyMap = TMap<TNonNullPtr<verse::classifiable_subset_key>, FVerseValue>;

private:
	friend TNonNullPtr<classifiable_subset> verse::Verse::MakeClassifiableSubset(TArray<FVerseValue> const&);
	friend TNonNullPtr<classifiable_subset_key> verse::Verse::operator_U_2eAdd_U(TNonNullPtr<verse::classifiable_subset_var>, FVerseValue const&);
	friend TOptional<EVerseTrue> verse::Verse::operator_U_2eRemove_U(TNonNullPtr<verse::classifiable_subset_var>, TNonNullPtr<classifiable_subset_key>);
	friend TNonNullPtr<classifiable_subset> verse::Verse::operator_U_2b_U(TNonNullPtr<classifiable_subset>, TNonNullPtr<classifiable_subset>);
	friend TNonNullPtr<classifiable_subset> verse::Verse::operator_U_2eFilterByType_U(TNonNullPtr<classifiable_subset>, castable_type);
	friend class Verse_Verse_org_Verse_module_impl;

public:
	UPROPERTY()
	TVal<TMap<TNonNullPtr<verse::classifiable_subset_key>, FVerseValue>> Elements;
};
	
UCLASS(MinimalAPI, Verse = (name = "classifiable_subset_key", module = "Verse"))
class classifiable_subset_key : public UObject VINTERFACES(verse::Idiagnosable)
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, override, read_only))
	UE_API virtual TNonNullPtr<verse::diagnostic> GetDiagnostic() override;
};

UCLASS(MinimalAPI, Verse = (name = "classifiable_subset_var", module = "Verse"))
class classifiable_subset_var : public UObject VINTERFACES(verse::Idiagnosable)
{
	GENERATED_BODY()

public:
	UE_API static void AddReferencedObjects(UObject * InThis, FReferenceCollector & Collector);

	UFUNCTION(Verse = (verse_callable))
	UE_API TNonNullPtr<verse::classifiable_subset> Read(); 

	UFUNCTION(Verse = (verse_callable, name = "Write(:(/Verse.org/Verse:)classifiable_subset(element_type))"))
	UE_API void Write(TNonNullPtr<verse::classifiable_subset> InSet);

private:
	TPtr<TNonNullPtr<classifiable_subset>> TheActualSubset{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

}

#undef UE_API
