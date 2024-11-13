// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassArchetypeGroup.h"


namespace UE::Mass
{
	//-----------------------------------------------------------------------------
	// FArchetypeGroups
	//-----------------------------------------------------------------------------
	bool FArchetypeGroups::operator==(const FArchetypeGroups& OtherGroups) const
	{
		return IDContainer == OtherGroups.IDContainer;
	}

	void FArchetypeGroups::Set(FArchetypeGroups&& InGroups)
	{
		IDContainer = MoveTemp(InGroups.IDContainer);
	}

	void FArchetypeGroups::Add(FArchetypeGroupHandle GroupHandle)
	{
		const int32 GroupTypeIndex = static_cast<int32>(GroupHandle.GetGroupType());
		if (IDContainer.IsValidIndex(GroupTypeIndex))
		{
			IDContainer[GroupTypeIndex] = GroupHandle.GetGroupID();
		}
		else
		{
			IDContainer.EmplaceAt(GroupTypeIndex, GroupHandle.GetGroupID());
		}
	}

	uint32 GetTypeHash(const FArchetypeGroups& Instance)
	{
		uint32 Hash = 0;

		for (auto It = Instance.IDContainer.CreateConstIterator(); It; ++It)
		{
			const FArchetypeGroupHandle GroupHandle(FArchetypeGroupType(It.GetIndex()), Instance.IDContainer[It.GetIndex()]);
			Hash = HashCombine(Hash, GetTypeHash(GroupHandle));
		}

		return Hash;
	}
} // namespace UE::Mass
