// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "Misc/SecureHash.h"
#include "UObject/Interface.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "InterchangeValueHashInterface.generated.h"

UINTERFACE(MinimalAPI)
class UInterchangeValueHashInterface : public UInterface
{
	GENERATED_BODY()
};

/** Implement this on an asset node whose might need to be compared using its property values. */
class IInterchangeValueHashInterface
{
	GENERATED_BODY()

public:
	/**
	 * Return a hash of the node property values. Two nodes with the same values return the same FGuid.
	 *
	 * @note A node can directly return the computed hash from its getters.
	 * See UE::Interchange::ValueHash::FromGetters.
	 */
	virtual FGuid ComputeValueHash() const = 0;
};

namespace UE::Interchange::ValueHash
{
	/**
	 * Return the hash of the properties the given getters read, combined with ParentHash.
	 * Orders of the getters is important.
	 */
	template<typename NodeType, typename... GetterTypes>
	FGuid FromGetters(const NodeType& Node, const FGuid& ParentHash, GetterTypes... Getters)
	{
		FSHA1 Sha;
		Sha.Update(reinterpret_cast<const uint8*>(&ParentHash), sizeof(ParentHash));

		// Each property goes in on its own, so a node with many properties does not end up with the 32 bits of
		// a single combined value. bIsSet goes in too, so an unset property and one set to its type default differ.
		auto AddProperty = [&Node, &Sha]<typename ValueType>(bool (NodeType::*Getter)(ValueType&) const)
		{
			ValueType Value{};
			const bool bIsSet = (Node.*Getter)(Value);
			const uint32 PropertyHash = bIsSet ? HashCombine(GetTypeHash(bIsSet), GetTypeHash(Value)) : GetTypeHash(bIsSet);
			Sha.Update(reinterpret_cast<const uint8*>(&PropertyHash), sizeof(PropertyHash));
		};

		// Runs left to right, so the getter order decides the hash.
		(AddProperty(Getters), ...);

		Sha.Final();

		uint32 Digest[5];
		Sha.GetHash(reinterpret_cast<uint8*>(Digest));
		return FGuid(Digest[0] ^ Digest[4], Digest[1], Digest[2], Digest[3]);
	}
}
