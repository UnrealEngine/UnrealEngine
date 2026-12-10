// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Hash/Fnv.h"
#include "LockdownData.generated.h"

UENUM()
enum class ELockdownType : int32
{
	None = 0,
	Controlled,
	Hardcore
};

struct FCaseInsensitiveStringKeyFuncs : DefaultKeyFuncs<FString, false>
{
	static FORCEINLINE bool Matches(const FString& A, const FString& B)
	{
		return A.Equals(B, ESearchCase::IgnoreCase);
	}
	static FORCEINLINE uint32 GetKeyHash(const FString& Key)
	{
		const FString Lower = Key.ToLower();
		return UE::HashStringFNV1a32(MakeStringView(*Lower));
	}
};

struct FLockdownTagRequirement
{
	FString GroupName;
	FString Tag;
	// Empty means the tag alone is enough
	TSet<FString, FCaseInsensitiveStringKeyFuncs> Approvers;
};

struct FSubmitToolLockdownData
{
	TSet<FString, FCaseInsensitiveStringKeyFuncs> GroupNames;
	TSet<FString, FCaseInsensitiveStringKeyFuncs> GroupMessages;
	ELockdownType LockdownType = ELockdownType::None;
	// Keyed by lockdown file id and group name, each group is satisfied independently even when groups share a tag or name
	TMap<FString, FLockdownTagRequirement> RequiredTags;
	bool bIsAllowlisted = true;
	bool bAllowIntegrationRequests = true;

	void Append(FSubmitToolLockdownData&& OtherLockdown)
	{
		if (OtherLockdown.LockdownType == ELockdownType::None)
		{
			return;
		}

		GroupNames.Append(MoveTemp(OtherLockdown.GroupNames));
		GroupMessages.Append(MoveTemp(OtherLockdown.GroupMessages));
		RequiredTags.Append(MoveTemp(OtherLockdown.RequiredTags));
		bIsAllowlisted &= OtherLockdown.bIsAllowlisted;
		bAllowIntegrationRequests &= OtherLockdown.bAllowIntegrationRequests;
		if (LockdownType < OtherLockdown.LockdownType)
		{
			LockdownType = OtherLockdown.LockdownType;
		}
	}
};
