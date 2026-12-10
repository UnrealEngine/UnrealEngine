// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class MigrationItemViewModelTests
	{
		sealed class FakeCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; init; }
			public string Name { get; init; } = String.Empty;
			public string Description { get; init; } = String.Empty;
			public ToolDeploymentInfo? Latest { get; set; }
			public bool IsInstallReady { get; set; } = true;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public PendingToolDeploymentInfo? Pending { get; set; }
			public ToolSourceInfo? Source { get; init; }
			public IReadOnlyList<string> DependencyNames { get; init; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; init; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; init; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned { get; init; }
			public int PinOrder { get; init; }

			public int UninstallCalls { get; private set; }

			public event Action? OnItemChanged;

			public void Cancel() { }
			public void Install() { }
			public void Uninstall() => UninstallCalls++;
			public void Run() { }
			public void OpenDirectory() { }

			public void RaiseChanged() => OnItemChanged?.Invoke();
		}

		static ToolDeploymentId MakeDeploymentId(string value)
			=> new ToolDeploymentId(BinaryId.Parse(value));

		static CurrentToolDeploymentInfo MakeCurrent(ToolDeploymentId id)
			=> new CurrentToolDeploymentInfo(id, "1.0", new DirectoryReference(Path.GetTempPath()), new ToolConfig());

		[Fact]
		public void InstalledDependentsPreventSavingOrStartingMigration()
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("ugs-tool"), TargetToolId = new ToolId("horde-tool"), TargetSourceKind = ToolSourceKind.Horde };
			FakeCatalogItem ugs = new FakeCatalogItem
			{
				Current = MakeCurrent(MakeDeploymentId("000000000000000000000001")),
				RequiredByNames = new[] { "Dependent tool" },
			};
			FakeCatalogItem horde = new FakeCatalogItem
			{
				Id = entry.TargetToolId,
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
				Latest = new ToolDeploymentInfo(MakeDeploymentId("000000000000000000000002"), "2.0"),
			};
			int saves = 0;
			using MigrationItemViewModel model = new MigrationItemViewModel(entry, ugs, horde, savePending: _ => { saves++; return null; });

			model.Migrate();

			Assert.False(model.CanMigrate);
			Assert.Equal(0, saves);
			Assert.Equal(0, ugs.UninstallCalls);

			// Without the dependent, the same tool can migrate, so the dependent is what blocked it
			FakeCatalogItem independentUgs = new FakeCatalogItem { Current = MakeCurrent(MakeDeploymentId("000000000000000000000001")) };
			using MigrationItemViewModel independent = new MigrationItemViewModel(entry, independentUgs, horde, savePending: _ => null);
			Assert.True(independent.CanMigrate);
		}

		// Recovery only finishes once discovery confirms the UGS copy is gone, never because the UGS item is not known yet.
		[Fact]
		public void MissingUgsItemIsUnknownRatherThanRemoved()
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("ugs-tool"), TargetToolId = new ToolId("horde-tool"), TargetSourceKind = ToolSourceKind.Horde };
			FakeCatalogItem horde = new FakeCatalogItem
			{
				Id = entry.TargetToolId,
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
				Current = MakeCurrent(MakeDeploymentId("000000000000000000000002")),
			};
			int saves = 0;

			using MigrationItemViewModel model = new MigrationItemViewModel(entry, null, horde, needsRecovery: true, savePending: _ => { saves++; return null; });

			Assert.Equal(MigrationItemState.CheckingSource, model.State);
			Assert.Equal(0, saves);
		}

		[Fact]
		public void CachedHordeTargetDoesNotUninstallUgsUntilInstallReady()
		{
			ToolId ugsToolId = new ToolId("ugs-tool");
			ToolId hordeToolId = new ToolId("horde-tool");
			FakeCatalogItem ugsItem = new FakeCatalogItem
			{
				Id = ugsToolId,
				Current = MakeCurrent(MakeDeploymentId("000000000000000000000001")),
			};
			FakeCatalogItem hordeItem = new FakeCatalogItem
			{
				Id = hordeToolId,
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde"),
				Latest = new ToolDeploymentInfo(MakeDeploymentId("000000000000000000000002"), "2.0"),
				IsInstallReady = false,
			};
			ToolMigrationEntry entry = new ToolMigrationEntry
			{
				UgsToolId = ugsToolId,
				TargetToolId = hordeToolId,
				TargetSourceKind = ToolSourceKind.Horde,
				DisplayName = "Test Tool",
			};

			using MigrationItemViewModel viewModel = new MigrationItemViewModel(entry, ugsItem, hordeItem);

			Assert.Equal(MigrationItemState.MissingTarget, viewModel.State);
			Assert.False(viewModel.CanMigrate);
			viewModel.Migrate();
			Assert.Equal(0, ugsItem.UninstallCalls);

			hordeItem.IsInstallReady = true;
			hordeItem.RaiseChanged();

			Assert.Equal(MigrationItemState.Ready, viewModel.State);
			Assert.True(viewModel.CanMigrate);
			viewModel.Migrate();
			Assert.Equal(1, ugsItem.UninstallCalls);
		}
	}
}
