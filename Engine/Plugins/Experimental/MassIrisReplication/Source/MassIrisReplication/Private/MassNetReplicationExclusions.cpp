// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetProfileBuilder.h"
#include "Mass/EntityElementTypes.h"
#include "MassIrisReplicationSettings.h"
#include "MassNetTypes.h"
#include "HAL/IConsoleManager.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

namespace UE::MassNetExclusions::Private
{
	/**
	 * Latched when the project snapshot caches. Nothing invalidates that snapshot or the per-SchemaId
	 * profile caches, so later registrations cannot take effect and the registry ensures instead.
	 */
	static bool bProjectDefaultBuilt = false;

	/** Parse of the settings the latched snapshot was built from, to tell whether they changed since. */
	static FMassNetResolvedExclusions LatchedSettingsExclusions;

	enum class EParseDiagnostics : uint8
	{
		Log,
		Quiet,
	};

	/** Matches the ExcludedFragments picker filter (BaseStruct = MassFragment, ExcludeBaseStruct). */
	static bool IsExcludableFragmentType(const UScriptStruct& FragmentType)
	{
		return &FragmentType != FMassFragment::StaticStruct() && FragmentType.IsChildOf(FMassFragment::StaticStruct());
	}

	template <typename ElementType>
	static bool AreSetsEqual(const TSet<ElementType>& A, const TSet<ElementType>& B)
	{
		return A.Num() == B.Num() && A.Includes(B);
	}

	static bool ArePropertyMapsEqual(const TMap<FName, TSet<FName>>& A, const TMap<FName, TSet<FName>>& B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		for (const TPair<FName, TSet<FName>>& Pair : A)
		{
			const TSet<FName>* Other = B.Find(Pair.Key);
			if (!Other || !AreSetsEqual(Pair.Value, *Other))
			{
				return false;
			}
		}
		return true;
	}

	static bool AreResolvedExclusionsEqual(const FMassNetResolvedExclusions& A, const FMassNetResolvedExclusions& B)
	{
		return AreSetsEqual(A.ExcludedFragments, B.ExcludedFragments)
			&& ArePropertyMapsEqual(A.ExcludedPropsByFragment, B.ExcludedPropsByFragment)
			&& ArePropertyMapsEqual(A.ReplicateOnceByFragment, B.ReplicateOnceByFragment);
	}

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
	 * result is cached - see GetProjectDefaultUnresolved), so we register BOTH candidates and let the actual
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
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Exclusions] %ls entry fragment '%ls' resolves to no loaded fragment type at parse time - "
				 "check the name (both the C++ 'FFoo' and reflection 'Foo' forms are accepted). Entry has no "
				 "effect unless the type loads later."
			, ListName, *AuthoredFragment);
	}

	/**
	 * Write one rule into a snapshot's flat containers, ignoring its marker. Shared by the registry fold
	 * and by resolution so the two keying schemes (path name per fragment, short name per property) are
	 * spelled once.
	 *
	 * @todo Short-name keying means a registry rule aimed at one module's FFoo also matches a
	 * same-short-named FFoo from another module, silently dropping its same-named property. Symmetric
	 * across the wire, so it cannot diverge the SchemaId. Fix: fill path-keyed companion maps from
	 * TargetPath and OR them into the property lookups, leaving INI entries short-name-only.
	 */
	static void BakeEntry(const FMassNetScopedExclusionEntry& Entry, FMassNetResolvedExclusions& OutExclusions)
	{
		if (Entry.Property.IsNone())
		{
			// Checked here rather than in resolution because both the scoped and unconditional folds reach
			// this function, and only this one. There is nothing to ship once about a whole fragment, so
			// honouring the entry would silently widen it into a full exclusion.
			ensureMsgf(Entry.Kind == EMassNetScopedRuleKind::Exclude
				, TEXT("[Exclusions] Whole-fragment entry for '%s' from '%s' is marked ReplicateOnce, which applies only "
					 "per property. Treated as an exclusion.")
				, *Entry.TargetPath.ToString(), *Entry.SourceOwner.ToString());

			OutExclusions.ExcludedFragments.Add(Entry.TargetPath);
			return;
		}

		TMap<FName, TSet<FName>>& TargetMap = (Entry.Kind == EMassNetScopedRuleKind::Exclude)
			? OutExclusions.ExcludedPropsByFragment
			: OutExclusions.ReplicateOnceByFragment;
		TargetMap.FindOrAdd(Entry.TargetName).Add(Entry.Property);
	}

}

bool FMassNetResolvedExclusions::IsFragmentExcluded(const UScriptStruct* FragmentType) const
{
	// Keyed by the module-qualified path name (not the short FName). ExcludedFragments is type-picked
	// (the settings hand us the exact UScriptStruct), so we key by path to avoid excluding a
	// same-short-named fragment from a different module. This keys on the same path identity
	// ComputeSchemaId uses, but folded through FName (case-insensitive, NAME_SIZE-capped) rather than a
	// raw StrCrc32 of the string - self-consistent here (store and lookup both use FName(path)) and
	// fine for ASCII /Script/... paths, just not byte-identical to ComputeSchemaId's hashing.
	// The per-property maps stay short-name-keyed because an INI entry carries no path. Registry entries
	// land in them too, where the path IS known but goes unused - see the @todo on BakeEntry.
	if (FragmentType == nullptr || ExcludedFragments.IsEmpty())
	{
		return false;
	}

	// Stack-backed rather than GetPathName()'s FString return: this runs once per fragment per profile
	// build, and the empty-set early-out above means the overwhelmingly common case allocates nothing.
	TStringBuilder<256> PathBuilder;
	FragmentType->GetPathName(nullptr, PathBuilder);
	return ExcludedFragments.Contains(FName(PathBuilder.ToView()));
}

bool FMassNetResolvedExclusions::IsPropertyExcluded(const UScriptStruct* FragmentType, const FProperty* Property) const
{
	if (FragmentType == nullptr || Property == nullptr)
	{
		return false;
	}
	const TSet<FName>* Props = ExcludedPropsByFragment.Find(FragmentType->GetFName());
	return Props != nullptr && Props->Contains(Property->GetFName());
}

bool FMassNetResolvedExclusions::IsPropertyReplicateOnce(const UScriptStruct* FragmentType, const FProperty* Property) const
{
	if (FragmentType == nullptr || Property == nullptr)
	{
		return false;
	}
	const TSet<FName>* Props = ReplicateOnceByFragment.Find(FragmentType->GetFName());
	return Props != nullptr && Props->Contains(Property->GetFName());
}

namespace UE::MassNetExclusions::Private
{
	/** Parse behind FMassNetReplicationExclusions::Parse. Quiet skips the diagnostics, for comparisons and printing. */
	static FMassNetResolvedExclusions ParseSettings(const UMassIrisReplicationSettings& Settings, const EParseDiagnostics Diagnostics)
	{
		FMassNetResolvedExclusions Result;

		// Gathering loaded names is only for diagnostics; skip the O(structs) scan when nothing to validate.
		// Only the property lists need it (their fragment names are authored as strings); ExcludedFragments
		// is picked by type so it cannot name a non-existent fragment.
		const bool bHasAnyEntries = Settings.ExcludedProperties.Num() > 0
			|| Settings.ReplicateOnceProperties.Num() > 0;
		const bool bLog = Diagnostics == EParseDiagnostics::Log;
		const TSet<FName> LoadedNames = (bLog && bHasAnyEntries) ? GatherLoadedFragmentNames() : TSet<FName>();

		for (const FInstancedStruct& Entry : Settings.ExcludedFragments)
		{
			// Type-picked, so we key off the chosen UScriptStruct's module-qualified PATH name (see
			// IsFragmentExcluded for why path, not short name). No string normalization needed.
			if (const UScriptStruct* FragmentType = Entry.GetScriptStruct())
			{
				// The editor picker enforces this, but config text and script edits bypass it.
				if (IsExcludableFragmentType(*FragmentType))
				{
					Result.ExcludedFragments.Add(FName(*FragmentType->GetPathName()));
				}
				else if (bLog)
				{
					UE_LOGF(LogMassIrisReplication, Warning
						, "[Exclusions] ExcludedFragments entry '%ls' is not a type derived from FMassFragment - ignored."
						, *FragmentType->GetPathName());
				}
			}
			else if (bLog)
			{
				// A blank/unset picker row resolves to no struct. Warn instead of silently dropping it so
				// the author notices a row they left empty (or one whose type failed to load at config import).
				UE_LOGF(LogMassIrisReplication, Warning
					, "[Exclusions] An ExcludedFragments entry is unset (no fragment type chosen) - ignored. "
						 "Remove the blank row or pick a fragment type.");
			}
		}

		for (const FString& Entry : Settings.ExcludedProperties)
		{
			FString FragRaw;
			FName Prop;
			if (!SplitQualified(Entry, FragRaw, Prop))
			{
				if (bLog)
				{
					UE_LOGF(LogMassIrisReplication, Warning
						, "[Exclusions] ExcludedProperties entry '%ls' is malformed (expected 'FragmentType::Property'). Ignored."
						, *Entry);
				}
				continue;
			}
			TArray<FName> Keys;
			FragmentNameCandidates(FragRaw, Keys);
			if (bLog)
			{
				WarnIfNoCandidateLoaded(FragRaw, Keys, LoadedNames, TEXT("ExcludedProperties"));
			}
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
				if (bLog)
				{
					UE_LOGF(LogMassIrisReplication, Warning
						, "[Exclusions] ReplicateOnceProperties entry '%ls' is malformed (expected 'FragmentType::Property'). Ignored."
						, *Entry);
				}
				continue;
			}
			TArray<FName> Keys;
			FragmentNameCandidates(FragRaw, Keys);
			if (bLog)
			{
				WarnIfNoCandidateLoaded(FragRaw, Keys, LoadedNames, TEXT("ReplicateOnceProperties"));
			}
			for (const FName Key : Keys)
			{
				Result.ReplicateOnceByFragment.FindOrAdd(Key).Add(Prop);
			}
		}

		// A property in both lists is reported by ScanFragment, where the fragment and property are real rather
		// than candidate name keys.
		return Result;
	}
}

FMassNetResolvedExclusions FMassNetReplicationExclusions::Parse(const UMassIrisReplicationSettings& Settings)
{
	using namespace UE::MassNetExclusions::Private;

	return ParseSettings(Settings, EParseDiagnostics::Log);
}

FMassNetResolvedExclusions FMassNetReplicationExclusions::ResolveForFragmentSet(
	TConstArrayView<const UScriptStruct*> FragmentSet
	, TArray<FName>* OutArmedMarkers) const
{
	// Markers are matched by path name, not pointer, because the entries are deliberately pointer-free
	// (see FMassNetScopedExclusionEntry). Gathered once per build rather than per rule.
	TArray<FName> Paths;
	Paths.Reserve(FragmentSet.Num());
	TStringBuilder<256> PathBuilder;
	for (const UScriptStruct* FragmentType : FragmentSet)
	{
		if (FragmentType != nullptr)
		{
			PathBuilder.Reset();
			FragmentType->GetPathName(nullptr, PathBuilder);
			Paths.Add(FName(PathBuilder.ToView()));
		}
	}

	return ResolveForFragmentPaths(Paths, OutArmedMarkers);
}

FMassNetResolvedExclusions FMassNetReplicationExclusions::ResolveForFragmentPaths(
	TConstArrayView<FName> InFragmentPaths
	, TArray<FName>* OutArmedMarkers) const
{
	// By value rather than a caller-supplied scratch: the copy happens either way, and an owned result
	// cannot alias the snapshot it was resolved from.
	FMassNetResolvedExclusions Resolved = UnconditionalRules;

	const TSet<FName> FragmentPaths(InFragmentPaths);

	for (const FMassNetScopedExclusionEntry& Entry : ScopedRules)
	{
		// A marker-less entry would apply to every archetype, which is not what a scoped rule means; the
		// registry folds unconditional rules straight into the flat maps instead. Only a hand-built
		// snapshot can get here, so ensure rather than silently skipping.
		if (!ensureMsgf(!Entry.RequiresFragmentPath.IsNone()
			, TEXT("[Exclusions] Scoped entry for '%s' from '%s' has no marker; scoped rules require one. Register an "
				 "unconditional rule instead. Ignored.")
			, *Entry.TargetPath.ToString(), *Entry.SourceOwner.ToString()))
		{
			continue;
		}

		if (FragmentPaths.Contains(Entry.RequiresFragmentPath))
		{
			UE::MassNetExclusions::Private::BakeEntry(Entry, Resolved);
			if (OutArmedMarkers != nullptr)
			{
				OutArmedMarkers->AddUnique(Entry.RequiresFragmentPath);
			}
		}
	}

	return Resolved;
}

const FMassNetReplicationExclusions& FMassNetReplicationExclusions::GetProjectDefaultUnresolved()
{
	using namespace UE::MassNetExclusions::Private;

	// Built once on first use, then reused. Game-thread only, so the static needs no synchronization.
	// INI and programmatic rules union, so an existing DefaultMass.ini keeps working alongside a plugin's.
	static const FMassNetReplicationExclusions Cached = []() -> FMassNetReplicationExclusions
	{
		LatchedSettingsExclusions = Parse(*GetDefault<UMassIrisReplicationSettings>());
		FMassNetReplicationExclusions Snapshot(LatchedSettingsExclusions);

		FMassNetReplicationExclusionRegistry::Get().AppendTo(Snapshot);
		bProjectDefaultBuilt = true;

		return Snapshot;
	}();

	return Cached;
}

bool FMassNetReplicationExclusions::HasSettingsDivergedFromProjectDefault(const UMassIrisReplicationSettings& Settings)
{
	using namespace UE::MassNetExclusions::Private;

	return bProjectDefaultBuilt && HasSettingsDivergedFrom(Settings, LatchedSettingsExclusions);
}

bool FMassNetReplicationExclusions::HasSettingsDivergedFrom(const UMassIrisReplicationSettings& Settings, const FMassNetResolvedExclusions& SettingsExclusions)
{
	using namespace UE::MassNetExclusions::Private;

	return !AreResolvedExclusionsEqual(ParseSettings(Settings, EParseDiagnostics::Quiet), SettingsExclusions);
}

namespace UE::MassNetExclusions::Private
{
	static const TCHAR* RuleKindToString(const EMassNetScopedRuleKind Kind)
	{
		switch (Kind)
		{
		case EMassNetScopedRuleKind::Exclude:
			return TEXT("Exclude");
		case EMassNetScopedRuleKind::ReplicateOnce:
			return TEXT("ReplicateOnce");
		default:
			return TEXT("Unknown");
		}
	}

	static FString DescribeRule(const FMassNetScopedExclusionEntry& Entry)
	{
		TStringBuilder<256> Builder;
		Builder << RuleKindToString(Entry.Kind) << TEXT(' ') << Entry.TargetPath;
		if (!Entry.Property.IsNone())
		{
			Builder << TEXT("::") << Entry.Property;
		}
		if (!Entry.RequiresFragmentPath.IsNone())
		{
			Builder << TEXT(" when ") << Entry.RequiresFragmentPath << TEXT(" is present");
		}
		Builder << TEXT(" (from ") << Entry.SourceOwner << TEXT(')');
		return FString(Builder.ToView());
	}

	static void LogPropertyMap(const TCHAR* Label, const TMap<FName, TSet<FName>>& PropsByFragment)
	{
		TArray<FName> Fragments;
		PropsByFragment.GetKeys(Fragments);
		Fragments.Sort(FNameLexicalLess());

		UE_LOGF(LogMassIrisReplication, Display, "  %ls (%d fragment key(s)):", Label, Fragments.Num());
		for (const FName Fragment : Fragments)
		{
			TArray<FName> Props = PropsByFragment.FindChecked(Fragment).Array();
			Props.Sort(FNameLexicalLess());
			for (const FName Prop : Props)
			{
				UE_LOGF(LogMassIrisReplication, Display, "    %ls::%ls", *Fragment.ToString(), *Prop.ToString());
			}
		}
	}
}

void FMassNetReplicationExclusions::LogProjectDefault()
{
	using namespace UE::MassNetExclusions::Private;

	const UMassIrisReplicationSettings& Settings = *GetDefault<UMassIrisReplicationSettings>();
	const FMassNetReplicationExclusionRegistry& Registry = FMassNetReplicationExclusionRegistry::Get();

	// Building the real snapshot here would close the registration window, so before the latch show only the
	// settings lists; the programmatic rules that would fold in are listed separately below.
	FMassNetReplicationExclusions SettingsOnly;
	if (!bProjectDefaultBuilt)
	{
		SettingsOnly = FMassNetReplicationExclusions(ParseSettings(Settings, EParseDiagnostics::Quiet));
	}
	const FMassNetReplicationExclusions& Table = bProjectDefaultBuilt ? GetProjectDefaultUnresolved() : SettingsOnly;

	if (bProjectDefaultBuilt)
	{
		UE_LOGF(LogMassIrisReplication, Display
			, "[Exclusions] Project-default replication exclusions: LATCHED. Current settings %ls."
			, HasSettingsDivergedFromProjectDefault(Settings)
				? TEXT("DIFFER from the snapshot; restart server and client to apply them")
				: TEXT("match the snapshot"));
	}
	else
	{
		UE_LOGF(LogMassIrisReplication, Display
			, "[Exclusions] Project-default replication exclusions: not latched yet (latches at the first profile "
				 "build). Showing the settings lists; the programmatic rules below fold in at the latch.");
	}

	TArray<FName> ExcludedFragments = Table.UnconditionalRules.ExcludedFragments.Array();
	ExcludedFragments.Sort(FNameLexicalLess());
	UE_LOGF(LogMassIrisReplication, Display, "  Excluded fragments (%d):", ExcludedFragments.Num());
	for (const FName FragmentPath : ExcludedFragments)
	{
		UE_LOGF(LogMassIrisReplication, Display, "    %ls", *FragmentPath.ToString());
	}

	// INI entries are keyed under both the prefixed and prefix-less name (see FragmentNameCandidates).
	LogPropertyMap(TEXT("Excluded properties"), Table.UnconditionalRules.ExcludedPropsByFragment);
	LogPropertyMap(TEXT("ReplicateOnce properties"), Table.UnconditionalRules.ReplicateOnceByFragment);

	UE_LOGF(LogMassIrisReplication, Display, "  Marker-scoped rules (%d):", Table.ScopedRules.Num());
	for (const FMassNetScopedExclusionEntry& Entry : Table.ScopedRules)
	{
		UE_LOGF(LogMassIrisReplication, Display, "    %ls", *DescribeRule(Entry));
	}

	const TConstArrayView<FMassNetScopedExclusionEntry> RegisteredRules = Registry.GetRegisteredRules();
	UE_LOGF(LogMassIrisReplication, Display, "  Programmatic rules registered now (%d)%ls:", RegisteredRules.Num()
		, bProjectDefaultBuilt ? TEXT(", folded into the tables above; rules unregistered since the latch still apply") : TEXT(", not yet folded in"));
	for (const FMassNetScopedExclusionEntry& Entry : RegisteredRules)
	{
		UE_LOGF(LogMassIrisReplication, Display, "    %ls", *DescribeRule(Entry));
	}
}

static FAutoConsoleCommand GMassIrisPrintReplicationExclusionsCommand(
	TEXT("Mass.Iris.PrintReplicationExclusions"),
	TEXT("Logs the project-default Mass Iris replication exclusion table (excluded fragments, excluded and ReplicateOnce ")
	TEXT("properties, marker-scoped and programmatic rules with their owning module), whether it has latched, and whether ")
	TEXT("the current UMassIrisReplicationSettings lists differ from the latched snapshot. Does not latch the snapshot."),
	FConsoleCommandDelegate::CreateStatic(&FMassNetReplicationExclusions::LogProjectDefault));

namespace UE::MassNetExclusions::Private
{
	/** The half of the marker constraint checkable at registration; payload is checked once assembled. */
	static bool IsWellFormed(const UScriptStruct* TargetFragment, const UScriptStruct* RequiresFragment
		, FName SourceOwner)
	{
		if (TargetFragment == nullptr)
		{
			UE_LOGF(LogMassIrisReplication, Error
				, "[Exclusions] Rule from '%ls' has a null target fragment - ignored."
				, *SourceOwner.ToString());
			return false;
		}

		if (!TargetFragment->IsChildOf(FMassFragment::StaticStruct()))
		{
			UE_LOGF(LogMassIrisReplication, Error
				, "[Exclusions] Rule from '%ls' targets '%ls', which is not an FMassFragment - ignored. Tags, chunk "
				  "fragments and shared fragments never enter the wire schema."
				, *SourceOwner.ToString(), *TargetFragment->GetName());
			return false;
		}

		// CreateArchetype strips sparse elements from the fragment composition, so a sparse target never
		// reaches the schema in either role and the rule would be permanently inert.
		if (TargetFragment->IsChildOf(FMassSparseFragment::StaticStruct()))
		{
			UE_LOGF(LogMassIrisReplication, Error
				, "[Exclusions] Rule from '%ls' targets '%ls', which is a sparse fragment - ignored. Sparse fragments "
				  "are stripped from archetype composition, so they never enter the wire schema."
				, *SourceOwner.ToString(), *TargetFragment->GetName());
			return false;
		}

		if (RequiresFragment == nullptr)
		{
			return true;
		}

		if (!RequiresFragment->IsChildOf(FMassFragment::StaticStruct()))
		{
			UE_LOGF(LogMassIrisReplication, Error
				, "[Exclusions] Rule from '%ls' is scoped on marker '%ls', which is not an FMassFragment - "
				  "ignored. A marker must be a replicated fragment so the client sees it in the creation header."
				, *SourceOwner.ToString(), *RequiresFragment->GetName());
			return false;
		}

		// Sparse presence is per-entity but a profile is per-archetype, so "marker present" would be
		// ill-defined.
		if (RequiresFragment->IsChildOf(FMassSparseFragment::StaticStruct()))
		{
			UE_LOGF(LogMassIrisReplication, Error
				, "[Exclusions] Rule from '%ls' is scoped on marker '%ls', which is a sparse fragment - ignored. "
				  "Markers must be plain fragments; sparse presence is per-entity, not per-archetype."
				, *SourceOwner.ToString(), *RequiresFragment->GetName());
			return false;
		}

		return true;
	}

	/** NAME_None is how a whole-fragment rule is spelled, so the property entry points must reject it. */
	static bool HasPropertyName(FName PropertyName, FName SourceOwner)
	{
		if (!PropertyName.IsNone())
		{
			return true;
		}
		UE_LOGF(LogMassIrisReplication, Error
			, "[Exclusions] Per-property rule from '%ls' has no property name - ignored. Use "
			  "RegisterExcludedFragment to drop a whole fragment."
			, *SourceOwner.ToString());
		return false;
	}
}

FMassNetReplicationExclusionRegistry& FMassNetReplicationExclusionRegistry::Get()
{
	static FMassNetReplicationExclusionRegistry Registry;
	return Registry;
}

void FMassNetReplicationExclusionRegistry::RegisterExcludedFragment(
	const UScriptStruct* TargetFragment, const UScriptStruct* RequiresFragment, FName SourceOwner)
{
	RegisterRule(TargetFragment, NAME_None, EMassNetScopedRuleKind::Exclude, RequiresFragment, SourceOwner);
}

void FMassNetReplicationExclusionRegistry::RegisterExcludedProperty(
	const UScriptStruct* TargetFragment, FName PropertyName, const UScriptStruct* RequiresFragment, FName SourceOwner)
{
	if (UE::MassNetExclusions::Private::HasPropertyName(PropertyName, SourceOwner))
	{
		RegisterRule(TargetFragment, PropertyName, EMassNetScopedRuleKind::Exclude, RequiresFragment, SourceOwner);
	}
}

void FMassNetReplicationExclusionRegistry::RegisterReplicateOnceProperty(
	const UScriptStruct* TargetFragment, FName PropertyName, const UScriptStruct* RequiresFragment, FName SourceOwner)
{
	if (UE::MassNetExclusions::Private::HasPropertyName(PropertyName, SourceOwner))
	{
		RegisterRule(TargetFragment, PropertyName, EMassNetScopedRuleKind::ReplicateOnce, RequiresFragment, SourceOwner);
	}
}

void FMassNetReplicationExclusionRegistry::RegisterRule(const UScriptStruct* TargetFragment, FName PropertyName
	, EMassNetScopedRuleKind Kind, const UScriptStruct* RequiresFragment, FName SourceOwner)
{
	using namespace UE::MassNetExclusions::Private;

	if (!IsWellFormed(TargetFragment, RequiresFragment, SourceOwner))
	{
		return;
	}

	// Only the singleton feeds the cached snapshot, so the latch is meaningless for a caller-owned one.
	if (this == &Get() && bProjectDefaultBuilt)
	{
		// Deduped per owner so N rules do not fire N times. An Error rather than an ensure: DO_ENSURE is 0
		// under UE_BUILD_TEST, where the divergence this reports is still reachable.
		bool bAlreadyReported = false;
		LateRegistrationsReported.Add(SourceOwner, &bAlreadyReported);
		if (!bAlreadyReported)
		{
			UE_LOGF(LogMassIrisReplication, Error
				, "[Exclusions] Rule(s) from '%ls' arrived after the exclusion snapshot was built, so this "
					 "registration is dropped. Copies folded in before the snapshot cached keep applying, so a "
					 "re-registration after a reactivation is inert rather than a loss. A first registration this "
					 "late does not take effect at all - register from module startup on both ends."
				, *SourceOwner.ToString());
		}
		return;
	}

	// Catches a typo or an upstream rename. Not proof the rule can fire: this walks supers, while the
	// lookup keys on the scanned struct's own name, so a rule aimed at a base fragment resolves here and
	// still misses a derived one. A name rather than a member reference because reflection ignores C++
	// access, and the fragments worth targeting keep their UPROPERTYs protected or private.
	if (!PropertyName.IsNone() && TargetFragment->FindPropertyByName(PropertyName) == nullptr)
	{
		UE_LOGF(LogMassIrisReplication, Error
			, "[Exclusions] Rule from '%ls' names property '%ls::%ls', which does not exist - ignored. Check the "
			  "spelling, or whether the property was renamed or removed upstream."
			, *SourceOwner.ToString(), *TargetFragment->GetName(), *PropertyName.ToString());
		return;
	}

	// Resolve to names here, not at fold time: a rule can name a fragment owned by a module other than
	// SourceOwner, which UnregisterBySource does not sweep, so the pointer may be dead by then.
	FMassNetScopedExclusionEntry Entry;
	Entry.TargetPath = FName(*TargetFragment->GetPathName());
	Entry.TargetName = TargetFragment->GetFName();
	Entry.Property = PropertyName;
	Entry.Kind = Kind;
	Entry.RequiresFragmentPath = RequiresFragment != nullptr
		? FName(*RequiresFragment->GetPathName())
		: NAME_None;
	Entry.SourceOwner = SourceOwner;
	Rules.Add(Entry);
}

void FMassNetReplicationExclusionRegistry::UnregisterBySource(FName SourceOwner)
{
	// Quiet when the snapshot is already built: those rules were folded in and there is no invalidation
	// path, so they keep applying for the rest of the process. They are name-only (RegisterRule converts on
	// the way in), so they stay safe to evaluate once this module's types are gone. Silent by design, and
	// not covered by Register*'s ensure: that fires on a late REGISTRATION, whereas registering early and
	// unregistering late is the normal plugin lifecycle.
	Rules.RemoveAll([SourceOwner](const FMassNetScopedExclusionEntry& Entry)
	{
		return Entry.SourceOwner == SourceOwner;
	});

	// LateRegistrationsReported is deliberately not cleared: the snapshot has no invalidation path, so an
	// owner told it was too late stays too late. Clearing would re-fire the ensure on every reactivation
	// of a GameFeature that is cycled repeatedly.
}

void FMassNetReplicationExclusionRegistry::AppendTo(FMassNetReplicationExclusions& OutBase) const
{
	using namespace UE::MassNetExclusions::Private;

	const int32 ScopedBefore = OutBase.ScopedRules.Num();

	for (const FMassNetScopedExclusionEntry& Entry : Rules)
	{
		// Scoped rules stay conditional until a profile build knows its fragment set; unconditional ones
		// are identical to an INI entry, so they bake now and cost nothing per build.
		if (Entry.RequiresFragmentPath.IsNone())
		{
			BakeEntry(Entry, OutBase.UnconditionalRules);
		}
		else
		{
			OutBase.ScopedRules.Add(Entry);
		}
	}

	if (!Rules.IsEmpty())
	{
		UE_LOGF(LogMassIrisReplication, Log
			, "[Exclusions] Folded %d programmatic rule(s) into the snapshot (%d marker-scoped)."
			, Rules.Num(), OutBase.ScopedRules.Num() - ScopedBefore);
	}
}
