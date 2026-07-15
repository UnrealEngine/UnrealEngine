// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "SubsonicValidation.h"
#include "UObject/NameTypes.h"

#define UE_API SUBSONICCORE_API

namespace UE::Subsonic
{
	struct FSubsonicParameterStore;
}

namespace UE::Subsonic::Core
{
	struct FSubsonicEvent;
	struct FSubsonicEventCollectionDefinition;
}

// Primitives shared by collection inheritance: signature compatibility, deep-duplication of events /
// parameters (used both by the editor override flow and the cooked load-time flatten), and the
// inheritance-signature validation checks. Duplicate helpers are available in all build configs
// because FlattenInheritedContentForRuntime runs in cooked builds; the signature / validation
// helpers are editor-only.
namespace UE::Subsonic::Core::CollectionUtilities
{
	// Deep-duplicates an event: every parameter (Public + Private), every action, every binding, and
	// the source's Access value. The result is independent of the source. Access-blind -- the
	// access-re-authoring rule (Public -> Private only on an override of a Public source) is
	// enforced at the editor / override call sites, not here. Consumed by the override flow, the
	// cooked flatten, and (future) duplicate / import workflows.
	UE_API FSubsonicEvent DuplicateEvent(const FSubsonicEvent& SourceEvent);

	// Copies the descriptor + value of SourceStore[SanitizedBagName] into OutStore under the same
	// name (growing OutStore's bag if needed). Does not copy the access level; the caller may
	// re-author it afterwards subject to the re-authoring rule.
	UE_API void CopyParameterInto(FSubsonicParameterStore& OutStore, const FSubsonicParameterStore& SourceStore, FName SanitizedBagName);

#if WITH_EDITOR
	// Duplicates an event for reuse in a (possibly different) collection. Performs a full DuplicateEvent
	// deep copy, then scrubs action bindings: a binding that resolves against one of the event's own
	// parameters is intrinsic to the action and is kept, while a binding that resolved against a
	// collection parameter (or an inherited collection parameter) is cleared. The result is
	// self-contained and ready to add to any collection under a new name.
	UE_API FSubsonicEvent DuplicateEventForReuse(const FSubsonicEvent& SourceEvent);

	// Compares full parameter sets (Public and Private alike): same FNames + binding-compatible
	// FProperty for each. Access levels are NOT compared.
	UE_API bool AreParameterStoresSignatureCompatible(const FSubsonicParameterStore& A, const FSubsonicParameterStore& B);

	// Same rule at event scope: event parameter sets match by name + binding-compatible type.
	UE_API bool AreEventsSignatureCompatible(const FSubsonicEvent& A, const FSubsonicEvent& B);

	// Event names whose local override is no longer signature-compatible with the leftmost matching
	// ancestor (e.g. the ancestor's parameter type changed or was removed).
	UE_API TArray<FName> FindInvalidOverrides(const FSubsonicEventCollectionDefinition& Definition);

	// Local collection-parameter names whose override is no longer signature-compatible with the
	// leftmost matching ancestor parameter.
	UE_API TArray<FName> FindInvalidParameters(const FSubsonicEventCollectionDefinition& Definition);

	// Inheritance-signature validation. Resolves ancestors via Definition.IterateReferencedCollections
	// (no resolver argument). Emits one Error finding per invalid override, invalid collection
	// parameter, and Access bypass (override stored Public while the inherited source is Private).
	UE_API void RunInheritanceChecks(
		const FSubsonicEventCollectionDefinition& Definition,
		TArray<UE::Subsonic::Core::Validation::FSubsonicDataValidationContext>& OutValidationContext);
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Core::CollectionUtilities

#undef UE_API // SUBSONICCORE_API
