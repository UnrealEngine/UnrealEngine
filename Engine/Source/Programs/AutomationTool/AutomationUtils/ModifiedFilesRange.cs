// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;

#nullable enable

namespace AutomationTool;

/// <summary>
/// The changes whose files <see cref="ModifiedFiles"/> finds: one change, a range of changes, or (Lore only) the job's preflight or the revisions since a commit id.
/// </summary>
public abstract record ModifiedFilesRange
{
	/// <summary>Only the nested types derive from this.</summary>
	private ModifiedFilesRange()
	{
	}

	/// <summary>Whether only a Lore workspace can find the files of this range.</summary>
	public abstract bool IsLoreOnly { get; }

	/// <summary>The files of one change: a Perforce changelist, or in Lore mode a change number (a mirrored changelist or a revision number).</summary>
	public sealed record AtChange : ModifiedFilesRange
	{
		/// <summary>Creates the range.</summary>
		/// <param name="change">The change number, above zero.</param>
		public AtChange(int change)
		{
			ArgumentOutOfRangeException.ThrowIfNegativeOrZero(change);
			Change = change;
		}

		/// <summary>The change number.</summary>
		public int Change { get; }

		/// <inheritdoc/>
		public override bool IsLoreOnly => false;
	}

	/// <summary>The files of changes MinChange to MaxChange, as Perforce's @MinChange,MaxChange; without MaxChange, every change from MinChange on (in Lore mode, up to the synced change).</summary>
	public sealed record ChangeRange : ModifiedFilesRange
	{
		/// <summary>Creates the range.</summary>
		/// <param name="minChange">The first change number, above zero.</param>
		/// <param name="maxChange">The last change number, above zero, or null for no upper bound.</param>
		public ChangeRange(int minChange, int? maxChange = null)
		{
			ArgumentOutOfRangeException.ThrowIfNegativeOrZero(minChange);
			if (maxChange != null)
			{
				ArgumentOutOfRangeException.ThrowIfNegativeOrZero(maxChange.Value, nameof(maxChange));
			}
			MinChange = minChange;
			MaxChange = maxChange;
		}

		/// <summary>The first change number.</summary>
		public int MinChange { get; }

		/// <summary>The last change number, or null for no upper bound.</summary>
		public int? MaxChange { get; }

		/// <inheritdoc/>
		public override bool IsLoreOnly => false;
	}

	/// <summary>Lore only: the files of the job's preflight revision.</summary>
	public sealed record LorePreflight : ModifiedFilesRange
	{
		/// <inheritdoc/>
		public override bool IsLoreOnly => true;
	}

	/// <summary>
	/// Lore only: the files of commit id BaseRevision (a revision signature, which may be on another branch) and of each revision after it, up to change MaxChange
	/// or the synced change, as <see cref="ILoreFeatures.GetFilesChangedSince"/>.
	/// </summary>
	public sealed record SinceLoreCommit : ModifiedFilesRange
	{
		/// <summary>Creates the range.</summary>
		/// <param name="baseRevision">The commit id, such as Horde's last-pass commit.</param>
		/// <param name="maxChange">The last change number, above zero, or null for the synced change.</param>
		public SinceLoreCommit(string baseRevision, int? maxChange = null)
		{
			ArgumentException.ThrowIfNullOrEmpty(baseRevision);
			if (maxChange != null)
			{
				ArgumentOutOfRangeException.ThrowIfNegativeOrZero(maxChange.Value, nameof(maxChange));
			}
			BaseRevision = baseRevision;
			MaxChange = maxChange;
		}

		/// <summary>The commit id the range starts at.</summary>
		public string BaseRevision { get; }

		/// <summary>The last change number, or null for the synced change.</summary>
		public int? MaxChange { get; }

		/// <inheritdoc/>
		public override bool IsLoreOnly => true;
	}

	/// <summary>
	/// The range that the FindModifiedFiles task's Change, MinChange and MaxChange name in a Perforce workspace: Change if it is above zero, else MinChange..MaxChange.
	/// </summary>
	/// <param name="change">A changelist number; zero or less for none.</param>
	/// <param name="minChange">The first changelist number of a range; zero or less for none.</param>
	/// <param name="maxChange">The last changelist number of the range; zero or less for no upper bound.</param>
	/// <returns>The range.</returns>
	/// <exception cref="AutomationException">Neither Change nor MinChange is above zero.</exception>
	public static ModifiedFilesRange FromPerforceChanges(int change, int minChange, int maxChange)
	{
		if (change > 0)
		{
			return new AtChange(change);
		}
		if (minChange > 0)
		{
			return new ChangeRange(minChange, ToMaxChange(maxChange));
		}
		throw new AutomationException("Change or MinChange must be specified to FindModifiedFiles task");
	}

	/// <summary>
	/// The range that the FindModifiedFiles task's Change, MinChange and MaxChange name in a Lore workspace, checked in this order: Change above zero; Change not a number,
	/// which is the job's preflight commit id; MinChange above zero; MinChange not a number, which is a commit id.
	/// </summary>
	/// <param name="change">A change number, the preflight commit id, or empty.</param>
	/// <param name="minChange">The first change number of a range, a commit id, or empty.</param>
	/// <param name="maxChange">The last change number of the range; zero or less for the synced change.</param>
	/// <returns>The range.</returns>
	/// <exception cref="AutomationException">None of the above applies.</exception>
	public static ModifiedFilesRange ParseLore(string? change, string? minChange, int maxChange)
	{
		bool isChangeNumber = int.TryParse(change, NumberStyles.Integer, CultureInfo.InvariantCulture, out int changeNumber);
		bool isMinChangeNumber = int.TryParse(minChange, NumberStyles.Integer, CultureInfo.InvariantCulture, out int minChangeNumber);
		if (isChangeNumber && changeNumber > 0)
		{
			return new AtChange(changeNumber);
		}
		if (!isChangeNumber && !string.IsNullOrEmpty(change))
		{
			// Not a change number: the preflight commit id (a revision signature), which names the job's preflight
			return new LorePreflight();
		}
		if (isMinChangeNumber && minChangeNumber > 0)
		{
			return new ChangeRange(minChangeNumber, ToMaxChange(maxChange));
		}
		if (!isMinChangeNumber && !string.IsNullOrEmpty(minChange))
		{
			return new SinceLoreCommit(minChange, ToMaxChange(maxChange));
		}
		throw new AutomationException("Change or MinChange must be specified to FindModifiedFiles task");
	}

	/// <summary>The task's MaxChange as a range bound.</summary>
	/// <param name="maxChange">The last change number; zero or less for none.</param>
	/// <returns>The change number, or null for none.</returns>
	private static int? ToMaxChange(int maxChange) => (maxChange > 0) ? maxChange : null;
}
