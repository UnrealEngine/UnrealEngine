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
	 * Strip a single leading UE type prefix (U/A/F/S/I) when followed by an uppercase letter, returning
	 * the prefix-less form; a name with no such prefix is returned unchanged ("FFoo" -> "Foo", "Foo" ->
	 * "Foo", "IKFragment" -> "KFragment"). Shared by FragmentNameCandidates (to build keys) and the
	 * conflict diagnostic (to canonicalize a key so an authored conflict warns once, not once per
	 * candidate key).
	 */
	static FName StripSingleTypePrefix(const FName Name)
	{
		const FString NameString = Name.ToString();
		if (NameString.Len() >= 2)
		{
			const TCHAR First = NameString[0];
			const TCHAR Second = NameString[1];
			const bool bIsTypePrefix = (First == TEXT('F') || First == TEXT('U') || First == TEXT('A')
				|| First == TEXT('S') || First == TEXT('I'));
			if (bIsTypePrefix && FChar::IsUpper(Second))
			{
				return FName(*NameString.RightChop(1));
			}
		}
		return Name;
	}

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
		const FName Verbatim(*AuthoredFragment.TrimStartAndEnd());
		OutKeys.Add(Verbatim);
		const FName Stripped = StripSingleTypePrefix(Verbatim);
		if (Stripped != Verbatim)
		{
			OutKeys.AddUnique(Stripped);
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
	// Keyed by the module-qualified path name (not the short FName). ExcludedFragments is type-picked
	// (the settings hand us the exact UScriptStruct), so we key by path to avoid excluding a
	// same-short-named fragment from a different module. This keys on the same path identity
	// ComputeSchemaId uses, but folded through FName (case-insensitive, NAME_SIZE-capped) rather than a
	// raw StrCrc32 of the string - self-consistent here (store and lookup both use FName(path)) and
	// fine for ASCII /Script/... paths, just not byte-identical to ComputeSchemaId's hashing.
	// The per-property maps below stay short-name-keyed: they are parsed from INI strings where the
	// path cannot be known.
	return FragmentType != nullptr && ExcludedFragments.Contains(FName(*FragmentType->GetPathName()));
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
		// Type-picked, so we key off the chosen UScriptStruct's module-qualified PATH name (see
		// IsFragmentExcluded for why path, not short name). No string normalization needed.
		if (const UScriptStruct* FragmentType = Entry.GetScriptStruct())
		{
			Result.ExcludedFragments.Add(FName(*FragmentType->GetPathName()));
		}
		else
		{
			// A blank/unset picker row resolves to no struct. Warn instead of silently dropping it so
			// the author notices a row they left empty (or one whose type failed to load at config import).
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[Exclusions] An ExcludedFragments entry is unset (no fragment type chosen) - ignored. "
					 "Remove the blank row or pick a fragment type."));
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

	// Conflict diagnostic: a property listed in BOTH ExcludedProperties and ReplicateOnceProperties is
	// dropped entirely - ScanFragment tests exclusion before ReplicateOnce - so the ReplicateOnce entry
	// is dead. Warn so the author learns their ReplicateOnce designation has no effect.
	//
	// De-dup on the prefix-stripped (fragment, property) pair: an authored conflict in the prefixed
	// form expands to both candidate keys ({FFoo, Foo}) in both maps, which would otherwise warn twice
	// for the one authored conflict. Canonicalizing on the stripped name collapses those to one warning
	// (and prints the prefix-less name, so the message is stable across authoring forms).
	TSet<TPair<FName, FName>> WarnedConflicts;
	for (const TPair<FName, TSet<FName>>& RepOncePair : Result.ReplicateOnceByFragment)
	{
		const TSet<FName>* ExcludedProps = Result.ExcludedPropsByFragment.Find(RepOncePair.Key);
		if (ExcludedProps == nullptr)
		{
			continue;
		}
		const FName CanonicalFragment = StripSingleTypePrefix(RepOncePair.Key);
		for (const FName PropName : RepOncePair.Value)
		{
			if (!ExcludedProps->Contains(PropName))
			{
				continue;
			}
			const TPair<FName, FName> ConflictKey = MakeTuple(CanonicalFragment, PropName);
			if (WarnedConflicts.Contains(ConflictKey))
			{
				continue;
			}
			WarnedConflicts.Add(ConflictKey);
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[Exclusions] '%s::%s' is in BOTH ExcludedProperties and ReplicateOnceProperties; "
					 "exclusion wins, so the ReplicateOnce entry is ignored.")
				, *CanonicalFragment.ToString(), *PropName.ToString());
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
