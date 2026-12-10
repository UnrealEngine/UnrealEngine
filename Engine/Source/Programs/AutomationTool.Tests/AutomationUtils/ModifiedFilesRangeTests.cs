// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class ModifiedFilesRangeTests
{
	[TestMethod]
	public void RangesRejectChangesOfZeroOrLess()
	{
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => new ModifiedFilesRange.AtChange(0));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => new ModifiedFilesRange.ChangeRange(-1));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => new ModifiedFilesRange.ChangeRange(10, 0));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => new ModifiedFilesRange.SinceLoreCommit("abc123", 0));
		Assert.ThrowsExactly<ArgumentException>(() => new ModifiedFilesRange.SinceLoreCommit(""));
	}

	[TestMethod]
	public void OnlyPreflightAndCommitRangesAreLoreOnly()
	{
		Assert.IsFalse(new ModifiedFilesRange.AtChange(1).IsLoreOnly);
		Assert.IsFalse(new ModifiedFilesRange.ChangeRange(1).IsLoreOnly);
		Assert.IsTrue(new ModifiedFilesRange.LorePreflight().IsLoreOnly);
		Assert.IsTrue(new ModifiedFilesRange.SinceLoreCommit("abc123").IsLoreOnly);
	}

	[TestMethod]
	public void FromPerforceChangesPrefersChangeOverMinChange() => Assert.AreEqual(new ModifiedFilesRange.AtChange(5), ModifiedFilesRange.FromPerforceChanges(5, 3, 9));

	[TestMethod]
	public void FromPerforceChangesReadsARange()
	{
		Assert.AreEqual(new ModifiedFilesRange.ChangeRange(3, 9), ModifiedFilesRange.FromPerforceChanges(0, 3, 9));
		Assert.AreEqual(new ModifiedFilesRange.ChangeRange(3), ModifiedFilesRange.FromPerforceChanges(0, 3, 0));
		Assert.AreEqual(new ModifiedFilesRange.ChangeRange(3), ModifiedFilesRange.FromPerforceChanges(-1, 3, -1));
	}

	[TestMethod]
	public void FromPerforceChangesRejectsMissingChanges()
	{
		Assert.ThrowsExactly<AutomationException>(() => ModifiedFilesRange.FromPerforceChanges(0, 0, 0));
		Assert.ThrowsExactly<AutomationException>(() => ModifiedFilesRange.FromPerforceChanges(-1, 0, 9));
	}

	[TestMethod]
	public void ParseLoreReadsAChangeNumber() => Assert.AreEqual(new ModifiedFilesRange.AtChange(5), ModifiedFilesRange.ParseLore("5", "abc123", 9));

	[TestMethod]
	public void ParseLoreReadsACommitIdChangeAsThePreflight() => Assert.AreEqual(new ModifiedFilesRange.LorePreflight(), ModifiedFilesRange.ParseLore("abc123", "3", 9));

	[TestMethod]
	public void ParseLoreReadsARangeWhenChangeIsZeroOrEmpty()
	{
		Assert.AreEqual(new ModifiedFilesRange.ChangeRange(3, 9), ModifiedFilesRange.ParseLore("0", "3", 9));
		Assert.AreEqual(new ModifiedFilesRange.ChangeRange(3), ModifiedFilesRange.ParseLore("", "3", 0));
	}

	[TestMethod]
	public void ParseLoreReadsACommitIdMinChange()
	{
		Assert.AreEqual(new ModifiedFilesRange.SinceLoreCommit("abc123", 9), ModifiedFilesRange.ParseLore("", "abc123", 9));
		Assert.AreEqual(new ModifiedFilesRange.SinceLoreCommit("abc123"), ModifiedFilesRange.ParseLore(null, "abc123", 0));
	}

	[TestMethod]
	public void ParseLoreRejectsMissingChanges()
	{
		Assert.ThrowsExactly<AutomationException>(() => ModifiedFilesRange.ParseLore("", "", 0));
		Assert.ThrowsExactly<AutomationException>(() => ModifiedFilesRange.ParseLore("0", "-1", 9));
	}
}
