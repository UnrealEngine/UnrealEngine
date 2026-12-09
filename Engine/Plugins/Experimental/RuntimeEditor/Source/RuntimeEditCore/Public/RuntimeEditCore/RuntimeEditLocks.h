// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "RuntimeEditCore/RuntimeEditOperationHandler.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API RUNTIMEEDITCORE_API

class APlayerState;
class UObject;
class UWorld;
struct FRuntimeEditRequester;

namespace UE::RuntimeEdit
{
	enum class ELockHolderKind : uint8
	{
		None,
		/** A player, by their player state. */
		Player,
		/** An editor user or connection, by its id. */
		Editor,
		/** A batch waiting to apply, by its id. */
		Batch,
	};

	/** Who holds a lock. A plain value, equal to another of the same kind and id. */
	struct FLockHolder
	{
		ELockHolderKind Kind = ELockHolderKind::None;

		/** Player only. */
		TWeakObjectPtr<const APlayerState> Player;

		/** Editor only. */
		FString EditorId;

		/** Batch only. */
		FGuid BatchId;

		[[nodiscard]] static UE_API FLockHolder MakePlayer(const APlayerState& PlayerState);
		[[nodiscard]] static UE_API FLockHolder MakeEditor(FString InEditorId);
		[[nodiscard]] static UE_API FLockHolder MakeBatch(const FGuid& InBatchId);

		/**
		 * The holder whose locks never block Requester: the player state of its player or, for an editor requester without a player, its
		 * AccountableId. Unset otherwise, and then every lock blocks it. Game thread only.
		 */
		[[nodiscard]] static UE_API FLockHolder ForRequester(const FRuntimeEditRequester& Requester);

		bool IsSet() const
		{
			return Kind != ELockHolderKind::None;
		}

		friend UE_API bool operator==(const FLockHolder& Lhs, const FLockHolder& Rhs);
	};

	/**
	 * A product's store of who holds what, such as the objects its players have selected. Registered with FLockSourceRegistration, so
	 * that every authority applies the same lock rule over it (FLockQuery). Its locks are exclusive: one holder at most per object.
	 * Game thread only.
	 */
	class ILockSource
	{
	public:
		virtual ~ILockSource() = default;

		/** Who holds the lock on Object itself in World; unset when nobody does. */
		virtual FLockHolder FindHolder(UWorld& World, const UObject& Object) const = 0;

		/** Calls Visit once for every lock held in World, with the locked object and its holder. */
		virtual void ForEachLock(UWorld& World, TFunctionRef<void(const UObject& Object, const FLockHolder& Holder)> Visit) const = 0;
	};

	/**
	 * Keeps a lock source registered while this object lives; the source must outlive it. Each registration counts: a source registered
	 * twice is read until both registrations are gone. Game thread only.
	 */
	class FLockSourceRegistration
	{
	public:
		UE_API explicit FLockSourceRegistration(ILockSource& InSource);
		UE_API ~FLockSourceRegistration();

		FLockSourceRegistration(const FLockSourceRegistration&) = delete;
		FLockSourceRegistration& operator=(const FLockSourceRegistration&) = delete;

	private:
		ILockSource& Source;
	};

	/**
	 * Tells an object's edit parent, the object it moves and goes with, for the objects a product knows: the parent, or null for none,
	 * when Object is one of them; unset when it is not.
	 */
	using FParentResolver = TFunction<TOptional<const UObject*>(const UObject& Object)>;

	/**
	 * Object's edit parent: the first registered resolver's answer for it or, when none knows it, core's rule. Null for none. Game thread
	 * only.
	 *
	 * Core's rule works per actor: an actor's parent is the actor it is attached to, and a component's or other subobject's parent is
	 * the actor it belongs to. It does not follow attachment between components: a component attached to another component, or an actor
	 * attached to a component, counts as a child of that component's actor, not of the component. So a lock on such a child does not
	 * block an edit of the component that moves it, only an edit of its actor. A product whose locks or edits name components registers
	 * a parent resolver for them (FParentResolverRegistration).
	 */
	[[nodiscard]] UE_API const UObject* FindEditParent(const UObject& Object);

	/** Keeps a parent resolver asked by FindEditParent, before core's own rule, while this object lives. Game thread only. */
	class FParentResolverRegistration
	{
	public:
		UE_API explicit FParentResolverRegistration(FParentResolver InResolver);
		UE_API ~FParentResolverRegistration();

		FParentResolverRegistration(const FParentResolverRegistration&) = delete;
		FParentResolverRegistration& operator=(const FParentResolverRegistration&) = delete;

	private:
		friend UE_API const UObject* FindEditParent(const UObject& Object);

		FParentResolver Resolver;
	};

	/**
	 * The lock rule every authority applies, over every registered lock source.
	 *
	 * An edit of Subject is blocked when someone other than Holder holds:
	 * - Subject itself;
	 * - one of its edit parents, at any depth;
	 * - one of its edit children, at any depth, since they move and go with it. Not for a Create, whose Subject is where the new
	 *   object goes.
	 *
	 * Parents and children are those FindEditParent gives, so without a product's resolver the rule works per actor: see FindEditParent.
	 *
	 * Gathers once, when made, which objects have a locked edit child, then answers for many subjects, asking the sources once about
	 * each subject or parent it meets and keeping the answer: make one per batch, and never keep one across ticks.
	 *
	 * Game thread only.
	 */
	class FLockQuery
	{
	public:
		UE_API FLockQuery(UWorld& InWorld, const FLockHolder& InHolder);

		/** Who blocks Holder's edit of Effect on Subject; unset when nobody does. */
		[[nodiscard]] UE_API FLockHolder FindBlocker(const UObject& Subject, EEditEffect Effect) const;

	private:
		/** Who other than Holder holds Object or one of its edit parents; unset when nobody does. */
		FLockHolder FindHolderOnOrAbove(const UObject& Object) const;

		UWorld& World;
		FLockHolder Holder;

		/** For every edit parent of an object that someone other than Holder locks, one of those holders. */
		TMap<FObjectKey, FLockHolder> HolderBelow;

		/** For every object a FindBlocker walk met, who other than Holder holds it or one of its edit parents; unset for nobody. */
		mutable TMap<FObjectKey, FLockHolder> HolderOnOrAbove;
	};

	/** The lock rule for one subject: FLockQuery(World, Holder).FindBlocker(Subject, Effect). */
	[[nodiscard]] UE_API FLockHolder FindLockBlocker(UWorld& World, const UObject& Subject, const FLockHolder& Holder, EEditEffect Effect);
}

#undef UE_API
