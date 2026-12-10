// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		static readonly ToolDeploymentId s_ownershipDeployment = ToolDeploymentId.Parse("000000000000000000000941");

		string PrepareOwnershipRecovery(ToolId id, string manifest = "{}")
		{
			DirectoryReference deployment = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, id, s_ownershipDeployment);
			DirectoryReference.CreateDirectory(deployment);
			File.WriteAllText(Path.Combine(deployment.FullName, "Toolbox.json"), manifest);
			string toolDirectory = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, id).FullName;
			File.WriteAllText(Path.Combine(toolDirectory, "startup-blocker.txt"), "preserve until startup");
			WriteState(new PersistedToolState(id, s_ownershipDeployment, ManagedToolsRoot: _toolsDir.FullName, IsPinned: true, SourceDetail: "horde.example.com"));
			return toolDirectory;
		}

		[Fact]
		public async Task FolderOwnershipInspectionDoesNotWriteAndExplicitAdoptionRestoresUsableDeployment()
		{
			ToolId id = new ToolId("legacy-owned-folder");
			string folder = PrepareOwnershipRecovery(id, """{"runCommand":{"fileName":"tool.exe"}}""");
			string payload = Path.Combine(folder, s_ownershipDeployment.ToString(), "tool.exe");
			File.WriteAllText(payload, "unchanged application");
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			File.Delete(Path.Combine(folder, "startup-blocker.txt"));
			byte[] savedState = File.ReadAllBytes(_configFile.FullName);
			string marker = Path.Combine(folder, ManagedToolStorage.MarkerFileName);

			ToolFolderOwnershipResult inspection = await item.CheckFolderOwnershipAsync();
			Assert.Equal("adoptable", inspection.State);
			Assert.True(inspection.CanAdopt);
			Assert.False(File.Exists(marker));
			Assert.Equal(savedState, File.ReadAllBytes(_configFile.FullName));

			ToolFolderOwnershipResult repair = await item.CheckFolderOwnershipAsync(adopt: true);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal("adopted", repair.State);
			Assert.Equal(Encoding.UTF8.GetBytes(id.ToString()), File.ReadAllBytes(marker));
			Assert.Null(item.LifecycleError);
			Assert.True(item.IsPinned);
			Assert.True(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? current));
			Assert.Equal("tool.exe", current?.Config.RunCommand?.FileName);
			Assert.Equal("unchanged application", File.ReadAllText(payload));
			Assert.Equal(savedState, File.ReadAllBytes(_configFile.FullName));
		}

		[Theory]
		[InlineData("unknown_file")]
		[InlineData("guid_folder")]
		[InlineData("wrong_marker")]
		[InlineData("missing_current")]
		[InlineData("invalid_manifest")]
		public async Task FolderOwnershipRecoveryRejectsUnprovenLayoutsWithoutChangingFiles(string problem)
		{
			ToolId id = new ToolId("unsafe-owned-folder");
			string folder = PrepareOwnershipRecovery(id, problem == "invalid_manifest" ? "{invalid" : "{}");
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			if (problem != "unknown_file")
			{
				File.Delete(Path.Combine(folder, "startup-blocker.txt"));
			}
			string marker = Path.Combine(folder, ManagedToolStorage.MarkerFileName);
			if (problem == "guid_folder")
			{
				Directory.CreateDirectory(Path.Combine(folder, "963850a0-bf63-4e0e-b903-1c5954c7dcf8"));
			}
			if (problem == "wrong_marker")
			{
				File.WriteAllText(marker, "another-tool");
			}
			if (problem == "missing_current")
			{
				Directory.Delete(Path.Combine(folder, s_ownershipDeployment.ToString()), recursive: true);
			}
			byte[] state = File.ReadAllBytes(_configFile.FullName);
			ToolFolderOwnershipResult result = await item.CheckFolderOwnershipAsync(adopt: true);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			Assert.Equal("blocked", result.State);
			Assert.False(result.CanAdopt);
			if (problem == "wrong_marker")
			{
				Assert.Equal("another-tool", File.ReadAllText(marker));
			}
			else
			{
				Assert.False(File.Exists(marker));
			}
			Assert.Equal(state, File.ReadAllBytes(_configFile.FullName));
		}

		[Theory]
		[InlineData("p4vutils", "963850a0-bf63-4e0e-b903-1c5954c7dcf8", "35a3b7374e730f65e81848fc")]
		[InlineData("p4vutils", "963850a0-bf63-4e0e-b903-1c5954c7dcf8", "299d26e36b0b54d77b12cafc")]
		[InlineData("p4vutils", "963850a0-bf63-4e0e-b903-1c5954c7dcf8", "2747cb1496106cc3f7243b4a")]
		[InlineData("ushell", "922eed87-e732-464c-92dc-5a8f7ed955e2", "cca4cd633c1158ea9ff8266d")]
		public async Task FolderOwnershipRecoveryRecognizesMixedUgsRecordsWithoutClaimingTheirFolders(string toolId, string version, string deploymentId)
		{
			ToolId id = new ToolId(toolId);
			ToolDeploymentId current = ToolDeploymentId.Parse(deploymentId);
			DirectoryReference deployment = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, id, current);
			DirectoryReference.CreateDirectory(deployment);
			File.WriteAllText(Path.Combine(deployment.FullName, "Toolbox.json"), "{}");
			string folder = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, id).FullName;
			File.WriteAllText(_configFile.FullName, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[] { new { id = toolId, name = toolId, managedToolsRoot = _toolsDir.FullName, sourceKind = ToolSourceKind.Horde,
					sourceDetail = "horde.example.com", current = new { id = deploymentId, version } } },
			}));
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(File.Exists(Path.Combine(folder, ManagedToolStorage.MarkerFileName)));
			ToolFolderOwnershipResult inspection = await item.CheckFolderOwnershipAsync();
			ToolFolderOwnershipResult repair = await item.CheckFolderOwnershipAsync(adopt: true);
			Assert.Equal("legacy_ugs", inspection.State);
			Assert.Equal("legacy_ugs", repair.State);
			Assert.False(File.Exists(Path.Combine(folder, ManagedToolStorage.MarkerFileName)));
			Assert.True(File.Exists(Path.Combine(deployment.FullName, "Toolbox.json")));
		}

		[Fact]
		public async Task FolderOwnershipAdoptionRespectsLaunchLeasesAndCancellation()
		{
			ToolId id = new ToolId("leased-owned-folder");
			string folder = PrepareOwnershipRecovery(id);
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			File.Delete(Path.Combine(folder, "startup-blocker.txt"));
			using (IDisposable lease = ToolLaunchLease.AcquireRead(_configFile.Directory.FullName, id.ToString()))
			{
				ToolFolderOwnershipResult result = await item.CheckFolderOwnershipAsync(adopt: true);
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				Assert.Equal("busy", result.State);
				Assert.False(File.Exists(Path.Combine(folder, ManagedToolStorage.MarkerFileName)));
			}
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => item.CheckFolderOwnershipAsync(adopt: true, cancellation.Token));
			Assert.False(File.Exists(Path.Combine(folder, ManagedToolStorage.MarkerFileName)));
		}

		[Fact]
		public async Task FolderOwnershipAdoptionCanceledAfterMarkerWriteStillAppliesVerifiedState()
		{
			ToolId id = new ToolId("canceled-owned-folder");
			string folder = PrepareOwnershipRecovery(id);
			string marker = Path.Combine(folder, ManagedToolStorage.MarkerFileName);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			// The reload after the marker write is the first path probe that can see the marker.
			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(ManagedToolStorage.ProbeRoot, path =>
			{
				if (File.Exists(marker))
				{
					cancellation.Cancel();
				}
				return ManagedToolStorage.ProbePath(path);
			});
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			File.Delete(Path.Combine(folder, "startup-blocker.txt"));
			Assert.NotNull(item.LifecycleError);

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => item.CheckFolderOwnershipAsync(adopt: true, cancellation.Token));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.True(File.Exists(marker));
			Assert.Null(item.LifecycleError);
			Assert.True(item.TryGetOperationDeployment(out _));
		}

		[Fact]
		public async Task FolderOwnershipAdoptionRejectsLinkedChildren()
		{
			ToolId id = new ToolId("linked-owned-folder");
			string folder = PrepareOwnershipRecovery(id);
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			File.Delete(Path.Combine(folder, "startup-blocker.txt"));
			string outside = Path.Combine(_tempRoot.FullName, "outside-tool");
			Directory.CreateDirectory(outside);
			File.WriteAllText(Path.Combine(outside, "keep.txt"), "keep");
			string link = Path.Combine(folder, s_ownershipDeployment.ToString(), "outside");
			CreateDirectorySymbolicLinkOrSkip(link, outside);
			ToolFolderOwnershipResult result = await item.CheckFolderOwnershipAsync(adopt: true);
			Assert.Equal("blocked", result.State);
			Assert.False(File.Exists(Path.Combine(folder, ManagedToolStorage.MarkerFileName)));
			Assert.Equal("keep", File.ReadAllText(Path.Combine(outside, "keep.txt")));
		}

		[Fact]
		public async Task FolderOwnershipAdoptionRechecksFilesChangedAfterInspection()
		{
			ToolId id = new ToolId("changed-owned-folder");
			string folder = PrepareOwnershipRecovery(id);
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			File.Delete(Path.Combine(folder, "startup-blocker.txt"));
			Assert.True((await item.CheckFolderOwnershipAsync()).CanAdopt);
			string unexpected = Path.Combine(folder, "user-file.txt");
			File.WriteAllText(unexpected, "preserve");

			ToolFolderOwnershipResult result = await item.CheckFolderOwnershipAsync(adopt: true);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			Assert.Equal("blocked", result.State);
			Assert.False(File.Exists(Path.Combine(folder, ManagedToolStorage.MarkerFileName)));
			Assert.Equal("preserve", File.ReadAllText(unexpected));
		}

		[Fact]
		public async Task FolderOwnershipForgetMissingMixedRecordPreservesUnmarkedUgsContentDuringCleanup()
		{
			ToolId id = new ToolId("p4vutils");
			ToolDeploymentId missing = ToolDeploymentId.Parse("35a3b7374e730f65e81848fc");
			string unmarked = Path.Combine(_toolsDir.FullName, id.ToString(), "963850a0-bf63-4e0e-b903-1c5954c7dcf8");
			Directory.CreateDirectory(unmarked);
			File.WriteAllText(Path.Combine(unmarked, "keep.txt"), "UGS payload");
			string external = Path.Combine(_tempRoot.FullName, "UnrealGameSync", "Tools", "P4VUtils", "Current", "keep.txt");
			Directory.CreateDirectory(Path.GetDirectoryName(external)!);
			File.WriteAllText(external, "external UGS payload");
			File.WriteAllText(_configFile.FullName, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[] { new { id = id.ToString(), managedToolsRoot = _toolsDir.FullName, sourceKind = ToolSourceKind.Horde,
					sourceDetail = "horde.example.com", current = new { id = missing.ToString(), version = "963850a0-bf63-4e0e-b903-1c5954c7dcf8" } } },
			}));
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			ToolFolderOwnershipResult inspection = await item.CheckFolderOwnershipAsync();
			Assert.Equal("legacy_ugs", inspection.State);
			Assert.True(inspection.CanForgetMissingInstallation);
			Assert.True(item.CanForgetInstallation);
			await item.ForgetInstallationAsync(Assert.IsType<CurrentToolDeploymentInfo>(item.Current));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			catalog.CleanupOnce();
			Assert.Null(item.Current);
			Assert.Null(item.ManagedToolsRoot);
			Assert.Equal("UGS payload", File.ReadAllText(Path.Combine(unmarked, "keep.txt")));
			Assert.Equal("external UGS payload", File.ReadAllText(external));
			Assert.False(File.Exists(Path.Combine(Path.GetDirectoryName(unmarked)!, ManagedToolStorage.MarkerFileName)));
		}
	}
}
