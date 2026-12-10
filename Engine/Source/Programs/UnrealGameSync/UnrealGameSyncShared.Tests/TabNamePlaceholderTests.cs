// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// A custom tab name can contain {Stream}, {WorkspaceName}, {WorkspaceRoot} and {ProjectFile}, each optionally with a ":short" suffix
/// that keeps the last part of the path. Anything the expansion does not recognize must stay exactly as the user typed it.
/// </summary>
public class TabNamePlaceholderTests
{
	const string Stream = "//Project/Main";
	const string WorkspaceName = "user_MyGame";

	static readonly char s_sep = Path.DirectorySeparatorChar;
	static readonly string s_workspaceRoot = Path.Join($"{s_sep}Work", "MyGame");
	static readonly string s_projectFile = Path.Join(s_workspaceRoot, "MyGame", "MyGame.uproject");

	static string Expand(string customName, string? streamName = Stream, string? workspaceRoot = null)
	{
		return TabNamePlaceholders.Expand(customName, streamName, WorkspaceName, workspaceRoot ?? s_workspaceRoot, s_projectFile);
	}

	[Fact]
	public void StreamExpandsToFullPath()
	{
		Assert.Equal("//Project/Main", Expand("{Stream}"));
	}

	[Fact]
	public void StreamShortKeepsLastPart()
	{
		Assert.Equal("Main", Expand("{Stream:short}"));
	}

	[Fact]
	public void WorkspaceNameExpandsToClientName()
	{
		Assert.Equal(WorkspaceName, Expand("{WorkspaceName}"));
	}

	[Fact]
	public void WorkspaceNameShortIsUnchanged()
	{
		Assert.Equal(WorkspaceName, Expand("{WorkspaceName:short}"));
	}

	[Fact]
	public void WorkspaceRootExpandsToFullPath()
	{
		Assert.Equal(s_workspaceRoot, Expand("{WorkspaceRoot}"));
	}

	[Fact]
	public void WorkspaceRootShortKeepsFolderName()
	{
		Assert.Equal("MyGame", Expand("{WorkspaceRoot:short}"));
	}

	[Fact]
	public void WorkspaceRootShortIgnoresTrailingSeparator()
	{
		Assert.Equal("MyGame", Expand("{WorkspaceRoot:short}", workspaceRoot: s_workspaceRoot + s_sep));
	}

	[Fact]
	public void WorkspaceRootShortShowsWholeRootForDriveRoot()
	{
		string driveRoot = Path.GetPathRoot(Path.GetTempPath())!;
		Assert.Equal(driveRoot, Expand("{WorkspaceRoot:short}", workspaceRoot: driveRoot));
	}

	[Fact]
	public void ProjectFileExpandsToFullPath()
	{
		Assert.Equal(s_projectFile, Expand("{ProjectFile}"));
	}

	[Fact]
	public void ProjectFileShortKeepsFileName()
	{
		Assert.Equal("MyGame.uproject", Expand("{ProjectFile:short}"));
	}

	[Fact]
	public void NamesAndSuffixAreCaseInsensitive()
	{
		Assert.Equal("Main MyGame", Expand("{stream:SHORT} {WORKSPACEROOT:Short}"));
	}

	[Fact]
	public void LiteralTextAroundPlaceholdersIsKept()
	{
		Assert.Equal("[MyGame: Main] dev", Expand("[{WorkspaceRoot:short}: {Stream:short}] dev"));
	}

	[Fact]
	public void TextWithoutPlaceholdersIsUnchanged()
	{
		Assert.Equal("My Tab", Expand("My Tab"));
	}

	[Fact]
	public void UnknownPlaceholderStaysAsTyped()
	{
		Assert.Equal("{Branch} Main", Expand("{Branch} {Stream:short}"));
	}

	[Fact]
	public void UnknownSuffixStaysAsTyped()
	{
		Assert.Equal("{Stream:long} Main", Expand("{Stream:long} {Stream:short}"));
	}

	[Fact]
	public void BracesWithoutPlaceholderSyntaxStayAsTyped()
	{
		Assert.Equal("{} { Stream } {Stream:}", Expand("{} { Stream } {Stream:}"));
	}

	[Fact]
	public void StreamIsEmptyForWorkspaceWithoutStream()
	{
		Assert.Equal("MyGame: ", Expand("{WorkspaceRoot:short}: {Stream}", streamName: null));
		Assert.Equal("", Expand("{Stream:short}", streamName: null));
	}
}
