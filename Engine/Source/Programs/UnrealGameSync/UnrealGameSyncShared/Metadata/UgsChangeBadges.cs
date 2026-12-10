// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Horde.Ugs;

namespace UnrealGameSync.Metadata
{
	/// <summary>
	/// One CI badge on a change, as shown in the UGS build list. The server's badge name may carry a label
	/// after a colon (eg. "Editor:Win64"); <see cref="Name"/> and <see cref="Label"/> split it the way the
	/// WinForms client's BadgeData does.
	/// </summary>
	public readonly record struct UgsBadge(string FullName, UgsBadgeState State, Uri? Url, bool Verified = false)
	{
		int SeparatorIndex => FullName.IndexOf(':', StringComparison.Ordinal);

		/// <summary>
		/// Badge name without the label, used for grouping and for matching config settings such as RequiredBadges.
		/// </summary>
		public string Name => SeparatorIndex < 0 ? FullName : FullName.Substring(0, SeparatorIndex);

		/// <summary>
		/// Text drawn on the badge. Falls back to the full name when there is no label.
		/// </summary>
		public string Label => SeparatorIndex < 0 ? FullName : FullName.Substring(SeparatorIndex + 1);

		/// <summary>
		/// Whether the badge counts as passing. Warnings pass, matching the WinForms client.
		/// </summary>
		public bool IsPassing => State is UgsBadgeState.Success or UgsBadgeState.Warning;

		/// <summary>
		/// Whether the badge is still waiting on a result.
		/// </summary>
		public bool IsPending => State == UgsBadgeState.Starting;
	}

	/// <summary>
	/// Overall verdict for a change, matching the WinForms client's ReviewVerdict.
	/// </summary>
	public enum UgsReviewVerdict
	{
		Unknown,
		Good,
		Bad,
		Mixed,
	}

	/// <summary>
	/// Everything the metadata service reported for one change, with the stream-wide and per-project items
	/// already merged. Built by <see cref="UgsMetadataUtils.MergeByChange"/>.
	/// </summary>
	public sealed class UgsChangeBadges
	{
		public int Change { get; }
		public IReadOnlyList<UgsBadge> Badges { get; }
		public IReadOnlyList<GetUgsUserResponse> Users { get; }

		/// <summary>
		/// Verdict for the whole change as the metadata service reports it, the same one the UGS build list shows.
		/// It is computed once from every badge and vote on the change and is kept by <see cref="WithBadges"/>, so
		/// filtering the badges for display or re-reading their states from Horde does not move it.
		/// </summary>
		public UgsReviewVerdict Verdict { get; }

		public UgsChangeBadges(int change, IReadOnlyList<UgsBadge> badges, IReadOnlyList<GetUgsUserResponse> users)
			: this(change, badges, users, UgsMetadataUtils.GetVerdict(users, badges))
		{
		}

		UgsChangeBadges(int change, IReadOnlyList<UgsBadge> badges, IReadOnlyList<GetUgsUserResponse> users, UgsReviewVerdict verdict)
		{
			Change = change;
			Badges = badges;
			Users = users;
			Verdict = verdict;
		}

		/// <summary>
		/// Returns a copy with a different badge list (after filtering or verification). The verdict is unchanged.
		/// </summary>
		public UgsChangeBadges WithBadges(IReadOnlyList<UgsBadge> badges)
		{
			return new UgsChangeBadges(Change, badges, Users, Verdict);
		}
	}
}
