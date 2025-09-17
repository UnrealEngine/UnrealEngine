// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Linq;
using System.Text.Json.Serialization;

namespace EpicGames.Horde.Issues
{
	/// <summary>
	/// A set of grouping rules for an <see cref="IssueEventGroup"/>.
	/// </summary>
	public interface IIssueGroupingRules
	{
		/// <summary>
		/// Checks if a fingerprint matches another fingerprint
		/// </summary>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="other">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		public bool IsMatch(IIssueFingerprint fingerprint, IIssueFingerprint other);

		/// <summary>
		/// Checks if a fingerprint matches another fingerprint for creating a new span
		/// </summary>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="other">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		public bool IsMatchForNewSpan(IIssueFingerprint fingerprint, IIssueFingerprint other);
	}

	/// <summary>
	/// The default issue grouping rules <see cref="IIssueGroupingRules"/>
	/// </summary>
	public class DefaultIssueGroupingRules : IIssueGroupingRules
	{
		private static readonly DefaultIssueGroupingRules s_instance = new DefaultIssueGroupingRules();

		private DefaultIssueGroupingRules() { }

		/// <summary>
		/// Singleton instance
		/// </summary>
		public static IIssueGroupingRules Instance => s_instance;

		/// <summary>
		/// Default matching is done via CustomizableIssueGroupingRules default's constructor
		/// </summary>
		private static readonly CustomizableIssueGroupingRules s_impl = new CustomizableIssueGroupingRules();

		/// <inheritdoc/>
		public bool IsMatch(IIssueFingerprint fingerprint, IIssueFingerprint other)
		{
			return s_impl.IsMatch(fingerprint, other);
		}

		/// <inheritdoc/>
		public bool IsMatchForNewSpan(IIssueFingerprint fingerprint, IIssueFingerprint other)
		{
			return s_impl.IsMatchForNewSpan(fingerprint, other);
		}
	}

	/// <summary>
	/// Customizable issue grouping rules <see cref="IIssueGroupingRules"/>
	/// </summary>
	public class CustomizableIssueGroupingRules : IIssueGroupingRules
	{
		/// <summary>
		/// Based on which rule set should the issue fingerprints be matched
		/// </summary>
		public enum FingerprintMatchingRule
		{
			/// <summary>
			/// Match using all fingerprint information available.
			/// </summary>
			FullFingerprint = 0,
			/// <summary>
			/// Match issues based on the issue type in the fingerprint but also consider the rejected keys.
			/// </summary>
			TypeAndRejectKeys = 6,
			/// <summary>
			/// Match issues only based on the issue type in the fingerprint.
			/// </summary>
			TypeOnly = 8,
			/// <summary>
			/// Never match this issue with any other issues. Be careful using this, as a large quantity of issues could be created and not matched with other related issues.
			/// </summary>
			NeverMatch = 10
		};

		/// <summary>
		/// Based on which fingerprinting rule set should the issue fingerprints be matched by default?
		/// </summary>
		public FingerprintMatchingRule DefaultRule { get; set; } = FingerprintMatchingRule.FullFingerprint;

		/// <summary>
		/// Based on which fingerprinting rule set should the issue fingerprints be matched across spans?
		/// </summary>
		public FingerprintMatchingRule SpanRule { get; set; } = FingerprintMatchingRule.TypeAndRejectKeys;


		/// <inheritdoc/>
		public bool IsMatch(IIssueFingerprint fingerprint, IIssueFingerprint otherFingerprint)
		{
			return IsRuleBasedMatch(DefaultRule, fingerprint, otherFingerprint);
		}


		/// <inheritdoc/>
		public bool IsMatchForNewSpan(IIssueFingerprint fingerprint, IIssueFingerprint otherFingerprint)
		{
			return IsRuleBasedMatch(SpanRule, fingerprint, otherFingerprint);
		}

		/// <summary>
		/// Checks if a fingerprint matches another fingerprint based on a specific rule
		/// </summary>
		/// <param name="rule">The ruleset to use for matching fingerprints</param>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="otherFingerprint">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		private static bool IsRuleBasedMatch(FingerprintMatchingRule rule, IIssueFingerprint fingerprint, IIssueFingerprint otherFingerprint)
		{
			switch (rule)
			{
				case FingerprintMatchingRule.TypeOnly:
					return IsTypeOnlyMatch(fingerprint, otherFingerprint);

				case FingerprintMatchingRule.TypeAndRejectKeys:
					return IsTypeAndRejectKeysMatch(fingerprint, otherFingerprint);

				case FingerprintMatchingRule.FullFingerprint:
					return IsFullFingerprintMatch(fingerprint, otherFingerprint);

				case FingerprintMatchingRule.NeverMatch:
					return false;

				default:
					return true;
			}
		}

		/// <summary>
		/// Check to match a fingerprint to another fingerprint using only their types
		/// </summary>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="otherFingerprint">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		private static bool IsTypeOnlyMatch(IIssueFingerprint fingerprint, IIssueFingerprint otherFingerprint)
		{
			return fingerprint.GroupingRules.Equals(otherFingerprint.GroupingRules)
				&& fingerprint.Type.Equals(otherFingerprint.Type, StringComparison.Ordinal);
		}

		/// <summary>
		/// Check to match a fingerprint to another fingerprint using their types and reject keys
		/// </summary>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="otherFingerprint">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		private static bool IsTypeAndRejectKeysMatch(IIssueFingerprint fingerprint, IIssueFingerprint otherFingerprint)
		{
			return fingerprint.GroupingRules.Equals(otherFingerprint.GroupingRules)
				&& fingerprint.Type.Equals(otherFingerprint.Type, StringComparison.Ordinal)
				&& (fingerprint.RejectKeys == null || !fingerprint.RejectKeys.Any(x => otherFingerprint.Keys.Contains(x)));
		}

		/// <summary>
		/// Full check to match a fingerprint to another fingerprint
		/// </summary>
		/// <param name="fingerprint">The first fingerprint to compare</param>
		/// <param name="otherFingerprint">The other fingerprint to compare to</param>
		/// <returns>True is the fingerprints match</returns>
		private static bool IsFullFingerprintMatch(IIssueFingerprint fingerprint, IIssueFingerprint otherFingerprint)
		{
			return fingerprint.GroupingRules.Equals(otherFingerprint.GroupingRules)
				&& fingerprint.Type.Equals(otherFingerprint.Type, StringComparison.Ordinal)
				&& fingerprint.SummaryTemplate.Equals(otherFingerprint.SummaryTemplate, StringComparison.Ordinal)
				&& (fingerprint.Keys.Count != 0 || otherFingerprint.Keys.Count == 0)
				&& (fingerprint.Keys.Count == 0 || fingerprint.Keys.Any(x => otherFingerprint.Keys.Contains(x)))
				&& (fingerprint.RejectKeys == null || !fingerprint.RejectKeys.Any(x => otherFingerprint.Keys.Contains(x)));
		}
	}
}
