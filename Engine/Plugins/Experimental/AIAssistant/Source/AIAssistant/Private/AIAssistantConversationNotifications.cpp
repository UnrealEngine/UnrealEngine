// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantConversationNotifications.h"

#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"


namespace UE::AIAssistant
{
	FConversationNotifications::FConversationNotifications() = default;

	FConversationNotifications::~FConversationNotifications() = default;

	void FConversationNotifications::SetCounts(int32 InUnreadCount, int32 InAttentionCount)
	{
		check(IsInGameThread());
		const bool bUnreadRose = bHasBaseline && InUnreadCount > UnreadCount;
		const bool bAttentionRose = bHasBaseline && InAttentionCount > AttentionCount;
		UnreadCount = InUnreadCount;
		AttentionCount = InAttentionCount;
		bHasBaseline = true;
		if (bUnreadRose)
		{
			OnNotificationRaised.Broadcast(ENotificationKind::Unread);
		}
		if (bAttentionRose)
		{
			OnNotificationRaised.Broadcast(ENotificationKind::NeedsAttention);
		}
	}

	void FConversationNotifications::Reset()
	{
		check(IsInGameThread());
		UnreadCount = 0;
		AttentionCount = 0;
		bHasBaseline = false;
	}

	int32 FConversationNotifications::GetUnreadConversationCount() const
	{
		check(IsInGameThread());
		return UnreadCount;
	}

	int32 FConversationNotifications::GetAttentionConversationCount() const
	{
		check(IsInGameThread());
		return AttentionCount;
	}
}
