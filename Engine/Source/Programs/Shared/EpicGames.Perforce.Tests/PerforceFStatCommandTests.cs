// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using static EpicGames.Perforce.Tests.PerforceTestRecords;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// Tests for the fstat wrappers and the helpers built on them.
/// </summary>
[TestClass]
public class PerforceFStatCommandTests
{
	[TestMethod]
	public async Task GetFilesInDepotReturnsFilesWithALiveHeadRevisionAsync()
	{
		FileReference edited = FileReference.Combine(s_workspaceRoot, "Edited.po");
		FileReference missing = FileReference.Combine(s_workspaceRoot, "Missing.po");
		FileReference deleted = FileReference.Combine(s_workspaceRoot, "Deleted.po");
		FileReference moved = FileReference.Combine(s_workspaceRoot, "Moved.po");
		FileReference added = FileReference.Combine(s_workspaceRoot, "Added.po");

		// One response per file, in order, as p4 gives them. The edited file comes back spelled differently, and the added one has no head revision yet.
		byte[] response =
		[
			.. Record("code", "stat", "clientFile", edited.FullName.ToUpperInvariant(), "headRev", "3", "headAction", "edit"),
			.. ErrorRecord(PerforceSeverityCode.Warning, PerforceGenericCode.Empty, $"{missing.FullName} - no such file(s).\n"),
			.. Record("code", "stat", "clientFile", deleted.FullName, "headRev", "4", "headAction", "delete"),
			.. Record("code", "stat", "clientFile", moved.FullName, "headRev", "2", "headAction", "move/delete"),
			.. Record("code", "stat", "clientFile", added.FullName),
		];
		using TestPerforceConnection connection = new(response);

		HashSet<FileReference> filesInDepot = await connection.GetFilesInDepotAsync([edited, missing, deleted, moved, added]);

		Assert.AreEqual("fstat", connection.LastCommand);
		Assert.IsTrue(connection.Arguments.SequenceEqual(["-T", "clientFile,headRev,headAction"]));
		Assert.IsNotNull(connection.FileArguments);
		Assert.IsTrue(connection.FileArguments.SequenceEqual([edited.FullName, missing.FullName, deleted.FullName, moved.FullName, added.FullName]));
		Assert.AreEqual(1, filesInDepot.Count);
		Assert.AreSame(edited, filesInDepot.Single());
	}

	[TestMethod]
	public async Task GetFilesInDepotDoesNotRunP4ForNoFilesAsync()
	{
		using TestPerforceConnection connection = new([]);

		HashSet<FileReference> filesInDepot = await connection.GetFilesInDepotAsync([]);

		Assert.AreEqual(0, filesInDepot.Count);
		Assert.AreEqual(String.Empty, connection.LastCommand);
	}

	[TestMethod]
	public async Task GetFilesInDepotThrowsForOtherErrorsAsync()
	{
		FileReference outside = FileReference.Combine(s_workspaceRoot, "Outside.po");
		using TestPerforceConnection connection = new(ErrorRecord(PerforceSeverityCode.Failed, PerforceGenericCode.Context, $"Path '{outside.FullName}' is not under client's root '{s_workspaceRoot.FullName}'.\n"));

		await Assert.ThrowsExactlyAsync<PerforceException>(() => connection.GetFilesInDepotAsync([outside]));
	}

	private static readonly DirectoryReference s_workspaceRoot = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), "Workspace");
}
