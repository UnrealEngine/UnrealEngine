// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"


namespace UE::Mass
{
	//-----------------------------------------------------------------------------
	// FArchetypeGroupType
	//-----------------------------------------------------------------------------
	struct FArchetypeGroupType
	{
		explicit FArchetypeGroupType(int32 Value = INDEX_NONE)
			: Identifier(Value)
		{
		}

		friend uint32 GetTypeHash(const FArchetypeGroupType& Instance)
		{
			return GetTypeHash(Instance.Identifier);
		}

		bool operator==(const FArchetypeGroupType Other) const
		{
			return Identifier == Other.Identifier;
		}

		bool operator<(const FArchetypeGroupType Other) const
		{
			return Identifier < Other.Identifier;
		}

		explicit operator int32() const
		{
			return Identifier;
		}

		bool IsValid() const
		{
			return Identifier != INDEX_NONE;
		}

	private:
		const int32 Identifier;
	};


	struct FArchetypeGroupID
	{
		constexpr static uint32 InvalidArchetypeGroupID = static_cast<uint32>(INDEX_NONE);

		FArchetypeGroupID(const uint32 InID = InvalidArchetypeGroupID)
			: ID(InID)
		{
			
		}

		bool IsValid() const
		{
			return ID != InvalidArchetypeGroupID;
		}

		operator int32() const
		{
			return static_cast<int32>(ID);
		}

	private:
		uint32 ID;
	};

	//-----------------------------------------------------------------------------
	// FArchetypeGroupHandle
	//-----------------------------------------------------------------------------
	struct FArchetypeGroupHandle
	{
		FArchetypeGroupHandle(const FArchetypeGroupType InGroupType, const FArchetypeGroupID InGroupID)
			: GroupType(InGroupType), GroupID(InGroupID)
		{
		}

		friend uint32 GetTypeHash(const FArchetypeGroupHandle& Instance)
		{
			const uint64 CombinedHandle = static_cast<uint64>(static_cast<int32>(Instance.GroupType)) << 32 | Instance.GroupID;
			return GetTypeHash(CombinedHandle);
		}

		FArchetypeGroupType GetGroupType() const
		{
			return GroupType;
		}

		FArchetypeGroupID GetGroupID() const
		{
			return GroupID;
		}

		bool operator<(const FArchetypeGroupHandle Other) const
		{
			return GroupType < Other.GroupType || (GroupType == Other.GroupType && GroupID < Other.GroupID);
		}

		void UpdateID(const FArchetypeGroupHandle Other)
		{
			if (ensureMsgf(Other.GroupType == GroupType, TEXT("Updating ID is only supported for group handles of the same type")))
			{
				new (this) FArchetypeGroupHandle(GroupType, Other.GroupID);
			}
		}

		bool IsValid() const
		{
			return GroupType.IsValid() && GroupID.IsValid();
		}

	private:
		const FArchetypeGroupType GroupType;
		const FArchetypeGroupID GroupID;
	};

	//-----------------------------------------------------------------------------
	// FArchetypeGroups
	//-----------------------------------------------------------------------------
	struct FArchetypeGroups
	{
		bool operator==(const FArchetypeGroups& OtherGroups) const;
		void Set(UE::Mass::FArchetypeGroups&& InGroups);
		void Add(FArchetypeGroupHandle GroupHandle);

		FArchetypeGroupID GetID(const FArchetypeGroupType GroupType) const
		{
			return IDContainer.IsValidIndex(static_cast<int32>(GroupType)) ? IDContainer[static_cast<int32>(GroupType)] : FArchetypeGroupID();
		}

		friend uint32 GetTypeHash(const FArchetypeGroups& Instance);

	protected:
		TSparseArray<FArchetypeGroupID> IDContainer;
	};

} // namespace UE::Mass
