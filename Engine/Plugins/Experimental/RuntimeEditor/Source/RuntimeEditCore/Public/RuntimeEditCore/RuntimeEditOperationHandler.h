// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API RUNTIMEEDITCORE_API

class UObject;
class UScriptStruct;
class UWorld;

namespace UE::RuntimeEdit
{
	/** What an edit does to its targets, so that an authority can apply its per-object rules without knowing the operation. */
	enum class EEditEffect : uint8
	{
		Modify,
		Transform,
		Delete,
		Duplicate,
		Create,
	};

	/** What a handler is told about the batch it validates or applies. Holds its own copy of the requester, so it can be kept. */
	struct FOperationContext
	{
		UWorld& World;
		FRuntimeEditRequester Requester;

		/**
		 * Whether an editor was connected and owned the authored state when the batch started: an edit applied to this world alone would
		 * then be lost on the editor's next save. Read once per batch, so it keeps its value until the batch ends, even if the editor
		 * disconnects meanwhile.
		 */
		bool bEditorConnected = false;
	};

	/**
	 * Validates and applies one edit operation. Registered by the module that owns the operation, called by whichever authority runs
	 * the world, after the authority's own checks (access, permission, locks, policy, context) passed for the whole batch. Synchronous,
	 * game thread, in the authority's world.
	 */
	class IOperationHandler
	{
	public:
		virtual ~IOperationHandler() = default;

		virtual FName GetOperation() const = 0;

		virtual EEditEffect GetEffect() const = 0;

		/** The payload type, or null when the operation takes none. Any other payload is refused before Validate. */
		virtual const UScriptStruct* GetPayloadType() const = 0;

		/**
		 * Whether an AI's edit of this operation needs the requester's approval before it applies. False for an operation that changes
		 * nothing anyone else sees, such as a selection.
		 */
		virtual bool RequiresApproval() const
		{
			return true;
		}

		/**
		 * The object Target names in Context.World, or null. Resolves the Object domain; a handler whose operation owns a domain overrides
		 * this.
		 */
		UE_API virtual UObject* ResolveTarget(const FOperationContext& Context, const FRuntimeEditTargetId& Target) const;

		/**
		 * The operation's own rules: payload values, expected values, locks only the operation knows of. Adds one refusal per problem.
		 * Never writes.
		 */
		virtual void Validate(const FOperationContext& Context, const FRuntimeEdit& Edit, TArray<FRuntimeEditRefusal>& OutRefusals) const = 0;

		/**
		 * Called once per edit, after every edit of the batch validated. Sets OutOutcome.bApplied and reports what was really applied in
		 * OutOutcome.Details, or adds a refusal and leaves the world as it found it: a handler that writes several values restores the
		 * earlier ones itself.
		 */
		virtual void Apply(const FOperationContext& Context, const FRuntimeEdit& Edit, FRuntimeEditOutcome& OutOutcome, TArray<FRuntimeEditRefusal>& OutRefusals) = 0;
	};

	/**
	 * Keeps a handler registered for its operation while this object lives; hold one per operation in the owning module. Process-wide,
	 * so it does not matter whether an authority exists yet. One handler per operation: registering a taken operation is refused and
	 * logged, and the first handler stays. Game thread only.
	 */
	class FOperationHandlerRegistration
	{
	public:
		UE_API explicit FOperationHandlerRegistration(TSharedRef<IOperationHandler> InHandler);
		UE_API ~FOperationHandlerRegistration();

		FOperationHandlerRegistration(const FOperationHandlerRegistration&) = delete;
		FOperationHandlerRegistration& operator=(const FOperationHandlerRegistration&) = delete;

		bool IsRegistered() const
		{
			return bRegistered;
		}

	private:
		TSharedRef<IOperationHandler> Handler;
		FName Operation;
		bool bRegistered = false;
	};

	/** Null when no module registered Operation. Game thread only: null, with an ensure, from another thread. */
	[[nodiscard]] UE_API TSharedPtr<IOperationHandler> FindOperationHandler(FName Operation);

	/**
	 * The actor, or subobject of an actor, that an Object-domain target names in one of World's visible levels. Loads nothing.
	 *
	 * Null for:
	 * - another domain, or a missing object;
	 * - an actor that is destroyed or being destroyed, one of its subobjects, or a level object that belongs to no actor;
	 * - an actor of a level being removed, or of a game world's level that is not visible yet. In an editor world, a level the user
	 *   hid counts as visible;
	 * - anything outside World's levels: a default object or archetype, an asset, the world itself, another world's actor.
	 *
	 * Safe on an id that came from a model: it follows no redirect, makes no call on a default object or archetype, and refuses an id
	 * holding a name that does not exist yet. Where names keep their case (editor builds), it also refuses a name spelled with another
	 * case than the existing one.
	 *
	 * In PIE, an id without the UEDPIE_<n>_ prefix gets World's prefix, whichever PIE world is ticking.
	 *
	 * Resolving can still add names:
	 * - in PIE, World's prefixed package name;
	 * - in a World Partition game world, one name per actor name and level instance, for a path through a level instance that is not
	 *   found directly.
	 *
	 * Game thread only: null, with an ensure, from another thread.
	 */
	[[nodiscard]] UE_API UObject* ResolveObjectTarget(UWorld& World, const FRuntimeEditTargetId& Target);
}

#undef UE_API
