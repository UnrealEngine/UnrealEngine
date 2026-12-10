// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealGameSync.P4X;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// How a p4x sync finds which workspace p4x syncs, so that it can stop p4x when that's another one
/// </summary>
public class P4XSyncTests
{
	/// <summary>
	/// p4x names the client of an ordinary workspace before it syncs it
	/// </summary>
	[Fact]
	public void ParsesSyncingLine()
	{
		Assert.Equal("Fortnite-honk-new2", P4XSync.ParseClient("Syncing Fortnite-honk-new2@61356154..."));
		Assert.Equal("a@b", P4XSync.ParseClient("Syncing a@b@1..."));
	}

	/// <summary>
	/// The p4x service names the client of a virtual workspace before it moves it
	/// </summary>
	[Fact]
	public void ParsesServiceMessages()
	{
		Assert.Equal("Fortnite-honk-new2", P4XSync.ParseClient("The client view of Fortnite-honk-new2 changed"));
		Assert.Equal("Fortnite-honk-new2", P4XSync.ParseClient("Checking the files changed in Fortnite-honk-new2..."));
		Assert.Equal("Fortnite-honk-new2", P4XSync.ParseClient("Checking the files changed in Fortnite-honk-new2... 12%"));
	}

	/// <summary>
	/// Other text names no client
	/// </summary>
	[Fact]
	public void IgnoresOtherText()
	{
		Assert.Null(P4XSync.ParseClient("Syncing Fortnite-honk-new2@61356154"));
		Assert.Null(P4XSync.ParseClient("Syncing Fortnite-honk-new2@..."));
		Assert.Null(P4XSync.ParseClient("Syncing @1..."));
		Assert.Null(P4XSync.ParseClient("  Syncing a@1..."));
		Assert.Null(P4XSync.ParseClient("Synced 469 / 469"));
		Assert.Null(P4XSync.ParseClient("The client view of  changed"));
		Assert.Null(P4XSync.ParseClient("Checking the files changed in ..."));
		Assert.Null(P4XSync.ParseClient("Preparing the tree of 61358705..."));
	}
}
