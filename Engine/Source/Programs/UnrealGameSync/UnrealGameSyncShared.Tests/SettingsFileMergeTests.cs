// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealGameSync.Lore;
using Xunit;
using JsonObject = System.Text.Json.Nodes.JsonObject;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// Settings files that two processes have open (the GUI with a workspace open, and the command line tool) keep both processes' changes
	/// </summary>
	public class SettingsFileMergeTests
	{
		static DirectoryReference CreateWorkspace()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-settings-merge-{Guid.NewGuid():N}"));
			DirectoryReference.CreateDirectory(root);
			UserWorkspaceSettings settings = new UserWorkspaceSettings { RootDir = root, ClientName = "TestClient", ProjectPath = "/A/A.uproject" };
			settings.Save(NullLogger.Instance);
			return root;
		}

		static (UserWorkspaceSettings Gui, UserWorkspaceSettings Cli) LoadTwice(DirectoryReference root)
		{
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? gui));
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? cli));
			return (gui!, cli!);
		}

		static UserWorkspaceSettings Load(DirectoryReference root)
		{
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? settings));
			return settings!;
		}

		[Fact]
		public void ASaveKeepsWhatAnotherProcessSavedMeanwhile()
		{
			(UserWorkspaceSettings gui, UserWorkspaceSettings cli) = LoadTwice(CreateWorkspace());

			// 'ugs backend lore' while the GUI has the workspace open, then a filter change in the GUI
			cli.Backend = WorkspaceBackend.Lore;
			cli.Lore = new LoreWorkspaceSettings { TakeoverChange = 123 };
			cli.Save(NullLogger.Instance);
			gui.Filter.View.Add("-/Foo/...");
			gui.Save(NullLogger.Instance);

			UserWorkspaceSettings saved = Load(gui.RootDir);
			Assert.Equal(WorkspaceBackend.Lore, saved.Backend);
			Assert.Equal(123, saved.Lore!.TakeoverChange);
			Assert.Equal(new[] { "-/Foo/..." }, saved.Filter.View);
			Assert.Equal(WorkspaceBackend.Lore, gui.Backend);
		}

		[Fact]
		public void AReloadPicksUpWhatAnotherProcessSaved()
		{
			(UserWorkspaceSettings gui, UserWorkspaceSettings cli) = LoadTwice(CreateWorkspace());
			Assert.False(gui.ReloadIfChanged());

			cli.Backend = WorkspaceBackend.Lore;
			cli.Save(NullLogger.Instance);
			Assert.True(gui.ReloadIfChanged());
			Assert.Equal(WorkspaceBackend.Lore, gui.Backend);
			Assert.False(gui.ReloadIfChanged());
		}

		[Fact]
		public void AReloadKeepsUnsavedChangesAndTheProjectTheSettingsAreFor()
		{
			(UserWorkspaceSettings gui, UserWorkspaceSettings cli) = LoadTwice(CreateWorkspace());

			gui.Filter.View.Add("-/Unsaved/...");
			cli.ProjectPath = "/B/B.uproject";
			cli.Backend = WorkspaceBackend.Lore;
			cli.Save(NullLogger.Instance);

			Assert.True(gui.ReloadIfChanged());
			Assert.Equal(WorkspaceBackend.Lore, gui.Backend);
			Assert.Equal("/A/A.uproject", gui.ProjectPath);
			Assert.Equal(new[] { "-/Unsaved/..." }, gui.Filter.View);

			gui.Save(NullLogger.Instance);
			UserWorkspaceSettings saved = Load(gui.RootDir);
			Assert.Equal(WorkspaceBackend.Lore, saved.Backend);
			Assert.Equal(new[] { "-/Unsaved/..." }, saved.Filter.View);
		}

		[Fact]
		public void FieldsThisBuildDoesntKnowAreKept()
		{
			DirectoryReference root = CreateWorkspace();
			FileReference file = UserWorkspaceSettings.GetConfigFile(root);
			JsonObject json = JsonNode.Parse(FileReference.ReadAllText(file))!.AsObject();
			json["FutureSetting"] = 42;
			FileReference.WriteAllText(file, json.ToJsonString());

			UserWorkspaceSettings settings = Load(root);
			settings.Filter.View.Add("-/Foo/...");
			settings.Save(NullLogger.Instance);
			Assert.Equal(42, (int)JsonNode.Parse(FileReference.ReadAllText(file))!["FutureSetting"]!);
		}

		[Fact]
		public void GlobalSettingsKeepBothProcessesChanges()
		{
			DirectoryReference dir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-settings-merge-{Guid.NewGuid():N}"));
			DirectoryReference.CreateDirectory(dir);
			FileReference file = FileReference.Combine(dir, "Global.json");
			GlobalSettingsFile.Create(file).Save(NullLogger.Instance);

			GlobalSettingsFile gui = GlobalSettingsFile.Create(file);
			GlobalSettingsFile cli = GlobalSettingsFile.Create(file);
			cli.Global.Filter.View.Add("-/Global/...");
			cli.Save(NullLogger.Instance);
			Assert.True(gui.ReloadIfChanged());
			Assert.Equal(new[] { "-/Global/..." }, gui.Global.Filter.View);

			cli.Global.AlwaysClobberFiles = true;
			cli.Save(NullLogger.Instance);
			gui.Global.AutoResolveConflicts = false;
			gui.Save(NullLogger.Instance);
			GlobalSettingsFile saved = GlobalSettingsFile.Create(file);
			Assert.True(saved.Global.AlwaysClobberFiles);
			Assert.False(saved.Global.AutoResolveConflicts);
			Assert.Equal(new[] { "-/Global/..." }, saved.Global.Filter.View);
		}

		[Fact]
		public void LoreMirrorsChangedInTheSettingsAreSaved()
		{
			DirectoryReference dir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-settings-merge-{Guid.NewGuid():N}"));
			DirectoryReference.CreateDirectory(dir);
			FileReference file = FileReference.Combine(dir, "Global.json");
			FileReference.WriteAllText(file, "{ \"EnableLoreMode\": true, \"LoreMirrors\": [ { \"Depot\": \"Depot\", \"Remote\": \"lore.example.com/Game\" } ] }");

			GlobalSettingsFile settings = GlobalSettingsFile.Create(file);
			Assert.Equal("lore.example.com/Game", Assert.Single(settings.Global.LoreMirrors).Remote);
			settings.Global.LoreMirrors.Clear();
			settings.Global.LoreMirrors.Add(new LoreMirrorSettings { Depot = "Depot", Remote = "lore.example.com/Changed" });
			settings.Global.LoreMirrors.Add(new LoreMirrorSettings { Depot = "Other", Remote = "lore.example.com/Other" });
			Assert.True(settings.Save(NullLogger.Instance));

			GlobalSettingsFile saved = GlobalSettingsFile.Create(file);
			Assert.Equal(new[] { "Depot=lore.example.com/Changed", "Other=lore.example.com/Other" }, saved.Global.LoreMirrors.Select(x => $"{x.Depot}={x.Remote}"));
		}

		[Fact]
		public void ProjectSettingsKeepBothProcessesChanges()
		{
			DirectoryReference dir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-settings-merge-{Guid.NewGuid():N}"));
			DirectoryReference.CreateDirectory(dir);
			FileReference file = FileReference.Combine(dir, "project_A.json");
			new UserProjectSettings(file).Save(NullLogger.Instance);

			Assert.True(UserProjectSettings.TryLoad(file, out UserProjectSettings? gui));
			Assert.True(UserProjectSettings.TryLoad(file, out UserProjectSettings? cli));
			cli!.Preset = "Artist";
			cli.Save(NullLogger.Instance);
			gui!.ArchivesDeactivated = true;
			gui.Save(NullLogger.Instance);

			Assert.True(UserProjectSettings.TryLoad(file, out UserProjectSettings? saved));
			Assert.Equal("Artist", saved!.Preset);
			Assert.True(saved.ArchivesDeactivated);
			Assert.Equal("Artist", gui.Preset);
		}
	}
}
