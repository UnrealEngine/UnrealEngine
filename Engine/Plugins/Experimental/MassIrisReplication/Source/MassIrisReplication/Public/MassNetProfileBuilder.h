// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassNetProfile.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"

#define UE_API MASSIRISREPLICATION_API

struct FMassArchetypeCompositionDescriptor;
class UMassIrisReplicationSettings;

/** The two buckets a rule can ask for; a field with no rule stays per-frame. */
enum class EMassNetScopedRuleKind : uint8
{
	Exclude,
	ReplicateOnce
};

/**
 * Whether ScanFragment emits diagnostics. Silent covers its per-fragment lines as well as its per-property
 * ones, including the warning that per-property rules are ignored on a custom-serialized fragment.
 */
enum class EMassNetScanLogging : uint8
{
	Enabled,
	Silent
};

/**
 * One replication-exclusion rule. Names rather than UScriptStruct*, resolved at registration: both the
 * registry and the cached snapshot can outlive the types a rule names, since a rule may name a fragment
 * owned by a module other than SourceOwner. A RequiresFragmentPath scopes the rule to archetypes
 * carrying that marker, where an INI entry would hit every replicated archetype.
 */
struct FMassNetScopedExclusionEntry
{
	/** Target's module-qualified path name - the whole-fragment key, matching IsFragmentExcluded. */
	FName TargetPath;

	/** Target's short reflection name - the per-property map key, matching IsPropertyExcluded. */
	FName TargetName;

	/** Property to act on, or NAME_None for a whole-fragment rule. */
	FName Property;

	/**
	 * Acted on for a per-property entry. A whole-fragment one is always treated as an exclusion, since
	 * there is nothing to ship once about a whole fragment. BakeEntry widens it in every configuration
	 * and additionally ensures on it where DO_ENSURE is on, so Test/Shipping widen without reporting.
	 */
	EMassNetScopedRuleKind Kind = EMassNetScopedRuleKind::Exclude;

	/**
	 * Marker whose presence arms this entry. Needs no payload of its own: one that does not reach the wire
	 * ships in the creation header instead (see FMassNetReplicationExclusionRegistry).
	 *
	 * NAME_None means different things per container: in the registry it marks an unconditional rule,
	 * which AppendTo folds straight into UnconditionalRules; in FMassNetReplicationExclusions::ScopedRules
	 * it is invalid, and resolution ensures on it and skips the entry.
	 */
	FName RequiresFragmentPath;

	/** Module that registered the rule, for UnregisterBySource and diagnostics. */
	FName SourceOwner;
};

/**
 * Exclusions with every rule already decided; what the per-fragment scan consumes. Classifying against
 * a rule set whose scoped rules are still pending, on one side of the wire only, desynchronises the
 * SchemaId.
 *
 * Whole-fragment exclusion is keyed by module-qualified path name, on the same path identity
 * ComputeSchemaId uses but folded through FName rather than hashed (see IsFragmentExcluded). The
 * per-property maps are keyed by short reflection name, since an INI entry carries no path; the INI
 * parser registers both the prefixed and prefix-less spelling (see FragmentNameCandidates) while
 * registry entries use the single real name (see the @todo on BakeEntry).
 */
struct FMassNetResolvedExclusions
{
	/** Fragment types to drop entirely (type-picked), keyed by module-qualified GetPathName() to avoid
	 *  short-name collisions across modules - matching ComputeSchemaId. */
	TSet<FName> ExcludedFragments;

	/** FragmentName -> {PropertyName} to drop (additive to CPF_RepSkip). */
	TMap<FName, TSet<FName>> ExcludedPropsByFragment;

	/** FragmentName -> {PropertyName} to ship once in the creation header. */
	TMap<FName, TSet<FName>> ReplicateOnceByFragment;

	bool IsEmpty() const
	{
		return ExcludedFragments.IsEmpty() && ExcludedPropsByFragment.IsEmpty() && ReplicateOnceByFragment.IsEmpty();
	}

	/** True if the whole fragment (by GetPathName()) is excluded. */
	UE_API bool IsFragmentExcluded(const UScriptStruct* FragmentType) const;

	/** True if Fragment::Property is in the per-property exclusion list. */
	UE_API bool IsPropertyExcluded(const UScriptStruct* FragmentType, const FProperty* Property) const;

	/** True if Fragment::Property is in the ReplicateOnce list. */
	UE_API bool IsPropertyReplicateOnce(const UScriptStruct* FragmentType, const FProperty* Property) const;
};

/**
 * Unconditional exclusions plus the marker-scoped ones only a profile build can decide;
 * ResolveForFragmentSet collapses the two. Game-thread only.
 *
 * Consulted once per profile build, and builds recur roughly once per (archetype x chunk containing a
 * not-yet-registered entity): the registration processor builds before deduping by SchemaId, and its
 * per-chunk cache does not outlive the chunk. Off any hot path, but not once per session either.
 */
struct FMassNetReplicationExclusions
{
	FMassNetReplicationExclusions() = default;

	/** The flat set is write-only from outside: unreadable, it cannot be handed to a scan in place of a
	 *  resolved one, which would silently skip every scoped rule. */
	explicit FMassNetReplicationExclusions(FMassNetResolvedExclusions InUnconditionalRules)
		: UnconditionalRules(MoveTemp(InUnconditionalRules))
	{
	}

	/** Marker-conditional rules; ResolveForFragmentSet bakes the armed ones into a copy. */
	TArray<FMassNetScopedExclusionEntry> ScopedRules;

	bool IsEmpty() const
	{
		return UnconditionalRules.IsEmpty() && ScopedRules.IsEmpty();
	}

	/**
	 * Pure parse from settings (no globals). Registers both the prefixed and prefix-less form of each
	 * authored fragment name, and warns for one whose candidates match no loaded type at parse time.
	 * Returns the resolved type: INI entries are unconditional, so parsing produces no scoped rules.
	 */
	[[nodiscard]] static UE_API FMassNetResolvedExclusions Parse(const UMassIrisReplicationSettings& Settings);

	/**
	 * Bake every scoped rule whose marker is in FragmentSet into unconditional entries. Returned by value so
	 * the result cannot alias any snapshot; costs one copy per call even with nothing to bake. For how often
	 * a build recurs, see the struct comment above.
	 *
	 * @param FragmentSet the server passes the RAW composition (the post-exclusion set is this resolution's
	 *        own output, so feeding it back is circular); the client passes what it recovered from the
	 *        creation header, wire fragments plus ExtraScopePaths. Those two sets agree on every marker,
	 *        which is what makes both ends arm the same rules.
	 * @param OutArmedMarkers when set, receives the path name of every marker that armed at least one rule.
	 *        The server ships the ones absent from the wire set so the client can reproduce this decision.
	 */
	[[nodiscard]] UE_API FMassNetResolvedExclusions ResolveForFragmentSet(
		TConstArrayView<const UScriptStruct*> FragmentSet
		, TArray<FName>* OutArmedMarkers = nullptr) const;

	/** As above, for a caller that already holds path names (the client, straight off the wire). Resolution
	 *  matches markers by path, so this needs no type to be resident. */
	[[nodiscard]] UE_API FMassNetResolvedExclusions ResolveForFragmentPaths(
		TConstArrayView<FName> FragmentPaths
		, TArray<FName>* OutArmedMarkers = nullptr) const;

	/**
	 * The INI lists unioned with every programmatic registration, built on first use and cached. Scoped
	 * rules are still conditional here, so run it through ResolveForFragmentSet before scanning against
	 * it. Mid-session INI edits are not picked up.
	 *
	 * A registration arriving after the snapshot cached does not survive into it, and is reported as it is
	 * dropped (see FMassNetReplicationExclusionRegistry::RegisterRule).
	 *
	 * The first call is what caches the snapshot and closes the registration window, so nodiscard: a
	 * discarded call still latches it, and every module registering afterwards loses its rules.
	 */
	[[nodiscard]] static UE_API const FMassNetReplicationExclusions& GetProjectDefaultUnresolved();

	/**
	 * True if the snapshot is built and Settings no longer parses to what it was built from, i.e. a settings
	 * change is waiting on a restart. Entries that parse the same (reordered, differently spaced, malformed and
	 * dropped) are not a change.
	 */
	[[nodiscard]] static UE_API bool HasSettingsDivergedFromProjectDefault(const UMassIrisReplicationSettings& Settings);

	/** The comparison behind HasSettingsDivergedFromProjectDefault, against a given parse instead of the latched one. */
	[[nodiscard]] static UE_API bool HasSettingsDivergedFrom(const UMassIrisReplicationSettings& Settings, const FMassNetResolvedExclusions& SettingsExclusions);

	/**
	 * Logs the project-default table behind Mass.Iris.PrintReplicationExclusions. Never latches: before the
	 * snapshot is built it prints the settings lists and the registered programmatic rules separately.
	 */
	static UE_API void LogProjectDefault();

private:
	/** Folds unscoped registrations straight in; scoped ones go to ScopedRules. */
	friend class FMassNetReplicationExclusionRegistry;

	/** The INI parse plus every unscoped registration. */
	FMassNetResolvedExclusions UnconditionalRules;
};

/**
 * Process-wide registry of programmatic replication exclusions, letting a plugin scope a rule to its own
 * archetypes instead of editing every consuming project's DefaultMass.ini, whose lists are unconditional
 * per fragment type. (For fragments a plugin owns, UPROPERTY(NotReplicated) already does the job.)
 *
 * Registration resembles FMassNetFragmentSerializerRegistry but the timing does not: that one is queried
 * live per scan, this one folds into a snapshot cached on first use and never rebuilt.
 *
 * MARKERS. RequiresFragment must be a plain (non-sparse) FMassFragment; tags never enter the schema, so a
 * Mass tag cannot serve as one. It does NOT need to replicate. The server resolves against the raw
 * archetype composition and ships any marker that armed a rule but carries no payload in the creation
 * header (FMassNetReplicationProfile::ExtraScopePaths), so the client resolves against the same marker set
 * and arms the same rules. Both ends therefore classify alike whatever the marker's own payload:
 * a rule arming on one end has its marker in the other's set by construction.
 *
 * That holds for a snapshot handed to BuildFromComposition directly as well, since the extra markers are
 * derived from the build rather than from the cached snapshot. What it does not cover is the two ends
 * registering DIFFERENT rule sets, which no wire field can fix and which surfaces as the SchemaId reject.
 *
 * LIFECYCLE. Game-thread only. Register from a module's startup, on BOTH server and client, before any
 * profile is built. The project snapshot caches on first use and has no invalidation path, so a later
 * Register* on the singleton is dropped (reported, see RegisterRule). A caller-owned registry is exempt
 * from that latch and gets no late-registration report.
 *
 * Registration driven by GameFeature plugin activation is NOT supported: a GFP activates after world
 * subsystems on both ends, and a client's activation is driven by replicated state, so the two ends can
 * build their snapshots from different registration sets. The late-registration report is partial - it
 * fires on an end that dropped a registration, not on an end that included it - so a registration landing
 * between the server's first build and a client's first build diverges the SchemaId with only one end
 * reporting.
 */
class FMassNetReplicationExclusionRegistry final
{
public:
	// The late-registration latch keys on object identity (this == &Get()), so a copy of the singleton
	// would silently become a non-singleton whose registrations bypass the latch and are never folded in.
	UE_NONCOPYABLE(FMassNetReplicationExclusionRegistry)

	/**
	 * Test-only. Only Get()'s instance is folded into the project snapshot, so rules registered here reach
	 * replication only when the caller hands the folded snapshot to BuildFromComposition itself, which is
	 * how the tests use it. The late-registration report is keyed on Get(), so this instance stays silent.
	 * Production code registers through Get().
	 */
	FMassNetReplicationExclusionRegistry() = default;

	/** Process-wide singleton. Game-thread only; see LIFECYCLE above for when registration is still honoured. */
	static UE_API FMassNetReplicationExclusionRegistry& Get();

	/**
	 * Drop TargetFragment from the wire schema entirely.
	 *
	 * @param RequiresFragment marker scoping the rule, or null for an unconditional exclusion. Passing
	 *        TargetFragment itself is accepted but pointless: the marker is present exactly when the target
	 *        is, so the rule fires wherever an unconditional one would. Scoping a per-property rule on its
	 *        own fragment is a normal thing to do, and stays correct even if it strips the fragment's last
	 *        replicated field (the marker then ships in the creation header instead).
	 * @param SourceOwner the registering module's name. Used by UnregisterBySource.
	 */
	UE_API void RegisterExcludedFragment(
		const UScriptStruct* TargetFragment
		, const UScriptStruct* RequiresFragment
		, FName SourceOwner);

	/**
	 * Drop one property of TargetFragment. RequiresFragment and SourceOwner as above.
	 *
	 * @param PropertyName checked for existence while the registration window is open (an unknown name is
	 *        an Error); a registration past the latch is rejected before reaching that check. Name the
	 *        property on the fragment the scan visits: the check walks supers so an inherited name
	 *        resolves, and the lookup keys on the scanned struct's own name, so a rule naming a derived
	 *        fragment covers its inherited properties while a rule naming a base fragment leaves every
	 *        fragment derived from it untouched. Scannability goes unchecked as well: a CPF_RepSkip,
	 *        editor-only, non-POD or FName member is accepted here and then dropped by the scan. Prefer
	 *        GET_MEMBER_NAME_CHECKED where the member is accessible.
	 */
	UE_API void RegisterExcludedProperty(
		const UScriptStruct* TargetFragment
		, FName PropertyName
		, const UScriptStruct* RequiresFragment
		, FName SourceOwner);

	/**
	 * Ship one property once in the creation header instead of every frame. Arguments as above.
	 *
	 * Ignored if the same property is also excluded; that conflict is reported while the cached project
	 * snapshot is assembled, but not on the AppendTo path. Ships whatever the field holds when the entity
	 * first becomes net-relevant, so a field filled in later stays at its default on the client.
	 */
	UE_API void RegisterReplicateOnceProperty(
		const UScriptStruct* TargetFragment
		, FName PropertyName
		, const UScriptStruct* RequiresFragment
		, FName SourceOwner);

	/**
	 * Remove every rule registered under SourceOwner. Call from the owning module's ShutdownModule.
	 * Only affects snapshots not yet built; a cached one keeps its folded copies and keeps applying them.
	 */
	UE_API void UnregisterBySource(FName SourceOwner);

	/**
	 * Fold every registration into OutBase: unconditional ones into its flat containers, scoped ones
	 * appended for ResolveForFragmentSet to bake per profile build. Public so a caller-owned registry can
	 * be folded into a local snapshot, which is how the tests exercise registration off the singleton.
	 */
	UE_API void AppendTo(FMassNetReplicationExclusions& OutBase) const;

	/** Rules currently registered, for diagnostics. Not what a built snapshot holds; see UnregisterBySource. */
	TConstArrayView<FMassNetScopedExclusionEntry> GetRegisteredRules() const
	{
		return Rules;
	}

private:
	/** Shared validation and storage behind the three Register* entry points. */
	void RegisterRule(
		const UScriptStruct* TargetFragment
		, FName PropertyName
		, EMassNetScopedRuleKind Kind
		, const UScriptStruct* RequiresFragment
		, FName SourceOwner);

	TArray<FMassNetScopedExclusionEntry> Rules;

	/** SourceOwners already reported as too-late, so one module does not ensure once per rule it registers. */
	TSet<FName> LateRegistrationsReported;
};

/**
 * Builds FMassNetReplicationProfile from an archetype's fragment composition.
 * Scans each fragment's UPROPERTYs via TFieldIterator, includes POD properties without
 * CPF_RepSkip. Non-POD types are excluded because the sync processor copies via raw
 * FMemory::Memcpy into flat staging buffers.
 *
 * Called LAZILY at first entity encounter, not during BuildTemplate (trait ordering is undefined).
 *
 * Endianness contract:
 *   The POD fast-path memcpys field bytes into a flat slot. Wire transport is endian-agnostic
 *   (Iris ships the staging buffer as TArray<uint8> via per-element WriteBits(value, 8)), but
 *   the bytes inside that buffer are native-endian, so identical endianness on server and
 *   client is required for FVector/FQuat/int/float/etc. to round-trip correctly. This is
 *   enforced by a static_assert(PLATFORM_LITTLE_ENDIAN == 1) in MassIrisReplicationModule.cpp.
 *   Mixed-endian deployments must route through the per-fragment custom-serializer hook.
 *   Iris's own UObject property path bit-packs each property and does not make this assumption.
 */
class FMassNetProfileBuilder
{
public:
	/**
	 * Build a profile from an archetype's composition descriptor.
	 *
	 * @param Exclusions UNRESOLVED snapshot; resolution happens here, against the composition's own
	 *        fragment types. Deliberately not defaulted to GetProjectDefaultUnresolved(): that call caches
	 *        the process snapshot and closes the registration window for the rest of the process, and a
	 *        default argument would fire it implicitly at every call site, dropping the registrations of
	 *        any module that had not loaded yet. Server code passes the project snapshot explicitly; tests
	 *        pass a hand-built instance (default-constructed for "no exclusions") to stay off global INI
	 *        state and leave the window open.
	 * @return Profile with all replicated fields, or nullptr if the composition has no fragment types, no
	 *         replicated fields were found, no SchemaId could be computed, or the initial-only blob exceeds
	 *         the wire cap. Each cause is logged where it is detected.
	 */
	static UE_API TSharedPtr<FMassNetReplicationProfile> BuildFromComposition(
		const FMassArchetypeCompositionDescriptor& Composition
		, const FMassNetReplicationExclusions& Exclusions);

	/**
	 * Scan a single fragment type for replicated properties.
	 *
	 * Takes the resolved type by design: one fragment is not enough to evaluate a marker predicate, so
	 * this cannot resolve for itself, and classifying against a still-conditional rule set on one side
	 * of the wire would desynchronise the SchemaId.
	 *
	 * @param Exclusions routes each field to the per-frame set, the initial-only (ReplicateOnce) set, or
	 *        drops it.
	 * @param Logging Silent when the result is only used as a HasPayload() predicate, since the fragment is
	 *        scanned again for real on every profile build and would otherwise report twice. The per-property
	 *        lines carry a fixed "[ProfileBuilder]" prefix whatever the caller, unlike
	 *        LogReplicatedFragmentSummary's, so a client-side scan is labelled the same as a server-side one.
	 */
	static UE_API FMassNetFragmentFieldDesc ScanFragment(const UScriptStruct& FragmentType
		, const FMassNetResolvedExclusions& Exclusions
		, EMassNetScanLogging Logging = EMassNetScanLogging::Enabled);

	/**
	 * Compute a deterministic SchemaId from the field set.
	 *
	 * @return InvalidMassNetSchemaId for an empty set. Callers must treat that as a build failure.
	 */
	static UE_API FMassNetSchemaId ComputeSchemaId(const TArray<FMassNetFragmentFieldDesc>& Fragments);

	/**
	 *  Build the staging buffer layout (SlotFieldOffsets + SlotSize). Public so the
	 *  client-side profile rebuilder can re-use the same layout logic.
	 *  SIDE EFFECT: sorts Profile.Fragments in place by fragment FName first - this defines the
	 *  deterministic pack/unpack order the sync and apply processors rely on, so it must run
	 *  identically on server and client. Callers must not assume Fragments keeps its prior order. 
	 */
	static UE_API void BuildSlotLayout(FMassNetReplicationProfile& Profile);

	/**
	 * Emit a one-line per-fragment audit log enumerating each replicated UPROPERTY by name,
	 * CPP type, and size (or naming the custom serializer + version tag). Used by both the
	 * server build path (BuildFromComposition) and the client build path
	 * (UMassNetClientSubsystem::BuildClientProfile) so the two sides log symmetric
	 * information.
	 *
	 * The label argument is the "site" string prepended in brackets (e.g. "ProfileBuilder",
	 * "ClientSubsystem.BuildClientProfile").
	 */
	static UE_API void LogReplicatedFragmentSummary(const TCHAR* Label, const UScriptStruct* FragmentType
		, const FMassNetFragmentFieldDesc& Desc);
};

#undef UE_API
