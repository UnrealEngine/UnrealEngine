// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Text.h"


namespace UE::AIAssistant
{
	// How the "Ask AI" button's needs-attention badge relates to its unread-count badge.
	enum class EAttentionBadgeStyle : uint8
	{
		// While any conversation needs attention, the attention badge takes the count's place.
		ReplacesUnreadCount,
		// The attention badge is drawn on top of the unread count rather than hiding it. The
		// count keeps meaning "unread conversations", not "requests waiting".
		AlongsideUnreadCount,
	};

	// Which badges the "Ask AI" button shows, and what the count badge says.
	struct FStatusBarBadgeState
	{
		// Whether the blue badge carrying the number of unread conversations is shown.
		bool bShowUnreadCount = false;
		// Text of the unread badge. Empty while it is not shown.
		FText UnreadCountText;
		// The count's digits, capped at nine, for a badge that draws the overflow "+" apart from
		// them. Empty while the badge is not shown.
		FText UnreadDigitsText;
		// Whether the count is above what the badge writes out in full.
		bool bUnreadOverflows = false;
		// Whether the orange needs-attention badge is shown.
		bool bShowAttention = false;
	};

	/**
	 * Format the number of unread conversations for the count badge.
	 *
	 * @param UnreadCount A count of at least one.
	 * @return The count as digits up to nine, and "9+" above that so the badge keeps its size.
	 */
	FText FormatUnreadCount(int32 UnreadCount);

	/**
	 * Decide which badges the "Ask AI" button shows.
	 *
	 * Attention is the more urgent signal: it means the agent cannot continue until the user
	 * answers. Either badge is hidden at a count of zero or less.
	 *
	 * @param UnreadCount Number of conversations with a response the user has not seen.
	 * @param AttentionCount Number of conversations waiting on the user that are out of view.
	 * @param Style Whether attention hides the unread count or is shown with it.
	 * @return The badges to show, and the text of the unread count badge.
	 */
	FStatusBarBadgeState ResolveStatusBarBadgeState(
		int32 UnreadCount, int32 AttentionCount, EAttentionBadgeStyle Style);
}
