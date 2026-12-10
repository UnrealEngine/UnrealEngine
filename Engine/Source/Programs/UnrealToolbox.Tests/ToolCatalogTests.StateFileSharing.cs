// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Fact]
		public async Task CatalogStateSaveRetriesAReaderLeaseAndSurvivesRestart()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file sharing.");
			ToolId toolId = new ToolId("sharing-retry");
			await using (ToolCatalog catalog = CreateCatalog())
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Before", latest: MakeMarketplaceDeployment()));
				await SaveStateAsync(catalog);
				byte[] before = FileReference.ReadAllBytes(_configFile);
				ApplyAndFlush(catalog, MakeTool(toolId, "After", latest: MakeMarketplaceDeployment()));

				Task saveTask;
				using (FileStream reader = new FileStream(_configFile.FullName, FileMode.Open, FileAccess.Read, FileShare.Read))
				{
					saveTask = SaveStateAsync(catalog);
					await Task.Delay(TimeSpan.FromMilliseconds(150));
					Assert.Equal(before, FileReference.ReadAllBytes(_configFile));
				}

				await saveTask.WaitAsync(TimeSpan.FromSeconds(5));
				byte[] after = FileReference.ReadAllBytes(_configFile);
				Assert.NotEqual(before, after);
				Assert.Equal(after, FileReference.ReadAllBytes(ToolCatalog.GetStateBackupFile(_configFile)));
				Assert.True(ToolCatalog.HasValidStateBackup(_configFile));
				Assert.Equal(2, Directory.GetFiles(_tempRoot.FullName).Length);
			}

			await using ToolCatalog restarted = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(toolId, item.Id);
			Assert.Equal("After", item.Name);
		}
	}
}
