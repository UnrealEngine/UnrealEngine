// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Blackboard/BlackboardChangeListener.h"
#include "Containers/Array.h"
#include "Listenable.h"
#include "Misc/Optional.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"
#include "Templates/Function.h"
#include "Templates/NonNullPointer.h"
#include "Templates/UniquePtr.h"
#include "VerseString.h"
#include "VerseTuple.h"
#include "VerseType.h"

#include "AI.blackboard.gen.h"
#include "AI.blackboard_key_type.gen.h"

class UBlackboardComponent;
enum class EVerseTrue : uint8;

namespace verse
{
	class entity;

	/**
	 * Native counterpart of the Verse `blackboard`: typed access to one blackboard component, and an event for the value changes.
	 * The event can signal without a net change (synchronized keys, or a change reverted while a behavior tree paused the
	 * notifications), signals once per key for the changes made while notifications are paused, and does not report the
	 * changes made before the next tick after the first bind.
	 * The owner of the object sets a resolver that gives the component to use; every Verse call resolves it again, so the object
	 * follows its owner to a new component and keeps one identity, and subscriptions to its event stay valid.
	 */
	class blackboard : public UObject
	{
		BLACKBOARD_DEF();

	public:
		using FBlackboardResolver = TFunction<UBlackboardComponent*()>;

		/** Sets the function that gives the blackboard component to use. It is called on each operation, on the game thread. */
		VERSEBLACKBOARD_API void SetBlackboardResolver(FBlackboardResolver&& InResolver);

		bool HasBlackboardResolver() const
		{
			return static_cast<bool>(Resolver);
		}

		/**
		 * Returns the blackboard component to use, or null when there is none or its memory is not allocated yet.
		 * Moves the change listener to a component that is not the observed one, and stops it when there is none, so that the
		 * event never reports the changes of another character's blackboard. The event follows a new component or asset only
		 * at the next call on this object that succeeds: a failing call rolls back its transaction, and its rebind with it. A
		 * report is also checked against the current component of the resolver, so it does not depend on that rebind.
		 */
		VERSEBLACKBOARD_API UBlackboardComponent* ResolveBlackboard() const;

		// Verse natives. A <decides> result is returned as a TOptional, except a struct result, which VNI passes as the last parameter.
		VERSEBLACKBOARD_API TOptional<EVerseTrue> IsSameKey(verse::string const& A, verse::string const& B) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> HasKey(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<Eblackboard_key_type> GetKeyType(verse::string const& Key) const;
		VERSEBLACKBOARD_API TArray<verse::tuple<verse::string, Eblackboard_key_type>> GetKeys() const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> IsSet(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> ClearValue(verse::string const& Key);

		VERSEBLACKBOARD_API TOptional<bool> GetLogic(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetLogic(verse::string const& Key, bool Value);
		VERSEBLACKBOARD_API TOptional<int64> GetInt(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetInt(verse::string const& Key, int64 Value);
		VERSEBLACKBOARD_API TOptional<double> GetFloat(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetFloat(verse::string const& Key, double Value);
		VERSEBLACKBOARD_API TOptional<verse::string> GetString(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetString(verse::string const& Key, verse::string const& Value);
		VERSEBLACKBOARD_API TOptional<verse::string> GetName(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetName(verse::string const& Key, verse::string const& Value);
		VERSEBLACKBOARD_API void GetVector(verse::string const& Key, TOptional<FVVector3>& OutValue) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetVector(verse::string const& Key, FVVector3 const& Value);
		VERSEBLACKBOARD_API void GetRotation(verse::string const& Key, TOptional<FVRotation>& OutValue) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetRotation(verse::string const& Key, FVRotation const& Value);
		VERSEBLACKBOARD_API TOptional<TNonNullPtr<entity>> GetEntity(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetEntity(verse::string const& Key, TNonNullPtr<entity> Value);
		VERSEBLACKBOARD_API TOptional<castable_subtype<entity>> GetEntityClass(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetEntityClass(verse::string const& Key, castable_subtype<entity> Value);
		VERSEBLACKBOARD_API TOptional<int64> GetEnumValue(verse::string const& Key) const;
		VERSEBLACKBOARD_API TOptional<EVerseTrue> SetEnumValue(verse::string const& Key, int64 Value);

	private:
		/** Signals ValueChangedEvent with the name of the key when the event has a listener. */
		void HandleValueChanged(FName KeyName) const;

		TVal<TInterfaceInstance<listenable>> ValueChangedEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

		FBlackboardResolver Resolver;

		/**
		 * Created on the first ResolveBlackboard call that finds a component. Mutable because the Verse natives are const and
		 * ResolveBlackboard binds the listener lazily to the component of the moment; it caches nothing that changes a result.
		 */
		mutable TUniquePtr<UE::VerseBlackboard::FBlackboardChangeListener> Listener;
	};
}
