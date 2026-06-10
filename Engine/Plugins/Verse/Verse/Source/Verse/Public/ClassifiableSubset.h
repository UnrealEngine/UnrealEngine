// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Verse.Verse.gen.h"
#include "Verse.classifiable_subset.gen.h"
#include "Verse.classifiable_subset_key.gen.h"
#include "Verse.classifiable_subset_var.gen.h"

#define UE_API VERSE_API

class FClassifiableSubsetCustomization;
struct FVerseValue;

namespace verse
{
	class diagnostic;
	class classifiable_subset_var;
	class classifiable_subset_key;
}

namespace verse
{

class classifiable_subset : public UObject
{
	CLASSIFIABLE_SUBSET_DEF()

public:
	UE_API TNonNullPtr<diagnostic> GetDiagnostic();

private:
	friend TNonNullPtr<classifiable_subset> verse::Verse::MakeClassifiableSubset(TArray<FVerseValue, FDefaultAllocator> const&);
	friend TNonNullPtr<classifiable_subset_key> verse::Verse::operator_U_2eAdd_U(TNonNullPtr<verse::classifiable_subset_var>, FVerseValue const&);
	friend TOptional<EVerseTrue> verse::Verse::operator_U_2eRemove_U(TNonNullPtr<verse::classifiable_subset_var>, TNonNullPtr<classifiable_subset_key>);
	friend TNonNullPtr<classifiable_subset> verse::Verse::operator_U_2b_U(TNonNullPtr<classifiable_subset>, TNonNullPtr<classifiable_subset>);
	friend TNonNullPtr<classifiable_subset> verse::Verse::operator_U_2eFilterByType_U(TNonNullPtr<classifiable_subset>, castable_type);
	friend FClassifiableSubsetCustomization;

	using ElementKeyMap = TMap<TNonNullPtr<verse::classifiable_subset_key>, FVerseValue>;
	TVal<ElementKeyMap> Elements;
};

class classifiable_subset_key : public UObject
{
	CLASSIFIABLE_SUBSET_KEY_DEF()
			
public:
	UE_API TNonNullPtr<diagnostic> GetDiagnostic();
};

// TODO: remove once `ref` keyword exists, https://jira.it.epicgames.com/browse/SOL-7982.
class classifiable_subset_var : public UObject
{
	CLASSIFIABLE_SUBSET_VAR_DEF()

	UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

public:
	UE_API TNonNullPtr<classifiable_subset> Read();
	UE_API void Write(TNonNullPtr<classifiable_subset> InSet);

private:
	TPtr<TNonNullPtr<classifiable_subset>> TheActualSubset{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

}

#undef UE_API
