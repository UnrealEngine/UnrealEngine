// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetProfileBuilder.h"
#include "MassIrisReplicationSettings.h"
#include "MassNetTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

namespace UE::MassNetExclusions::Private
{
	/**
	 * Produce the candidate reflection-name keys for an authored fragment name. Authors may write
	 * either the C++ name with a leading type prefix ("FTransformFragment") or the prefix-less
	 * reflection name UScriptStruct::GetName() returns ("TransformFragment"). We cannot know at parse
	 * time which form is the real reflection name (the type may not be loaded yet, and the parse
	 * result is cached - see GetProjectDefault), so we register BOTH candidates and let the actual
	 * fragment's GetFName() select the matching one at scan time:
	 *  - the verbatim trimmed name, and
	 *  - the name with a single leading U/A/F/S/I prefix removed, when followed by an uppercase letter.
	 *
	 * "FTransformFragment" -> { "FTransformFragment", "TransformFragment" }; an already-prefix-less
	 * "TransformFragment" yields a single key (no prefix to strip); "IKFragment" ->
	 * { "IKFragment", "KFragment" } so the real "IKFragment" matches regardless of load order.
	 *
	 * Registering both keys is load-order independent and identical on server and client (same parse,
	 * same INI), so the exclusion set and the SchemaId it feeds agree by construction - no dependency
	 * on which types happen to be loaded at parse time.
	 *
	 * Cost: a rare over-match if two distinct loaded fragments' reflection names differ only by such a
	 * leading prefix letter (a real "FFoo" alongside a real prefix-less "FFoo"). The stray key then
	 * also lands on the unintended fragment. This is symmetric across the wire (same parse, same maps)
	 * so it never diverges the SchemaId, but it can silently drop / ReplicateOnce-flip a same-named
	 * property on that unintended fragment. Author the prefix-less reflection form in the INI to avoid
	 * registering the speculative second key when that ambiguity is a concern.
	 */
	static void FragmentNameCandidates(const FString& AuthoredFragment, TArray<FName>& OutKeys)
	{
		const FString Trimmed = AuthoredFragment.TrimStartAndEnd();
		OutKeys.Add(FName(*Trimmed));
		if (Trimmed.Len() >= 2)
		{
			const TCHAR First = Trimmed[0];
			const TCHAR Second = Trimmed[1];
			const bool bIsTypePrefix = (First == TEXT('F') || First == TEXT('U') || First == TEXT('A')
				|| First == TEXT('S') || First == TEXT('I'));
			if (bIsTypePrefix && FChar::IsUpper(Second))
			{
				OutKeys.AddUnique(FName(*Trimmed.RightChop(1)));
			}
		}
	}

	/**
	 * Split "FragmentType::Property" into (raw trimmed fragment string, property name). Returns false
	 * if malformed. The fragment is returned raw (not normalized) so the caller can register both
	 * candidate keys via FragmentNameCandidates - see the load-order note there.
	 */
	static bool SplitQualified(const FString& Entry, FString& OutFragmentRaw, FName& OutProperty)
	{
		FString FragPart;
		FString PropPart;
		if (!Entry.Split(TEXT("::"), &FragPart, &PropPart))
		{
			return false;
		}
		FragPart.TrimStartAndEndInline();
		PropPart.TrimStartAndEndInline();
		if (FragPart.IsEmpty() || PropPart.IsEmpty())
		{
			return false;
		}
		// Split defaults to FromStart, so a triple-qualified entry like "FFrag::Sub::Prop" leaves
		// "Sub::Prop" in PropPart. A property name never contains "::", so treat that as malformed
		// rather than silently keying off a bogus property name.
		if (PropPart.Contains(TEXT("::")))
		{
			return false;
		}
		OutFragmentRaw = FragPart;
		OutProperty = FName(*PropPart);
		return true;
	}

	/** Set of all loaded fragment-type reflection names, for unmatched-entry validation. */
	static TSet<FName> GatherLoadedFragmentNames()
	{
		TSet<FName> Names;
		for (TObjectIterator<UScriptStruct> It; It; ++It)
		{
			Names.Add(It->GetFName());
		}
		return Names;
	}

	// Warn only if NONE of the candidate keys names a currently-loaded type. Diagnostic only - the
	// keys are registered regardless, so an entry whose type loads AFTER parse still matches at scan
	// time; this warning is therefore load-order sensitive (it can fire for a valid entry whose type
	// is not yet loaded) while the classification itself is not. Correctness does not depend on it.
	static void WarnIfNoCandidateLoaded(const FString& AuthoredFragment, const TArray<FName>& Keys
		, const TSet<FName>& LoadedNames, const TCHAR* ListName)
	{
		for (const FName Key : Keys)
		{
			if (LoadedNames.Contains(Key))
			{
				return;
			}
		}
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[Exclusions] %s entry fragment '%s' resolves to no loaded fragment type at parse time - "
				 "check the name (both the C++ 'FFoo' and reflection 'Foo' forms are accepted). Entry has no "
				 "effect unless the type loads later.")
			, ListName, *AuthoredFragment);
	}
}

bool FMassNetReplicationExclusions::IsFragmentExcluded(const UScriptStruct* FragmentType) const
{
	return FragmentType != nullptr && ExcludedFragments.Contains(FragmentType->GetFName());
}

bool FMassNetReplicationExclusions::IsPropertyExcluded(const UScriptStruct* FragmentType, const FProperty* Property) const
{
	if (FragmentType == nullptr || Property == nullptr)
	{
		return false;
	}
	const TSet<FName>* Props = ExcludedPropsByFragment.Find(FragmentType->GetFName());
	return Props != nullptr && Props->Contains(Property->GetFName());
}

bool FMassNetReplicationExclusions::IsPropertyReplicateOnce(const UScriptStruct* FragmentType, const FProperty* Property) const
{
	if (FragmentType == nullptr || Property == nullptr)
	{
		return false;
	}
	const TSet<FName>* Props = ReplicateOnceByFragment.Find(FragmentType->GetFName());
	return Props != nullptr && Props->Contains(Property->GetFName());
}

FMassNetReplicationExclusions FMassNetReplicationExclusions::Parse(const UMassIrisReplicationSettings& Settings)
{
	using namespace UE::MassNetExclusions::Private;

	FMassNetReplicationExclusions Result;

	// Gathering loaded names is only for diagnostics; skip the O(structs) scan when nothing to validate.
	// Only the property lists need it (their fragment names are authored as strings); ExcludedFragments
	// is picked by type so it cannot name a non-existent fragment.
	const bool bHasAnyEntries = Settings.ExcludedProperties.Num() > 0
		|| Settings.ReplicateOnceProperties.Num() > 0;
	const TSet<FName> LoadedNames = bHasAnyEntries ? GatherLoadedFragmentNames() : TSet<FName>();

	for (const FInstancedStruct& Entry : Settings.ExcludedFragments)
	{
		// Type-picked, so we key directly off the chosen UScriptStruct's reflection name - no string
		// normalization needed. Unset entries (a blank dropdown row) are skipped.
		if (const UScriptStruct* FragmentType = Entry.GetScriptStruct())
		{
			Result.ExcludedFragments.Add(FragmentType->GetFName());
		}
	}

	for (const FString& Entry : Settings.ExcludedProperties)
	{
		FString FragRaw;
		FName Prop;
		if (!SplitQualified(Entry, FragRaw, Prop))
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[Exclusions] ExcludedProperties entry '%s' is malformed (expected 'FragmentType::Property'). Ignored.")
				, *Entry);
			continue;
		}
		TArray<FName> Keys;
		FragmentNameCandidates(FragRaw, Keys);
		WarnIfNoCandidateLoaded(FragRaw, Keys, LoadedNames, TEXT("ExcludedProperties"));
		for (const FName Key : Keys)
		{
			Result.ExcludedPropsByFragment.FindOrAdd(Key).Add(Prop);
		}
	}

	for (const FString& Entry : Settings.ReplicateOnceProperties)
	{
		FString FragRaw;
		FName Prop;
		if (!SplitQualified(Entry, FragRaw, Prop))
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[Exclusions] ReplicateOnceProperties entry '%s' is malformed (expected 'FragmentType::Property'). Ignored.")
				, *Entry);
			continue;
		}
		TArray<FName> Keys;
		FragmentNameCandidates(FragRaw, Keys);
		WarnIfNoCandidateLoaded(FragRaw, Keys, LoadedNames, TEXT("ReplicateOnceProperties"));
		for (const FName Key : Keys)
		{
			Result.ReplicateOnceByFragment.FindOrAdd(Key).Add(Prop);
		}
	}

	return Result;
}

const FMassNetReplicationExclusions& FMassNetReplicationExclusions::GetProjectDefault()
{
	// Built once from the settings CDO on first use, then reused. Game-thread only (the consumers -
	// the registration processor and the client net-receive instantiation - are both GT-only), so
	// no synchronization is needed on this static.
	static const FMassNetReplicationExclusions Cached =
		Parse(*GetDefault<UMassIrisReplicationSettings>());
	return Cached;
}
