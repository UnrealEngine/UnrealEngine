// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "RuntimeEditCore/RuntimeEditResultFuture.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API RUNTIMEEDITCORE_API

class UWorld;

namespace UE::RuntimeEdit
{
	/**
	 * Hands Batch to World's authority, which checks the whole batch, then applies it. The only way to submit an edit.
	 *
	 * Refused before any authority sees it, with every reason that applies:
	 * - Reasons::UnsetOrigin: the requester's origin is not set.
	 * - Reasons::NoRequester: a PlayerConnection requester names no player, or the player it names has left World.
	 * - Reasons::UnsupportedOrigin: a System requester names a player.
	 * - Reasons::EmptyBatch: the batch has no edit.
	 * - Reasons::BatchTooLarge: more than MaxEditsPerBatch edits, or more than MaxTargetsPerBatch targets in all.
	 * - Reasons::DuplicateEditId: two edits share an id.
	 * - Reasons::NoAuthority, only when none of the above applies: no authority runs World.
	 *
	 * Sets missing ids on its own copy of the batch: to tell which edit a refusal or an outcome names, call Batch.AssignMissingIds()
	 * first. Logs a refused batch, and tells every OnBatchCompleted listener once the result is final.
	 *
	 * Game thread only. From another thread it ensures and refuses with Reasons::WrongThread alone, and no listener is told.
	 */
	[[nodiscard]] UE_API TSharedRef<FResultFuture> Submit(UWorld& World, FRuntimeEditBatch Batch, FRuntimeEditRequester Requester);

	/**
	 * Makes Submit's checks without applying anything, for a host that asks before it shows an approval card.
	 *
	 * - Skips the approval, and the checks an authority makes only when it applies.
	 * - Refused for the same reasons as Submit, and for the authority's own.
	 * - Accepted, with no outcome, when nothing stands against the batch now. Submit checks again, as the world can change meanwhile.
	 * - Sets missing ids on its own copy, like Submit. Tells no OnBatchCompleted listener.
	 *
	 * Game thread only. From another thread it ensures and refuses with Reasons::WrongThread.
	 */
	[[nodiscard]] UE_API FRuntimeEditResult Check(UWorld& World, FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester);

	/**
	 * Checks and applies edit batches for one world: a server's game world, or an editor world. A tool never writes the world itself:
	 * it builds a batch and submits it. Game thread only.
	 */
	class IAuthority
	{
	public:
		virtual ~IAuthority() = default;

	protected:
		/**
		 * Answers Check: the checks SubmitBatch makes, without the approval and the apply-only checks, and nothing applied. The batch is
		 * as SubmitBatch gets it.
		 *
		 * Adds one refusal per problem, with EditId set on those about one edit. Refuses with Reasons::Unavailable unless overridden, so
		 * that an authority that cannot check without applying never looks like one that found nothing.
		 */
		UE_API virtual void CheckBatch(const FRuntimeEditBatch& Batch, const FRuntimeEditRequester& Requester, TArray<FRuntimeEditRefusal>& OutRefusals) const;

		/**
		 * Checks the whole batch, then applies it, edit by edit. Submit has already made sure that the ids are set, that no two edits
		 * share one, and that the batch holds 1 to MaxEditsPerBatch edits naming at most MaxTargetsPerBatch targets.
		 *
		 * - Returns the future of a FResultPromise it keeps until it completes it.
		 * - Completes before returning when it applies in its own world. Pending only means an applier finishes after a round trip.
		 * - Never reports a success it did not have: every refusal names its reason.
		 * - Sets EditId on every refusal about one edit, its operation handlers' refusals included.
		 */
		[[nodiscard]] virtual TSharedRef<FResultFuture> SubmitBatch(FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester) = 0;

		// Only Submit reaches an authority, so that no batch escapes OnBatchCompleted.
		friend UE_API TSharedRef<FResultFuture> Submit(UWorld& World, FRuntimeEditBatch Batch, FRuntimeEditRequester Requester);
		friend UE_API FRuntimeEditResult Check(UWorld& World, FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester);
	};

	/**
	 * Finds the authority of a world. Implemented by the product that owns edits in that world and registered as a modular feature through
	 * an FAuthorityProviderRegistration that its owner declares after it.
	 */
	class IAuthorityProvider : public IModularFeature
	{
	public:
		static UE_API const FName ModularFeatureName;

		virtual ~IAuthorityProvider() = default;

		/**
		 * World's authority, or null when this provider does not run it (a client world, a world it does not edit). May create it on the
		 * first call. Valid until the world is cleaned up; callers do not keep it.
		 */
		virtual IAuthority* FindAuthority(UWorld& World) = 0;
	};

	/**
	 * Keeps a provider registered as a modular feature while this object lives. The provider must be fully made before it and outlive
	 * it: declare it after the provider, never inside the provider's own class. One registration per provider: the feature list holds a
	 * provider once, so the first registration to go would unregister it for both. Game thread only.
	 */
	class FAuthorityProviderRegistration
	{
	public:
		UE_API explicit FAuthorityProviderRegistration(IAuthorityProvider& InProvider);
		UE_API ~FAuthorityProviderRegistration();

		FAuthorityProviderRegistration(const FAuthorityProviderRegistration&) = delete;
		FAuthorityProviderRegistration& operator=(const FAuthorityProviderRegistration&) = delete;

	private:
		IAuthorityProvider& Provider;
	};

	/**
	 * The authority of the first provider that answers for World, or null when none runs it. Registration order gives no priority, so at
	 * most one provider should answer for a world. Game thread only: null, with an ensure, from another thread.
	 */
	[[nodiscard]] UE_API IAuthority* FindAuthority(UWorld& World);

	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnBatchCompleted, UWorld& /*World*/, const FRuntimeEditRequester& /*Requester*/, const FRuntimeEditResult& /*Result*/);

	/**
	 * Fired once for every batch given to Submit on the game thread, accepted or refused, when its result is final: before Submit
	 * returns when the authority decided at once. Lets a host learn what a tool call really changed even when the call itself ended in an
	 * error, for example a device script that threw while reacting to an applied edit. Not fired when the world was collected before a
	 * late result; a world being torn down or cleaned up can still be told. Game thread only.
	 */
	[[nodiscard]] UE_API FOnBatchCompleted& OnBatchCompleted();
}

#undef UE_API
