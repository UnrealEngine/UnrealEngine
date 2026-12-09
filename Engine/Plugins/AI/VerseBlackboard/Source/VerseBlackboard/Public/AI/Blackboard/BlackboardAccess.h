// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BlackboardData.h"
#include "Containers/Array.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "VerseString.h"

#include "AI.blackboard_key_type.gen.h"

class UBlackboardKeyType;

/**
 * Typed access to a blackboard component for the Verse `blackboard` class. Every function checks the key and its type,
 * and fails instead of asserting: a missing key, a key of another type, or a component whose memory is not allocated.
 */
namespace UE::VerseBlackboard
{
	/**
	 * Converts the Verse name of a key. Returns false, and leaves OutName unchanged, for an empty name, a name too long for
	 * an FName, or a name that no FName uses yet: no key can have that name, and the lookup does not grow the name table.
	 */
	bool TryMakeKeyName(verse::string const& Key, FName& OutName);

	/** True when A and B are the same non-empty key name, compared without case as the key lookup does. Does not grow the name table. */
	bool IsSameKeyName(verse::string const& A, verse::string const& B);

	/** Converts the value of a Name key. Returns false for a name too long for an FName; an empty string gives NAME_None. */
	bool TryMakeNameValue(verse::string const& Value, FName& OutName);

	/** True when Blackboard has an asset and the memory of its values is allocated. */
	bool IsReady(const UBlackboardComponent& Blackboard);

	/** Verse type of a key type object; Other for null or for a class that this API does not handle. */
	Eblackboard_key_type GetVerseKeyType(const UBlackboardKeyType* KeyType);

	/** Returns the entry of KeyName and sets OutKeyID, or returns null when the key does not exist or its value memory is not allocated. */
	const FBlackboardEntry* FindKey(const UBlackboardComponent& Blackboard, FName KeyName, FBlackboard::FKey& OutKeyID);

	/** Appends the name and the Verse type of every key of Blackboard to OutKeys, in key ID order: the keys of the parent assets first. */
	void ListKeys(const UBlackboardComponent& Blackboard, TArray<TTuple<FName, Eblackboard_key_type>>& OutKeys);

	/** Reads KeyName when it exists and its key type is exactly TKeyClass. */
	template <typename TKeyClass>
	bool TryGetValue(const UBlackboardComponent& Blackboard, FName KeyName, typename TKeyClass::FDataType& OutValue)
	{
		FBlackboard::FKey KeyID = FBlackboard::InvalidKey;
		const FBlackboardEntry* Entry = FindKey(Blackboard, KeyName, KeyID);
		if (!Entry || Entry->KeyType->GetClass() != TKeyClass::StaticClass())
		{
			return false;
		}

		OutValue = Blackboard.GetValue<TKeyClass>(KeyID);
		return true;
	}

	/** Writes KeyName when it exists and its key type is exactly TKeyClass. The component notifies its observers when the value changes. */
	template <typename TKeyClass>
	bool TrySetValue(UBlackboardComponent& Blackboard, FName KeyName, typename TKeyClass::FDataType Value)
	{
		FBlackboard::FKey KeyID = FBlackboard::InvalidKey;
		const FBlackboardEntry* Entry = FindKey(Blackboard, KeyName, KeyID);
		if (!Entry || Entry->KeyType->GetClass() != TKeyClass::StaticClass())
		{
			return false;
		}

		return Blackboard.SetValue<TKeyClass>(KeyID, MoveTemp(Value));
	}

	/** Reads an Enum key. A NativeEnum key is refused: its value size is 0, so its offset points past the value memory. */
	bool TryGetEnumValue(const UBlackboardComponent& Blackboard, FName KeyName, uint8& OutValue);

	/** Writes an Enum key; a NativeEnum key is refused. Returns false, and changes nothing, for a value outside 0..255. */
	bool TrySetEnumValue(UBlackboardComponent& Blackboard, FName KeyName, int64 Value);

	/** Writes a Float key. Returns false, and changes nothing, for NaN or a value outside the float range. */
	bool TrySetFloatValue(UBlackboardComponent& Blackboard, FName KeyName, double Value);

	/** Writes a Vector key. Returns false, and changes nothing, for NaN or a component of FLT_MAX or more, such as FAISystem::InvalidLocation: the key reads it as unset. */
	bool TrySetVectorValue(UBlackboardComponent& Blackboard, FName KeyName, const FVector& Value);

	/** Writes an Object key. Returns false, and changes nothing, when Value is not an instance of the BaseClass of the key; a null BaseClass allows any object. */
	bool TrySetObjectValue(UBlackboardComponent& Blackboard, FName KeyName, UObject* Value);

	/** Writes a Class key. Returns false, and changes nothing, when Value is not a child of the BaseClass of the key; a null BaseClass allows any class. */
	bool TrySetClassValue(UBlackboardComponent& Blackboard, FName KeyName, UClass* Value);

	/** Writes an Int key. Returns false, and changes nothing, for a value outside the int32 range. */
	bool TrySetIntValue(UBlackboardComponent& Blackboard, FName KeyName, int64 Value);

	/** True when the key exists and holds a value (UBlackboardKeyType::WrappedIsEmpty is false). */
	bool IsValueSet(const UBlackboardComponent& Blackboard, FName KeyName);

	/** Clears the key, which notifies the observers when it held a value. Returns false when the key does not exist. */
	bool TryClearValue(UBlackboardComponent& Blackboard, FName KeyName);
}
