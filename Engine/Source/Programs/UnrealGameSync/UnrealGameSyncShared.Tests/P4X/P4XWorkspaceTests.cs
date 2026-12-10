// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using UnrealGameSync.P4X;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The virtual drive manifest of the p4x service and its list of virtual workspaces, which decide whether UGS syncs a
/// workspace with p4x instead of p4 sync
/// </summary>
public class P4XWorkspaceTests
{
	/// <summary>
	/// A manifest of protocol 1 as the p4x service writes it
	/// </summary>
	const string Manifest = """
		{
		  "protocol": 1,
		  "provider": "p4x",
		  "pid": 12345,
		  "started": 134087654321000000,
		  "pipe": "p4x.index",
		  "levels": 3,
		  "mounts": [
		    { "id": "perforce:1666/user_desktop_Main-5", "root": "V:\\", "name": "Main-5", "state": "ready" },
		    { "id": "perforce:1666/user_desktop_Main-6", "root": "D:\\P4\\Main-6\\", "state": "mounting" }
		  ]
		}
		""";

	/// <summary>
	/// The mounts of a manifest are read with their state, and with the process of the service
	/// </summary>
	[Fact]
	public void ParsesMounts()
	{
		IReadOnlyList<P4XMount> mounts = P4XWorkspace.ParseManifest(Manifest, (pid, started) => pid == 12345 && started == 134087654321000000);
		Assert.Equal(2, mounts.Count);

		Assert.Equal("perforce:1666/user_desktop_Main-5", mounts[0].Id);
		Assert.Equal("user_desktop_Main-5", mounts[0].ClientName);
		Assert.Equal(new DirectoryReference("V:\\"), mounts[0].Root);
		Assert.Equal("Main-5", mounts[0].Name);
		Assert.True(mounts[0].Ready);
		Assert.Equal(12345, mounts[0].ProcessId);

		Assert.Null(mounts[1].Name);
		Assert.False(mounts[1].Ready);
	}

	/// <summary>
	/// A manifest left by a service that crashed names a process that is gone: it has no mounts
	/// </summary>
	[Fact]
	public void IgnoresManifestOfGoneService() => Assert.Empty(P4XWorkspace.ParseManifest(Manifest, (pid, started) => false));

	/// <summary>
	/// A manifest of a protocol UGS doesn't know is ignored
	/// </summary>
	[Fact]
	public void IgnoresOtherProtocol() => Assert.Empty(P4XWorkspace.ParseManifest(Manifest.Replace("\"protocol\": 1", "\"protocol\": 2", StringComparison.Ordinal), (pid, started) => true));

	/// <summary>
	/// Mounts without an id or a root are skipped
	/// </summary>
	[Fact]
	public void SkipsIncompleteMounts()
	{
		const string Text = """{ "protocol": 1, "pid": 1, "started": 2, "mounts": [ { "root": "V:\\" }, { "id": "x/y" }, { "id": "p/c", "root": "W:\\", "state": "ready" } ] }""";
		IReadOnlyList<P4XMount> mounts = P4XWorkspace.ParseManifest(Text, (pid, started) => true);
		Assert.Single(mounts);
		Assert.Equal("p/c", mounts[0].Id);
	}

	/// <summary>
	/// A workspace is in the mount whose root is its root or one of its parents, wherever the mount is
	/// </summary>
	[Fact]
	public void FindsMountOfWorkspace()
	{
		Assert.SkipUnless(OperatingSystem.IsWindows(), "The p4x service and its drive letter paths are Windows only");
		IReadOnlyList<P4XMount> mounts = P4XWorkspace.ParseManifest(Manifest, (pid, started) => true);
		Assert.Equal("perforce:1666/user_desktop_Main-5", P4XWorkspace.FindMount(mounts, new DirectoryReference("V:\\"))?.Id);
		Assert.Equal("perforce:1666/user_desktop_Main-5", P4XWorkspace.FindMount(mounts, new DirectoryReference("V:\\Stream"))?.Id);
		Assert.Equal("perforce:1666/user_desktop_Main-6", P4XWorkspace.FindMount(mounts, new DirectoryReference("d:\\p4\\main-6"))?.Id);
		Assert.Null(P4XWorkspace.FindMount(mounts, new DirectoryReference("D:\\P4\\Main-60")));
		Assert.Null(P4XWorkspace.FindMount(mounts, new DirectoryReference("D:\\P4")));
	}

	/// <summary>
	/// clones.txt of the store lists the virtual workspaces by client, first field of each line, with the folder of the mount
	/// in the fifth: a workspace is listed when both its client and its folder match
	/// </summary>
	[Fact]
	public void FindsWorkspaceInClones()
	{
		Assert.SkipUnless(OperatingSystem.IsWindows(), "The p4x service and its drive letter paths are Windows only");
		const string Clones = "user_desktop_Main-5\tperforce:1666\tuser\t//Fortnite/Main\tV:\t61000000\tabcdef\t/...\x1f\n"
			+ "user_desktop_Main-6\tperforce:1666\tuser\t//Fortnite/Main\tD:\\P4\\Main-6\t61000001\tabcdef\t/...\x1f\tE:\\Writes\n";
		Assert.True(P4XWorkspace.IsWorkspaceListed(Clones, "user_desktop_Main-5", new DirectoryReference("V:\\")));
		Assert.True(P4XWorkspace.IsWorkspaceListed(Clones, "user_desktop_Main-5", new DirectoryReference("V:\\Engine")));
		Assert.True(P4XWorkspace.IsWorkspaceListed(Clones, "USER_DESKTOP_MAIN-6", new DirectoryReference("d:\\p4\\main-6")));
		Assert.False(P4XWorkspace.IsWorkspaceListed(Clones, "user_desktop_Main-6", new DirectoryReference("D:\\P4\\Main-60")));
		Assert.False(P4XWorkspace.IsWorkspaceListed(Clones, "user_desktop_Main-5", new DirectoryReference("D:\\P4\\Main-6")));
		Assert.False(P4XWorkspace.IsWorkspaceListed(Clones, "user_desktop_Main", new DirectoryReference("V:\\")));
		Assert.False(P4XWorkspace.IsWorkspaceListed(Clones, "perforce:1666", new DirectoryReference("V:\\")));
		Assert.False(P4XWorkspace.IsWorkspaceListed(String.Empty, "user_desktop_Main-5", new DirectoryReference("V:\\")));

		// Any client, for a folder whose client isn't known
		Assert.True(P4XWorkspace.IsWorkspaceListed(Clones, null, new DirectoryReference("D:\\P4\\Main-6")));
		Assert.False(P4XWorkspace.IsWorkspaceListed(Clones, null, new DirectoryReference("D:\\P4\\Main-60")));
	}
}
