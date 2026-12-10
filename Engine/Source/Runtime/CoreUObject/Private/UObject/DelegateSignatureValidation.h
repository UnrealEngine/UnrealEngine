// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Misc/NotNull.h"
#include "UObject/NameTypes.h"

class UFunction;
class UObject;

/*
 * Load-time delegate binding signature validation, Tier 1.
 *
 * Tier 1 is an opportunistic, fail-open check run from reflected delegate SerializeItem. It is NOT a complete
 * security boundary: it reduces, but does not fully close, the reflected-delegate type-confusion vector. It does
 * not cover:
 * - Bindings that cannot be verified at this point: those left Unresolved (unresolvable target, or a function not
 *   yet loaded/linked) and those skipped because the delegate signature itself is not yet resolved. These are kept,
 *   to be re-verified by the fail-closed Tier 2 ConditionalPostLoad sweep (not yet landed), which is intended to be
 *   the authoritative backstop.
 * - Delegate payload builds: the check is compiled out under UE_USE_DYNAMIC_DELEGATE_PAYLOADS, where the payload
 *   migration path validates instead.
 * - Non-persistent archives (Blueprint reinstancing, undo/redo) and the remote-object migration channel, which are
 *   deliberately excluded; see the guards in the SerializeItem implementations.
 * - Text import (DelegatePropertyTools::ImportDelegateFromText) and runtime binding (BindUFunction, AddDynamic,
 *   etc.), which are not load serialization and so are outside Tier 1's scope.
 */

namespace UE::CoreUObject::Private
{
	/**
	 * Result of checking a single reflected delegate binding against its delegate property's signature.
	 *
	 * Incompatible is always nulled. Unresolved is governed by the caller's EUnresolvedBindingPolicy:
	 * the opportunistic load-time check keeps it (fail-open, so a legitimately late-resolving cross-package
	 * import is not falsely nulled). EUnresolvedBindingPolicy::Null is reserved for a later authoritative sweep
	 * (Tier 2, not yet landed), which is to null it (fail-closed, since a target still unresolvable there would
	 * assert in FindFunctionChecked at dispatch anyway). For now, Unresolved bindings are simply kept.
	 */
	enum class EDelegateBindingSignatureCompatibility : uint8
	{
		Compatible,
		Incompatible,
		Unresolved,
	};

	/** How a load-time signature check treats a binding whose target cannot currently be resolved. */
	enum class EUnresolvedBindingPolicy : uint8
	{
		Keep,	// Keep it, fail-open (opportunistic SerializeItem check); a later authoritative sweep (Tier 2, not yet landed) is to re-check it.
		Null,	// Null it out (for the later authoritative sweep, Tier 2, not yet landed).
	};

	/**
	 * Whether SignatureFunction is a resolved, usable signature to validate bindings against: non-null and not a
	 * load-time ULinkerPlaceholderFunction stand-in for a not-yet-loaded function. Callers gate load-time validation
	 * on this, because checking a binding against an unresolved signature would false-positive null it; such a
	 * binding is instead kept (fail-open), left for a later authoritative sweep (Tier 2, not yet landed), by which
	 * point the signature is resolved.
	 */
	[[nodiscard]] bool IsResolvedDelegateSignature(const UFunction* SignatureFunction);

	/** Whether load-time delegate binding signature validation is enabled (cvar delegate.ValidateBindingSignaturesOnLoad). */
	[[nodiscard]] bool IsDelegateSignatureValidationEnabled();

	/**
	 * Resolves FunctionName on BoundObject and checks whether that function's signature is compatible with
	 * SignatureFunction for delegate dispatch: equal parameter count, and per parameter equal size and exact type
	 * identity -- the memory-safety boundary that makes sharing one parameter buffer between the two safe. A
	 * write-back classification difference over a layout-matched parameter only changes copy-back semantics, so it
	 * is reported and the binding kept; it is never a compatibility criterion. Metadata-only property flags are not
	 * compared. An empty (None) binding is Compatible.
	 * Returns Unresolved when a named target cannot currently be resolved, or when the bound function is not yet
	 * linked (its parameter offsets not yet assigned) or not yet serialized; such bindings are kept (fail-open) for
	 * now, left for a later authoritative sweep (Tier 2, not yet landed). Does
	 * not assert on an unresolvable target: uses the non-asserting UObject::FindFunction.
	 */
	[[nodiscard]] EDelegateBindingSignatureCompatibility CheckDelegateBindingSignature(TNotNull<const UFunction*> SignatureFunction, const UObject* BoundObject, FName FunctionName);

	/** Policy helper: whether a binding with the given compatibility should be nulled. */
	[[nodiscard]] inline bool ShouldNullDelegateBinding(EDelegateBindingSignatureCompatibility Compatibility, EUnresolvedBindingPolicy UnresolvedPolicy)
	{
		switch (Compatibility)
		{
		case EDelegateBindingSignatureCompatibility::Compatible:
			return false;
		case EDelegateBindingSignatureCompatibility::Incompatible:
			return true;
		case EDelegateBindingSignatureCompatibility::Unresolved:
			return UnresolvedPolicy == EUnresolvedBindingPolicy::Null;
		}

		checkNoEntry();
		return false;
	}

	/**
	 * Unbinds a single unicast binding if its target resolves to a signature-incompatible function (and, under
	 * EUnresolvedBindingPolicy::Null, if its target cannot be resolved). Returns true if the binding was unbound.
	 */
	template <typename UnicastDelegateType>
	bool NullUnicastBindingIfIncompatible(TNotNull<const UFunction*> SignatureFunction, UnicastDelegateType& Delegate, EUnresolvedBindingPolicy UnresolvedPolicy)
	{
		const EDelegateBindingSignatureCompatibility Compatibility =
			CheckDelegateBindingSignature(SignatureFunction, Delegate.GetUObjectEvenIfUnreachable(), Delegate.GetFunctionName());

		if (ShouldNullDelegateBinding(Compatibility, UnresolvedPolicy))
		{
			Delegate.Unbind();
			return true;
		}
		return false;
	}

	/**
	 * Nulls every binding in a multicast invocation list whose target resolves to a signature-incompatible
	 * function (and, under EUnresolvedBindingPolicy::Null, whose target cannot be resolved). Returns the number nulled.
	 * Nulls in place (preserving list size and order) rather than removing, so a load-time call does not disturb the
	 * positional pairing FMulticastDelegateProperty::InstanceSubobjects makes between this list and its archetype's.
	 */
	template <typename MulticastDelegateType>
	int32 NullIncompatibleMulticastBindings(TNotNull<const UFunction*> SignatureFunction, MulticastDelegateType& MulticastDelegate, EUnresolvedBindingPolicy UnresolvedPolicy)
	{
		return MulticastDelegate.UnbindByPredicate(
			[SignatureFunction, UnresolvedPolicy](const typename MulticastDelegateType::InvocationListType::ElementType& Binding)
			{
				const EDelegateBindingSignatureCompatibility Compatibility =
					CheckDelegateBindingSignature(SignatureFunction, Binding.GetUObjectEvenIfUnreachable(), Binding.GetFunctionName());
				return ShouldNullDelegateBinding(Compatibility, UnresolvedPolicy);
			});
	}
}
