// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using EpicGames.Core;
using UnrealGameSync.P4X;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The client view UGS writes to p4x.clientview.txt from its sync paths and sync filter before syncing a p4x virtual workspace
/// </summary>
public sealed class P4XClientViewTests : IDisposable
{
	/// <summary>
	/// A folder of the test, deleted at its end
	/// </summary>
	readonly DirectoryReference _rootDir = new DirectoryReference(Path.Join(Path.GetTempPath(), $"UGSP4XClientViewTests_{Guid.NewGuid():N}"));

	/// <summary>
	/// Makes the folder of the test
	/// </summary>
	public P4XClientViewTests() => DirectoryReference.CreateDirectory(_rootDir);

	/// <inheritdoc/>
	public void Dispose()
	{
		try
		{
			DirectoryReference.Delete(_rootDir, true);
		}
		catch (IOException)
		{
		}
	}

	/// <summary>
	/// The lines of a client view after its header, without the comments and empty lines
	/// </summary>
	/// <param name="lines">The lines of the client view</param>
	/// <returns>Its rules</returns>
	static List<string> GetRules(List<string> lines)
	{
		Assert.Equal(P4XClientView.Header, lines[0]);
		return lines.FindAll(x => x.Length > 0 && !x.StartsWith('#'));
	}

	/// <summary>
	/// Syncing every file is "*", followed by the rules of the filter in their order, comments left out, and the files UGS writes
	/// </summary>
	[Fact]
	public void AllFilesKeepsFilterInOrder()
	{
		List<string> lines = P4XClientView.Build(["/..."], ["-/Sandbox/...", "; comment", "", "# Category: Docs", "-*.pdb", "/Sandbox/Keep/...", "*.uasset"], ["/Engine/Build/Build.version"]);
		Assert.Equal(["*", "-/Sandbox/...", "-*.pdb", "/Sandbox/Keep/...", "*.uasset", "-/Engine/Build/Build.version"], GetRules(lines));
	}

	/// <summary>
	/// With the sync paths of a project, an include that matches in any folder is kept to each sync path, as in UGS where it
	/// only takes back files inside them
	/// </summary>
	[Fact]
	public void ProjectSyncPathsScopeUnanchoredIncludes()
	{
		List<string> lines = P4XClientView.Build(["/*", "/Engine/...", "/Game/..."], ["-.../Content/...", "*.uasset", ".../Content/Keep/...", "/Other/..."], []);
		Assert.Equal(["/*", "/Engine/...", "/Game/...", "-.../Content/...", "/*.uasset", "/Engine/.../*.uasset", "/Game/.../*.uasset", "/Engine/.../Content/Keep/...", "/Game/.../Content/Keep/...", "/Other/..."], GetRules(lines));
	}

	/// <summary>
	/// The file is written when it's missing or different, and left alone when it already has the client view
	/// </summary>
	[Fact]
	public void UpdateWritesOnlyChanges()
	{
		FileReference file = FileReference.Combine(_rootDir, P4XClientView.FileName);
		List<string> lines = P4XClientView.Build(["/..."], ["-/Sandbox/..."], []);

		Assert.Equal(P4XClientViewUpdate.Created, P4XClientView.Update(_rootDir, lines));
		Assert.Equal(P4XClientView.GetText(lines), FileReference.ReadAllText(file));
		Assert.Equal(P4XClientView.CustomMarker, lines[^1]);

		DateTime timestamp = new DateTime(2020, 1, 1, 0, 0, 0, DateTimeKind.Utc);
		File.SetLastWriteTimeUtc(file.FullName, timestamp);
		Assert.Equal(P4XClientViewUpdate.Unchanged, P4XClientView.Update(_rootDir, lines));
		Assert.Equal(timestamp, File.GetLastWriteTimeUtc(file.FullName));

		List<string> changed = P4XClientView.Build(["/..."], ["-/Sandbox/...", "-/Samples/..."], []);
		Assert.Equal(P4XClientViewUpdate.Changed, P4XClientView.Update(_rootDir, changed));
		Assert.Equal(P4XClientView.GetText(changed), FileReference.ReadAllText(file));
		Assert.Equal([file.FullName], Directory.GetFiles(_rootDir.FullName));
	}

	/// <summary>
	/// The lines someone added below the marker of a file UGS wrote stay there, after the sync filter, when UGS writes it again
	/// </summary>
	[Fact]
	public void UpdateKeepsOwnLines()
	{
		FileReference file = FileReference.Combine(_rootDir, P4XClientView.FileName);
		P4XClientView.Update(_rootDir, P4XClientView.Build(["/..."], ["-/Sandbox/..."], []));
		const string OwnLines = "# Mine\r\n/Sandbox/Mine/...\r\n-*.pdb\r\n";
		FileReference.WriteAllText(file, FileReference.ReadAllText(file) + OwnLines);

		Assert.Equal(P4XClientViewUpdate.Unchanged, P4XClientView.Update(_rootDir, P4XClientView.Build(["/..."], ["-/Sandbox/..."], [])));

		List<string> changed = P4XClientView.Build(["/..."], ["-/Sandbox/...", "-/Samples/..."], []);
		Assert.Equal(P4XClientViewUpdate.Changed, P4XClientView.Update(_rootDir, changed));
		Assert.Equal(P4XClientView.GetText(changed) + OwnLines, FileReference.ReadAllText(file));
		Assert.Equal(OwnLines, P4XClientView.GetCustomText(FileReference.ReadAllText(file)));
	}

	/// <summary>
	/// A file UGS didn't write is a client view of its own: UGS leaves it as it is
	/// </summary>
	[Fact]
	public void UpdateLeavesOwnClientView()
	{
		FileReference file = FileReference.Combine(_rootDir, P4XClientView.FileName);
		const string Own = "# My client view\r\n*\r\n-/Sandbox/...\r\n";
		FileReference.WriteAllText(file, Own);

		Assert.Equal(P4XClientViewUpdate.Custom, P4XClientView.Update(_rootDir, P4XClientView.Build(["/..."], ["-*.uasset"], [])));
		Assert.Equal(Own, FileReference.ReadAllText(file));
	}

	/// <summary>
	/// Without the marker, a file has no lines of someone's own
	/// </summary>
	[Fact]
	public void NoMarkerNoOwnLines() => Assert.Equal(String.Empty, P4XClientView.GetCustomText($"{P4XClientView.Header}\r\n*\r\n"));
}
