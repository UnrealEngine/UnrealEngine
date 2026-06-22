// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/StringView.h"
#include "Hash/Blake3.h"
#include "Templates/Function.h"

class FProperty;
class UObject;

// Gated on WITH_EDITORONLY_DATA, not WITH_EDITOR: ComputeArchetypeHash only needs the override manager
// (FOverridableManager is WITH_EDITORONLY_DATA), so it is available in editor-data low-level test targets
// (FoundationTests) that build WITH_EDITOR=0.
#if WITH_EDITORONLY_DATA

namespace UE::ArchetypeHash
{

/**
 * Optional inputs to ComputeArchetypeHash. With all callbacks empty, the walk emits (class,
 * archetype) for every object and - when the object is tracked by the override manager - contributes
 * each overridden property, recursing into owned sub-objects. Objects not tracked by the manager
 * collapse to (class, archetype). See the ComputeArchetypeHash doc below for the full contract.
 */
struct FArchetypeHashOptions
{
	/**
	 * Decides whether an owned sub-object is opaque to the walk.
	 * @return    true to emit a class-path token without recursing (and suppress OnSubObjectVisited);
	 *            false to recurse normally.
	 */
	TFunction<bool(const UObject*)> IsObjectOpaque;

	/**
	 * Decides whether a property is excluded from the hash.
	 * @return    true to skip the property entirely (no bytes contributed); false to include it.
	 */
	TFunction<bool(const UObject*, const FProperty*)> ShouldSkipProperty;

	/** Fires once per owned sub-object the walk recurses into. Never fires for opaque sub-objects. */
	TFunction<void(UObject*)> OnSubObjectVisited;

	/**
	 * Diagnostic hook fired at every emission point that contributes bytes to the hash. The
	 * Message argument describes exactly what was hashed (class identity, archetype identity,
	 * property name + op, owned/external ref kind, POD/Optional/array shape, etc.). Depth
	 * counts owned-subobject recursion levels - 0 for the root, +1 for each owned ref.
	 *
	 * Intended for round-trip debugging: dump two trace arrays and diff them to find which
	 * property contributed differently. Empty by default; the production hash path bypasses
	 * the if-check when unset.
	 */
	TFunction<void(int32 Depth, FStringView Message)> OnContribution;
};

/**
 * Compute a stable 256-bit Blake3 hash of an object's archetype identity.
 * Stable across runs WITHIN A GIVEN BUILD AND PLATFORM: paths emit as strings, FNames as strings,
 * archive state is ignored. It is NOT guaranteed stable across platforms or builds (TCHAR width and
 * endianness affect the bytes), so do not persist or compare it across them.
 *
 * The hash captures the minimum representation needed to reconstruct an instance from its
 * archetype: class identity, archetype identity, and - when the override manager is tracking
 * this object - each overridden property's (path, op, value). Properties that match the
 * archetype contribute no bytes; they will be supplied by override serialization from the
 * archetype at unpack time. Objects whose class does not opt into UsesOverridableSerialization
 * (or where the manager hasn't been Enabled) collapse to (class, archetype) only - divergent
 * per-instance state on such objects is invisible to the hash by design, and the pack pipeline
 * is responsible for excluding classes that cannot opt into manager tracking.
 *
 * Known limitation: object redirectors are NOT resolved. Two references that point at the same
 * logical target through different redirector chains hash differently.
 *
 * @param Object    The object to hash.
 * @param Options    Optional callbacks that influence the walk. See FArchetypeHashOptions.
 * @return    Blake3 hash of Object, or a default-constructed (zeroed) FBlake3Hash when Object is null.
 */
[[nodiscard]] COREUOBJECT_API FBlake3Hash ComputeArchetypeHash(const UObject* Object, const FArchetypeHashOptions& Options = {});

} // namespace UE::ArchetypeHash

#endif // WITH_EDITORONLY_DATA
