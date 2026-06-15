// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_GRDK
#include "OnlineAsyncTaskGDKQueryAvoidList.h"
#include "Algo/AnyOf.h"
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
		// Cache new avoid list and keep previously cached list
		Swap(CachedAvoidList, AvoidList);
		
		if (CachedAvoidList.Num() != AvoidList.Num())
		{
			bBlockListChanged = true;
		}
		else if (!AvoidList.IsEmpty())
		{
			// Check whether the entries match
			FUniqueNetIdSet PreviousUsersInAvoidList;
			for (const TSharedRef<FOnlineBlockedPlayerGDK>& PreviouslyBlockedEntry : AvoidList)
			{
				PreviousUsersInAvoidList.Emplace(MoveTemp(PreviouslyBlockedEntry->UniqueNetIdGDK));
			}
			bBlockListChanged = Algo::AnyOf(CachedAvoidList, [&PreviousUsersInAvoidList](const TSharedRef<FOnlineBlockedPlayerGDK>& CurrentlyBlockedEntry)
				{
					return !PreviousUsersInAvoidList.Contains(CurrentlyBlockedEntry->UniqueNetIdGDK);
				});
		}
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