// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;

namespace EpicGames.Horde.Issues
{
	/// <summary>
	/// Fingerprint for an issue
	/// </summary>
	public interface IIssueFingerprint
	{
		/// <summary>
		/// The type of issue, which defines the handler to use for it
		/// </summary>
		public string Type { get; }

		/// <summary>
		/// Template string for the issue summary
		/// </summary>
		public string SummaryTemplate { get; }

		/// <summary>
		/// List of keys which identify this issue.
		/// </summary>
		public IReadOnlySet<IssueKey> Keys { get; }

		/// <summary>
		/// Set of keys which should trigger a negative match
		/// </summary>
		public IReadOnlySet<IssueKey>? RejectKeys { get; }

		/// <summary>
		/// Collection of additional metadata added by the handler
		/// </summary>
		public IReadOnlySet<IssueMetadata>? Metadata { get; }

		/// <summary>
		/// Filter for changes that should be included in this issue
		/// </summary>
		public string ChangeFilter { get; }

		/// <summary>
		/// Issue grouping rules
		/// </summary>
		public IIssueGroupingRules GroupingRules { get; }
	}

	/// <summary>
	/// Extension methods for <see cref="IIssueFingerprint"/>
	/// </summary>
	public static class IssueFingerprintExtensions
	{
		/// <summary>
		/// Checks if a fingerprint matches another fingerprint
		/// </summary>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="other">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		public static bool IsMatch(this IIssueFingerprint fingerprint, IIssueFingerprint other)
		{
			if (fingerprint.GroupingRules != null)
			{
				return fingerprint.GroupingRules.IsMatch(fingerprint, other);
			}
			return DefaultIssueGroupingRules.Instance.IsMatch(fingerprint, other);
		}

		/// <summary>
		/// Checks if a fingerprint matches another fingerprint for creating a new span
		/// </summary>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="other">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		public static bool IsMatchForNewSpan(this IIssueFingerprint fingerprint, IIssueFingerprint other)
		{
			if(fingerprint.GroupingRules != null)
			{
				return fingerprint.GroupingRules.IsMatchForNewSpan(fingerprint, other);
			}
			return DefaultIssueGroupingRules.Instance.IsMatchForNewSpan(fingerprint, other);
		}
	}
}
