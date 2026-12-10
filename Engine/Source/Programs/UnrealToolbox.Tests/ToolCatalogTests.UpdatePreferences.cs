// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData(false, null, false, false)]
		[InlineData(true, null, false, true)]
		[InlineData(false, false, false, false)]
		[InlineData(true, false, false, false)]
		[InlineData(false, true, false, true)]
		[InlineData(true, true, false, true)]
		[InlineData(false, true, true, false)]
		[InlineData(true, true, true, false)]
		public async Task UpdatePreferenceControlsOnlyAutomaticAdmission(bool global, bool? preference, bool manualInstall, bool automatic)
		{
			ToolId id = new ToolId("preference-matrix");
			ToolDeploymentId first = new ToolDeploymentId(BinaryId.Parse("000000000000000000000401"));
			DirectoryReference directory = CreateManagedStagingDirectory(id, first);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Fixture");
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(first, "1.0", directory, new ToolConfig { ManualInstall = manualInstall });
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000402", "2.0");
			await using ToolCatalog catalog = CreateManageCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Preference fixture", current: current, source: source));
			await catalog.SetAutoUpdateOverrideAsync(id, preference);
			catalog.AutoUpdate = global;
			ApplyAndFlush(catalog, MakeTool(id, "Preference fixture", latest: latest, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(preference, item.AutoUpdateOverride);
			if (automatic)
			{
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			}
			else
			{
				Assert.Null(GetDeploymentTaskOrNull(catalog, id));
				Assert.Equal(first, item.Current?.Id);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			}
			catalog.UpdateMainThread();
			Assert.Equal(latest.Id, item.Current?.Id);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task UpdatePreferenceWithoutARootSurvivesSourceAbsenceRestartAndRelisting(bool preference)
		{
			ToolId id = new ToolId("preference-only");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Retained fixture");
			MarketplaceTool tool = MakeTool(id, "Retained preference", latest: MakeMarketplaceDeployment(), source: source);
			await using (ToolCatalog catalog = CreateCatalog())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				await catalog.SetAutoUpdateOverrideAsync(id, preference);
				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { source });
				catalog.UpdateMainThread();
				Assert.Empty(((IToolCatalog)catalog).Items);
				await SaveStateAsync(catalog);
			}
			await using ToolCatalog restarted = CreateCatalog();
			restarted.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { source });
			restarted.UpdateMainThread();
			Assert.Empty(((IToolCatalog)restarted).Items);
			ApplyAndFlush(restarted, tool);
			IToolCatalogItem relisted = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(preference, relisted.AutoUpdateOverride);
			Assert.Null(relisted.ManagedToolsRoot);
			await restarted.SetAutoUpdateOverrideAsync(id, null);
			restarted.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { source });
			restarted.UpdateMainThread();
			await SaveStateAsync(restarted);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Empty(saved.RootElement.GetProperty("items").EnumerateArray());
		}

		[Fact]
		public async Task UpdatePreferenceCommitsOnlyItsFieldAndSerializesConcurrentSetters()
		{
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool hold = false;
			int heldWrites = 0;
			async Task WriteAsync(FileReference file, byte[] data, CancellationToken token)
			{
				if (hold && Interlocked.Increment(ref heldWrites) == 1)
				{
					entered.TrySetResult();
					await release.Task;
				}
				await FileTransaction.WriteAllBytesAsync(file, data, token);
			}
			ToolId id = new ToolId("staged-preference");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Fixture");
			await using ToolCatalog catalog = CreateCatalogWithStateWriter(WriteAsync);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Before", source: source));
			await SaveStateAsync(catalog);
			hold = true;
			Task first = catalog.SetAutoUpdateOverrideAsync(id, true);
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Null(Assert.Single(((IToolCatalog)catalog).Items).AutoUpdateOverride);
				catalog.SetPinned(id, true);
				ApplyAndFlush(catalog, MakeTool(id, "Refreshed", source: source));
				Task second = catalog.SetAutoUpdateOverrideAsync(id, false);
				release.TrySetResult();
				await Task.WhenAll(first, second).WaitAsync(TimeSpan.FromSeconds(10));
				await SaveStateAsync(catalog);
				IToolCatalogItem current = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Equal("Refreshed", current.Name);
				Assert.True(current.IsPinned);
				Assert.False(current.AutoUpdateOverride);
				using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement item = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal("Refreshed", item.GetProperty("name").GetString());
				Assert.True(item.GetProperty("isPinned").GetBoolean());
				Assert.False(item.GetProperty("autoUpdateOverride").GetBoolean());
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Fact]
		public async Task UpdatePreferenceAdmittedSaveRetainsItsTargetAndShutdownDrainsIt()
		{
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool hold = false;
			async Task WriteAsync(FileReference file, byte[] data, CancellationToken token)
			{
				if (hold)
				{
					entered.TrySetResult();
					await release.Task;
				}
				await FileTransaction.WriteAllBytesAsync(file, data, token);
			}
			ToolId id = new ToolId("retained-save");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Fixture");
			await using ToolCatalog catalog = CreateCatalogWithStateWriter(WriteAsync);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Preference fixture", source: source));
			await SaveStateAsync(catalog);
			hold = true;
			Task save = catalog.SetAutoUpdateOverrideAsync(id, false);
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { source });
				Task stop = catalog.StopAsync(CancellationToken.None);
				Assert.False(stop.IsCompleted);
				await Assert.ThrowsAsync<InvalidOperationException>(() => catalog.SetAutoUpdateOverrideAsync(id, true));
				release.TrySetResult();
				await Task.WhenAll(save, stop).WaitAsync(TimeSpan.FromSeconds(10));
				using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.False(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).GetProperty("autoUpdateOverride").GetBoolean());
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Theory]
		[InlineData("\"invalid\"")]
		[InlineData("{}")]
		[InlineData("[]")]
		[InlineData("123")]
		[InlineData("null")]
		public async Task UpdatePreferenceInvalidOptionalValueDoesNotInvalidatePrimaryOrBackup(string value)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			string json = "{\"autoUpdate\":false,\"items\":[{\"id\":\"optional-preference\",\"name\":\"Fixture\",\"description\":\"\",\"autoUpdateOverride\":" + value + "}]}";
			FileReference.WriteAllText(_configFile, json);
			FileReference.WriteAllText(ToolCatalog.GetStateBackupFile(_configFile), json);
			Assert.True(ToolCatalog.HasValidStateBackup(_configFile));
			await using ToolCatalog catalog = CreateCatalog();
			Assert.Null(Assert.Single(((IToolCatalog)catalog).Items).AutoUpdateOverride);
		}

		[Fact]
		public async Task UpdatePreferencePrimaryFailureKeepsConfirmedValueEvenWhenBackupIsNewer()
		{
			ToolId id = new ToolId("preference-write-failure");
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Fixture", source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			await catalog.SetAutoUpdateOverrideAsync(id, true);
			using (FileStream primaryLease = new FileStream(_configFile.FullName + ".incoming", FileMode.Create, FileAccess.Write, FileShare.None))
			{
				await Assert.ThrowsAnyAsync<IOException>(() => catalog.SetAutoUpdateOverrideAsync(id, false));
				Assert.True(Assert.Single(((IToolCatalog)catalog).Items).AutoUpdateOverride);
				using JsonDocument backup = JsonDocument.Parse(FileReference.ReadAllBytes(ToolCatalog.GetStateBackupFile(_configFile)));
				Assert.False(Assert.Single(backup.RootElement.GetProperty("items").EnumerateArray()).GetProperty("autoUpdateOverride").GetBoolean());
			}
			using JsonDocument primary = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.True(Assert.Single(primary.RootElement.GetProperty("items").EnumerateArray()).GetProperty("autoUpdateOverride").GetBoolean());
		}

		[Fact]
		public async Task UpdatePreferenceGlobalChangePublishesWithoutReplacingItems()
		{
			await using ToolCatalog catalog = CreateCatalog();
			ToolId id = new ToolId("global-preference-notification");
			ApplyAndFlush(catalog, MakeTool(id, "Fixture"));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int notifications = 0;
			catalog.OnItemsChanged += () => notifications++;
			catalog.AutoUpdate = !catalog.AutoUpdate;
			Assert.Equal(1, notifications);
			Assert.Same(item, Assert.Single(((IToolCatalog)catalog).Items));
		}
	}
}
