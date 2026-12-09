// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "User/ISocialUserList.h"
#include "Containers/Ticker.h"

class IOnlinePartyRequestToJoinInfo;
class UPartyMember;
class USocialParty;
class USocialToolkit;
enum class EPartyRequestToJoinRemovedReason : uint8;

class USocialUser;

enum class EMemberExitedReason : uint8;
typedef TSharedRef<const IOnlinePartyRequestToJoinInfo> IOnlinePartyRequestToJoinInfoConstRef;

namespace UserListSortPrivate
{
	// Comparison rank for a user's online status. Shared by the cached-sort path (baked at refresh
	// time) and the legacy per-sort path so the two can never disagree.
	enum class EOnlineStatusSort : uint8
	{
		Online,
		Away,
		DoNotDisturb,
		Offline,
		Max
	};
}

class FSocialUserList : public ISocialUserList, public TSharedFromThis<FSocialUserList>
{
	friend class USocialToolkit;
public:
	static TSharedRef<FSocialUserList> CreateUserList(const USocialToolkit& InOwnerToolkit, const FSocialUserListConfig& Config);

	FOnUserAdded& OnUserAdded() const override { return OnUserAddedEvent; }
	FOnUserRemoved& OnUserRemoved() const override { return OnUserRemovedEvent; }
	FOnUpdateComplete& OnUpdateComplete() const override { return OnUpdateCompleteEvent; }

	virtual FString GetListName() const override { return ListConfig.Name; }

	virtual void UpdateNow() override;
	virtual void SetAllowAutoUpdate(bool bIsEnabled) override;
	virtual void SetAllowSortDuringUpdate(bool bIsEnabled) override;
	virtual const TArray<TWeakObjectPtr<USocialUser>>& GetUsers() const override { return Users; }

	bool HasPresenceFilters() const;

protected:
	const FSocialUserListConfig& GetListConfig() const { return ListConfig; }
	virtual void MarkUserAsDirty(USocialUser& User) override;

private:
	void HandleOwnerToolkitReset();

	void HandlePartyInviteReceived(USocialUser& InvitingUser);
	void HandlePartyInviteRemoved(USocialUser& InvitingUser);
	void HandlePartyInviteHandled(USocialUser* InvitingUser);

	void HandleFriendInviteReceived(USocialUser& User, ESocialSubsystem SubsystemType);
	void HandleFriendInviteRemoved(ESocialSubsystem SubsystemType, USocialUser* User);

	void HandleFriendshipEstablished(USocialUser& NewFriend, ESocialSubsystem SubsystemType, bool bIsNewRelationship);
	void HandleFriendRemoved(ESocialSubsystem SubsystemType, USocialUser* User);
	
	void HandleUserBlocked(USocialUser& BlockedUser, ESocialSubsystem SubsystemType, bool bIsNewRelationship);
	void HandleUserBlockStatusChanged(ESocialSubsystem SubsystemType, bool bIsBlocked, USocialUser* User);

	void HandleRecentPlayerAdded(USocialUser& AddedUser, ESocialSubsystem SubsystemType, bool bIsNewRelationship);
	void HandleRecentPlayerRemoved(USocialUser& RemovedUser, ESocialSubsystem SubsystemType);
	
	void HandleUserPresenceChanged(ESocialSubsystem SubsystemType, USocialUser* User);
	void HandleUserGameSpecificStatusChanged(USocialUser* User);

	void HandleRequestToJoinReceived(USocialUser& SocialUser, IOnlinePartyRequestToJoinInfoConstRef Request);
	void HandleRequestToJoinRemoved(USocialUser& SocialUser, IOnlinePartyRequestToJoinInfoConstRef Request, EPartyRequestToJoinRemovedReason Reason);

	void TryAddUser(USocialUser& User);
	void TryAddUserFast(USocialUser& User);

	void TryRemoveUser(USocialUser& User);
	void TryRemoveUserFast(USocialUser& User);
	
	bool EvaluateUserPresence(const USocialUser& User, ESocialSubsystem SubsystemType);
	bool EvaluatePresenceFlag(bool bPresenceValue, ESocialUserStateFlags Flag) const;

	bool HandleAutoUpdateList(float);
	void UpdateListInternal();

	void HandlePartyJoined(USocialParty& Party);
	void HandlePartyLeft(EMemberExitedReason Reason, USocialParty* LeftParty);
	void HandlePartyMemberCreated(UPartyMember& Member);
	void HandlePartyMemberLeft(EMemberExitedReason Reason, UPartyMember* Member, bool bUpdateNow);

	USocialUser* FindOwnersRelationshipTo(UPartyMember& TargetPartyMember) const;
	void MarkPartyMemberAsDirty(UPartyMember& PartyMember);

	struct FCachedSortData
	{
		UserListSortPrivate::EOnlineStatusSort OnlineStatusSortValue = UserListSortPrivate::EOnlineStatusSort::Max;
		bool bPlayingThisGame = false;
		FString DisplayName;
		TArray<int64> SortParams;

		bool operator==(const FCachedSortData& Other) const
		{
			return OnlineStatusSortValue == Other.OnlineStatusSortValue
				&& bPlayingThisGame == Other.bPlayingThisGame
				&& SortParams == Other.SortParams
				&& DisplayName == Other.DisplayName;
		}

		// Status rank, then playing-this-game, then the custom parameters (descending, only when
		// counts match), then display name — matching FUserSortData::operator<.
		bool operator<(const FCachedSortData& Other) const
		{
			if (OnlineStatusSortValue != Other.OnlineStatusSortValue)
			{
				return OnlineStatusSortValue < Other.OnlineStatusSortValue;
			}
			if (bPlayingThisGame != Other.bPlayingThisGame)
			{
				return bPlayingThisGame > Other.bPlayingThisGame;
			}
			if (SortParams.Num() == Other.SortParams.Num())
			{
				for (int32 SortIndex = 0; SortIndex < SortParams.Num(); ++SortIndex)
				{
					if (SortParams[SortIndex] != Other.SortParams[SortIndex])
					{
						return SortParams[SortIndex] > Other.SortParams[SortIndex];
					}
				}
			}
			return DisplayName < Other.DisplayName;
		}
	};

	// Rebuilds the cache entry for User. Returns true when the sort-relevant key changed.
	bool RefreshCachedSortData(USocialUser& User);

	// True when this list opted into sort-data caching (config) and sort cache is enabled
	bool IsSortDataCacheEnabled() const;

	// A user's sort inputs changed through something other than presence; re-evaluate on the next update.
	void HandleUserSortDataInvalidated(USocialUser* User);

private:
	FSocialUserList(const USocialToolkit& InOwnerToolkit, const FSocialUserListConfig& Config);
	void InitializeList();

	TWeakObjectPtr<const USocialToolkit> OwnerToolkit;
	TArray<TWeakObjectPtr<USocialUser>> Users;
	TArray<TWeakObjectPtr<USocialUser>> PendingAdds;

	TSet<TWeakObjectPtr<USocialUser>> UsersWithDirtyPresence;
	TArray<TWeakObjectPtr<const USocialUser>> PendingRemovals;

	TMap<TWeakObjectPtr<USocialUser>, FCachedSortData> CachedSortData;

	FSocialUserListConfig ListConfig;

	bool bNeedsSort = false;
	bool bPendingSortKeysChanged = false;
	int32 AutoUpdateRequests = 0;
	float AutoUpdatePeriod = .5f;
	FTSTicker::FDelegateHandle UpdateTickerHandle;

	mutable FOnUserAdded OnUserAddedEvent;
	mutable FOnUserRemoved OnUserRemovedEvent;
	mutable FOnUpdateComplete OnUpdateCompleteEvent;
};
