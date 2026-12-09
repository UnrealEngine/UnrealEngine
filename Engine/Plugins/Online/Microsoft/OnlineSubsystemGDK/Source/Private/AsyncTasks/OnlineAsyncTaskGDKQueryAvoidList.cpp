// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_GRDK
#include "OnlineAsyncTaskGDKQueryAvoidList.h"
#include "OnlineIdentityInterfaceGDK.h"
#include "OnlineSubsystemGDKPrivate.h"
#include "OnlineSubsystemGDK.h"

FOnlineAsyncTaskGDKQueryAvoidList::FOnlineAsyncTaskGDKQueryAvoidList(FOnlineSubsystemGDK* InGDKInterface, FGDKContextHandle InGDKContext, const FUniqueNetIdGDKRef& InUserIdGDK)
	: FOnlineAsyncTaskGDK(InGDKInterface, TEXT("FOnlineAsyncTaskGDKQueryAvoidList"))
	, UserIdGDK(InUserIdGDK)
	, GDKContext(InGDKContext)
{
}

void FOnlineAsyncTaskGDKQueryAvoidList::Initialize()
{
	HRESULT Result = XblPrivacyGetAvoidListAsync(GDKContext, *AsyncBlock);

	if(Result != S_OK)
	{
		OutError = FString::Printf(TEXT("Error querying block list, error: (0x%0.8X)."), Result);
		UE_LOG_ONLINE(Error, TEXT("%s"), *OutError);

		bWasSuccessful = false;
		bIsComplete = true;
	}
}

void FOnlineAsyncTaskGDKQueryAvoidList::ProcessResults()
{
	uint64 ResultCount = 0;
	HRESULT Result = XblPrivacyGetAvoidListResultCount(*AsyncBlock, &ResultCount);
	if (Result == S_OK)
	{
		if (ResultCount > 0)
		{
			uint64* AvoidListResults = new uint64[ResultCount];
			Result = XblPrivacyGetAvoidListResult(*AsyncBlock, ResultCount, AvoidListResults);
			if (Result == S_OK)
			{
				for (uint64 i = 0; i < ResultCount; ++i)
				{
					uint64 AvoidId = AvoidListResults[i];

					AvoidList.Emplace(MakeShared<FOnlineBlockedPlayerGDK>(AvoidId));
				}

				bWasSuccessful = true;
				bIsComplete = true;
			}
			else
			{
				OutError = FString::Printf(TEXT("Error querying block list, error: (0x%0.8X)."), Result);
				UE_LOG_ONLINE(Error, TEXT("%s"), *OutError);
				bWasSuccessful = false;
				bIsComplete = true;
			}
			delete[] AvoidListResults;
		}
		else
		{
			bWasSuccessful = true;
			bIsComplete = true;
		}
		
	}
	else
	{
		OutError = FString::Printf(TEXT("Error querying block list size, error: (0x%0.8X)."), Result);
		UE_LOG_ONLINE(Error, TEXT("%s"), *OutError);
		bWasSuccessful = false;
		bIsComplete = true;
	}
}

void FOnlineAsyncTaskGDKQueryAvoidList::Finalize()
{
	if (bWasSuccessful)
	{
		TArray<TSharedRef<FOnlineBlockedPlayerGDK>>& CachedAvoidList = Subsystem->GetFriendsGDK()->AvoidListMap.FindOrAdd(UserIdGDK);

		// Index the previously cached entries so existing weakptrs stay valid
		TUniqueNetIdMap<TSharedRef<FOnlineBlockedPlayerGDK>> PreviouslyBlockedById;
		PreviouslyBlockedById.Reserve(CachedAvoidList.Num());

		for (const TSharedRef<FOnlineBlockedPlayerGDK>& PreviouslyBlockedEntry : CachedAvoidList)
		{
			PreviouslyBlockedById.Emplace(PreviouslyBlockedEntry->UniqueNetIdGDK, PreviouslyBlockedEntry);
		}

		// Anyone newly present in the queried list is a new block; a differing count means someone was
		// unblocked. Together these cover every change to the set of blocked users.
		bBlockListChanged = CachedAvoidList.Num() != AvoidList.Num();
		for (TSharedRef<FOnlineBlockedPlayerGDK>& CurrentlyBlockedEntry : AvoidList)
		{
			if (const TSharedRef<FOnlineBlockedPlayerGDK>* PreviouslyBlockedEntry = PreviouslyBlockedById.Find(CurrentlyBlockedEntry->UniqueNetIdGDK))
			{
				// Still blocked - keep the cached object so existing weak pointers to it stay valid
				CurrentlyBlockedEntry = *PreviouslyBlockedEntry;
			}
			else
			{
				bBlockListChanged = true;
			}
		}

		// Cache new avoid list and keep previously cached list
		Swap(CachedAvoidList, AvoidList);
	}
}

void FOnlineAsyncTaskGDKQueryAvoidList::TriggerDelegates()
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FOnlineAsyncTaskGDKQueryAvoidList_TriggerDelegates);
	Subsystem->GetFriendsGDK()->TriggerOnQueryBlockedPlayersCompleteDelegates(*UserIdGDK, bWasSuccessful, OutError);
	if (bBlockListChanged)
	{
		const FPlatformUserId PlatformUserId = Subsystem->GetIdentityGDK()->GetPlatformUserIdFromUniqueNetId(*UserIdGDK);
		if (PlatformUserId == PLATFORMUSERID_NONE) 
		{
			return;
		}
		const int32 LocalUserNum = Subsystem->GetIdentityGDK()->GetLocalUserNumFromPlatformUserId(PlatformUserId);
		if (LocalUserNum == INDEX_NONE)
		{
			return;
		}
		Subsystem->GetFriendsGDK()->TriggerOnBlockListChangeDelegates(LocalUserNum, TEXT(""));
	}
}

#endif //WITH_GRDK