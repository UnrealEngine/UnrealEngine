// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "SubsonicValidation.h"
#include "UObject/NameTypes.h"

#define UE_API SUBSONICCORE_API

class UObject;
class UScriptStruct;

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

	// Whether Store holds Name as a Public parameter: one script can write and a binding can observe. An audio handle never is.
	UE_INTERNAL UE_API bool HoldsPublicParameter(const FSubsonicParameterStore& Store, FName Name);

	// Whether a level of Definition, its own or an ancestor's, holds Name as a Public parameter, which script can write on an
	// executor (see FSubsonicExecutor::SetParameters).
	bool HoldsPublicCollectionParameter(const FSubsonicEventCollectionDefinition& Definition, FName Name);

#if WITH_EDITOR
	// What holds a name in a collection's one namespace of events and collection parameters, names included (see
	// SubsonicDataStoreHandle.h).
	struct FNameInUse
	{
		enum class EKind : uint8
		{
			None,
			Event,
			Parameter,
			AudioHandle
		};

		EKind Kind = EKind::None;

		// The handle type of an AudioHandle.
		const UScriptStruct* HandleType = nullptr;

		// The referenced collection that declares the name, or null for the collection searched.
		const UObject* Collection = nullptr;

		bool IsSet() const
		{
			return Kind != EKind::None;
		}
	};

	// What holds Name among Definition's effective events and effective collection parameters, of any access level and
	// inherited ones included, or an unset result. Names compare in the sanitized form a parameter bag stores them under
	// (see FSubsonicParameterStore), ignoring case as FName does, so "My Event" and "My_Event" clash. Events are checked
	// first.
	UE_API FNameInUse FindNameInUse(const FSubsonicEventCollectionDefinition& Definition, FName Name);

	// FindNameInUse among the effective collection parameters alone.
	UE_API FNameInUse FindParameterInUse(const FSubsonicEventCollectionDefinition& Definition, FName Name);

	// Use for a message, such as "an event in this collection" or "a Generator Source in BaseCollection".
	UE_API FText DescribeNameInUse(const FNameInUse& Use);

	// The collection object, referenced directly or through other references of Definition, whose definition has
	// CollectionId; null when none does.
	UE_API const UObject* FindReferencedCollectionObject(const FSubsonicEventCollectionDefinition& Definition, uint32 CollectionId);

	// Duplicates an event for reuse in a (possibly different) collection. Performs a full DuplicateEvent
	// deep copy, then scrubs action bindings: a binding that resolves against one of the event's own
	// parameters is intrinsic to the action and is kept, as is a handle binding (see SubsonicDataStoreHandle.h),
	// which the receiving collection declares, while a binding that resolved against a collection parameter
	// (or an inherited collection parameter) is cleared. The result is self-contained and ready to add to
	// any collection under a new name.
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

	// Error findings for every effective event that shares its name with an effective collection parameter, unless
	// both are inherited from the same collection, which reports it itself.
	UE_API void RunNamespaceChecks(
		const FSubsonicEventCollectionDefinition& Definition,
		TArray<UE::Subsonic::Core::Validation::FSubsonicDataValidationContext>& OutValidationContext);

	// Inheritance-signature validation. Resolves ancestors via Definition.IterateReferencedCollections
	// (no resolver argument). Emits one Error finding per invalid override, invalid collection
	// parameter, collection parameter whose entry here has a type another ancestor's declaration
	// can't take, handle declared twice with one type (here and in an ancestor, or in two ancestors),
	// and Access bypass (override stored Public while the inherited source is Private).
	UE_API void RunInheritanceChecks(
		const FSubsonicEventCollectionDefinition& Definition,
		TArray<UE::Subsonic::Core::Validation::FSubsonicDataValidationContext>& OutValidationContext);
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Core::CollectionUtilities

#undef UE_API // SUBSONICCORE_API
