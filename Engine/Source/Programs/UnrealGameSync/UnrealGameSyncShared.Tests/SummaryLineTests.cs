// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.Perforce;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The summary's last line says what an update did in one line. Lines for synced files keep the form "N files synced (...)" that
/// earlier versions of UnrealGameSyncUi match, so they must never contain a closing parenthesis inside the brackets.
/// </summary>
public class SummaryLineTests
{
	// The pattern earlier versions of UnrealGameSyncUi's ugs.js use to find the line
	static readonly Regex s_olderUiPattern = new Regex(@"([\d,]+) files synced \(([^)]+)\)");

	const long Megabyte = 1024 * 1024;

	static SyncActionCounts Actions(int updated, int replaced, int deleted, long updatedSize = 1000)
	{
		SyncActionCounts actions = new SyncActionCounts();
		for (int idx = 0; idx < updated; idx++)
		{
			actions.Add(new SyncRecord { Action = SyncAction.Updated, FileSize = updatedSize });
		}
		for (int idx = 0; idx < replaced; idx++)
		{
			actions.Add(new SyncRecord { Action = SyncAction.Unknown });
		}
		for (int idx = 0; idx < deleted; idx++)
		{
			actions.Add(new SyncRecord { Action = SyncAction.Deleted });
		}
		return actions;
	}

	static WorkspaceUpdate.SummaryData Synced(int numFiles, long numBytes, SyncActionCounts actions)
	{
		return new WorkspaceUpdate.SummaryData { NumFilesSynced = numFiles, NumBytesSynced = numBytes, SyncActions = actions, SyncCompleted = true, ChangeNumber = 123 };
	}

	static void AssertOlderUiShows(string line)
	{
		Match match = s_olderUiPattern.Match(line);
		Assert.True(match.Success);
		Assert.Equal(line.Substring(0, line.LastIndexOf(") in ", StringComparison.Ordinal) + 1), match.Value);
	}

	[Fact]
	public void StreamSwitchSplitsDownloadedFromAlreadyPresent()
	{
		// 3 updated and 10 replaced files; the server sent 5, so 2 of the replaced files were downloaded and 8 were unchanged
		WorkspaceUpdate.SummaryData d = Synced(15, 500 * Megabyte, Actions(updated: 3, replaced: 10, deleted: 2));
		string? line = WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(299), 200 * Megabyte, 5);

		Assert.Equal($"15 files synced (5 downloaded, {StringUtils.FormatBytesString(200 * Megabyte)}; 8 unchanged; 2 deleted) in 4m 59s.", line);
		AssertOlderUiShows(line!);
	}

	[Fact]
	public void StreamSwitchWithoutServerStatsReportsReplacedFiles()
	{
		// Without server stats the replaced files can't be split, and their size on the server would overstate what was downloaded
		WorkspaceUpdate.SummaryData d = Synced(13, 500 * Megabyte, Actions(updated: 2, replaced: 10, deleted: 1));
		string? line = WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(60), 0, -1);

		Assert.Equal("13 files synced (2 added or updated, 10 replaced; 1 deleted) in 1m 00s.", line);
		AssertOlderUiShows(line!);
	}

	[Fact]
	public void NormalSyncReportsDownloadedFilesAndTheirSize()
	{
		WorkspaceUpdate.SummaryData d = Synced(5, 2048 * Megabyte, Actions(updated: 4, replaced: 0, deleted: 1));
		string? line = WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(42), 0, -1);

		Assert.Equal($"5 files synced (4 downloaded, {StringUtils.FormatBytesString(2048 * Megabyte)}; 1 deleted) in 42s.", line);
		AssertOlderUiShows(line!);
	}

	[Fact]
	public void LargeTransferReportsDataOverTheNetwork()
	{
		WorkspaceUpdate.SummaryData d = Synced(4, 4096 * Megabyte, Actions(updated: 4, replaced: 0, deleted: 0));
		string? line = WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(90), 1500 * Megabyte, 4);

		Assert.Equal($"4 files synced (4 downloaded, {StringUtils.FormatBytesString(1500 * Megabyte)}) in 1m 30s.", line);
	}

	[Fact]
	public void ReusedFilesAreCountedAndNamed()
	{
		WorkspaceUpdate.SummaryData d = Synced(4, 10 * Megabyte, Actions(updated: 4, replaced: 0, deleted: 0));
		d.NumFilesReused = 3;
		string? line = WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(10), 0, -1);

		Assert.Equal($"7 files synced (4 downloaded, {StringUtils.FormatBytesString(10 * Megabyte)}; 3 copied from other local branches) in 10s.", line);
		AssertOlderUiShows(line!);
	}

	[Fact]
	public void NoSyncRecordsFallsBackToTheSize()
	{
		WorkspaceUpdate.SummaryData d = Synced(2, 10 * Megabyte, new SyncActionCounts());
		string? line = WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(5), 0, -1);

		Assert.Equal($"2 files synced ({StringUtils.FormatBytesString(10 * Megabyte)}) in 5s.", line);
		AssertOlderUiShows(line!);
	}

	[Fact]
	public void NothingToSyncSaysSo()
	{
		WorkspaceUpdate.SummaryData d = Synced(0, 0, new SyncActionCounts());
		Assert.Equal("Already up to date at changelist 123.", WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(3), 0, -1));
	}

	[Fact]
	public void NothingToSyncButNewBinariesSaysSo()
	{
		WorkspaceUpdate.SummaryData d = Synced(0, 0, new SyncActionCounts());
		d.Binaries.Add(new WorkspaceUpdate.PrecompiledBinariesStats { Type = "Editor", DownloadedBytes = 5000 * Megabyte });
		Assert.Equal("No files to sync at changelist 123; precompiled binaries updated in 55s.", WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(55), 0, -1));
	}

	[Fact]
	public void UpdateWithoutASyncHasNoLine()
	{
		WorkspaceUpdate.SummaryData d = new WorkspaceUpdate.SummaryData();
		Assert.Null(WorkspaceUpdate.FormatSummaryLine(d, null, TimeSpan.FromSeconds(30), 0, -1));
	}

	[Fact]
	public void FailedUpdateSaysWhen()
	{
		WorkspaceUpdate.SummaryData d = Synced(15, 500 * Megabyte, Actions(updated: 3, replaced: 10, deleted: 2));
		Assert.Equal("Update failed after 3m 12s.", WorkspaceUpdate.FormatSummaryLine(d, TimeSpan.FromSeconds(192), TimeSpan.FromSeconds(30), 0, -1));
	}

	[Fact]
	public void FailedUpdateSaysWhy()
	{
		// Only the first line of the reason is used, and its own full stop isn't doubled. The line never takes the "files synced (" form.
		WorkspaceUpdate.SummaryData d = Synced(15, 500 * Megabyte, Actions(updated: 3, replaced: 10, deleted: 2));
		string? line = WorkspaceUpdate.FormatSummaryLine(d, TimeSpan.FromSeconds(22), TimeSpan.FromSeconds(30), 0, -1, "Failed to update /Engine/Build/Build.version.\nmore detail");

		Assert.Equal("Update failed after 22s: Failed to update /Engine/Build/Build.version.", line);
		Assert.DoesNotMatch(s_olderUiPattern, line!);
	}
}
