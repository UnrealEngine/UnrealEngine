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
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolMigrationCoordinatorTests : IDisposable
	{
		readonly string _directory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolMigrationCoordinatorTests), Guid.NewGuid().ToString("N"));
		readonly List<ToolMigrationCoordinator> _models = new List<ToolMigrationCoordinator>();
		IReadOnlyList<ToolMigrationEntry>? _mappings;
		IReadOnlySet<ToolId>? _installed;
		FileReference StateFile => new FileReference(Path.Combine(_directory, "ToolMigrationState.json"));

		static ToolMigrationEntry Entry(string suffix = "") => new ToolMigrationEntry
		{
			UgsToolId = new ToolId("ugs-tool" + suffix),
			TargetToolId = new ToolId("horde-tool" + suffix),
			TargetSourceKind = ToolSourceKind.Horde,
			DisplayName = "Migration test" + suffix,
		};

		static CurrentToolDeploymentInfo Current() => new CurrentToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")), "1.0", null, new ToolConfig());
		static ToolDeploymentInfo Latest() => new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0");
		static FakeItem Ugs(ToolMigrationEntry entry) => new FakeItem(entry.UgsToolId, ToolSourceKind.UnrealGameSync) { Current = Current() };
		static FakeItem Horde(ToolMigrationEntry entry) => new FakeItem(entry.TargetToolId, ToolSourceKind.Horde) { Latest = Latest() };

		ToolMigrationCoordinator Create(FakeCatalog catalog, params ToolMigrationEntry[] mappings)
		{
			_mappings = mappings;
			return CreateWithCurrentMappings(catalog);
		}

		ToolMigrationCoordinator CreateWithCurrentMappings(FakeCatalog catalog)
		{
			ToolMigrationCoordinator model = new ToolMigrationCoordinator(catalog, () => _mappings, () => _installed, StateFile, NullLogger<ToolMigrationCoordinator>.Instance);
			_models.Add(model);
			return model;
		}

		JsonElement[] PendingAttempts()
		{
			using JsonDocument json = JsonDocument.Parse(File.ReadAllText(StateFile.FullName));
			return json.RootElement.GetProperty("pending").EnumerateArray().Select(element => element.Clone()).ToArray();
		}

		int PendingCount() => PendingAttempts().Length;

		[Fact]
		public void ExistingTargetCopyDescribesInstalledStateWithoutClaimingMigrationHistory()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem horde = Horde(entry);
			horde.Current = Current();
			_installed = new HashSet<ToolId>();
			ToolMigrationCoordinator model = Create(new FakeCatalog(horde), entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;

			Assert.Equal(MigrationItemState.AlreadyMigrated, item.State);
			Assert.Equal("Horde version installed", item.StatusText);
			Assert.False(item.CanMigrate);
			Assert.Equal(0, horde.InstallCalls);
			Assert.False(File.Exists(StateFile.FullName));
		}

		[Theory]
		[InlineData(ToolSourceKind.GitHub, "Studio tools (studio/toolbox-marketplace)", "GitHub")]
		[InlineData(ToolSourceKind.External, "Studio registry", "Studio registry")]
		public void GenericTargetsUseTheDeclaredSourceAndKeepRecoveryAcrossRestart(ToolSourceKind kind, string detail, string label)
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("ugs-tool"), TargetToolId = new ToolId("replacement-tool"), TargetSourceKind = kind, TargetSourceDetail = detail };
			FakeItem ugs = Ugs(entry);
			FakeItem target = new FakeItem(entry.TargetToolId, kind) { Latest = Latest(), Source = new ToolSourceInfo(kind, detail) };
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator original = Create(new FakeCatalog(ugs, target), entry);
			MigrationItemViewModel item = original.GetItem(entry.UgsToolId)!;
			Assert.Equal(label, item.TargetSourceLabel);
			item.Migrate();
			ugs.FinishRemoval();
			Assert.Equal(1, target.InstallCalls);
			Assert.Equal($"Installing {label} version...", item.StatusText);
			target.Fail("Download failed");
			original.Dispose();

			_installed = new HashSet<ToolId>();
			ToolMigrationCoordinator restarted = Create(new FakeCatalog(target), entry);
			MigrationItemViewModel recovery = restarted.GetItem(entry.UgsToolId)!;
			Assert.True(recovery.CanMigrate);
			Assert.Equal(kind, recovery.Entry.TargetSourceKind);
			Assert.Equal(detail, recovery.Entry.TargetSourceDetail);
			recovery.Migrate();
			Assert.Equal(2, target.InstallCalls);
			Assert.Equal(1, ugs.UninstallCalls);
			target.FinishInstall();
			Assert.Equal(MigrationItemState.Completed, recovery.State);
			Assert.Equal(0, PendingCount());
		}

		[Theory]
		[InlineData(ToolSourceKind.GitHub)]
		[InlineData(ToolSourceKind.External)]
		public void SameKindWithDifferentSourceDetailCannotReceiveAMigration(ToolSourceKind kind)
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("ugs-tool"), TargetToolId = new ToolId("target-tool"), TargetSourceKind = kind, TargetSourceDetail = "Expected source" };
			FakeItem ugs = Ugs(entry);
			FakeItem wrongTarget = new FakeItem(entry.TargetToolId, kind) { Latest = Latest(), Source = new ToolSourceInfo(kind, "Other source") };
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(ugs, wrongTarget), entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			Assert.False(item.CanMigrate);
			item.Migrate();
			Assert.Equal(0, ugs.UninstallCalls);
			Assert.Equal(0, wrongTarget.InstallCalls);
			Assert.False(File.Exists(StateFile.FullName));
			Assert.False(model.IsHiddenReplacement(wrongTarget));
		}

		// Editing a tool definition mid-migration must not send the unfinished attempt somewhere else.
		[Theory]
		[InlineData(ToolSourceKind.GitHub)]
		[InlineData(ToolSourceKind.External)]
		public void ChangedMappingCannotRetargetAnUnfinishedAttempt(ToolSourceKind kind)
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("ugs-tool"), TargetToolId = new ToolId("target-tool"), TargetSourceKind = kind, TargetSourceDetail = "Original source" };
			FakeItem ugs = Ugs(entry);
			FakeItem target = new FakeItem(entry.TargetToolId, kind) { Latest = Latest(), Source = new ToolSourceInfo(kind, "Original source") };
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator original = Create(new FakeCatalog(ugs, target), entry);
			original.GetItem(entry.UgsToolId)!.Migrate();
			original.Dispose();
			ugs.FinishRemoval();
			_installed = new HashSet<ToolId>();
			string saved = File.ReadAllText(StateFile.FullName);

			ToolMigrationEntry changed = new ToolMigrationEntry { UgsToolId = entry.UgsToolId, TargetToolId = entry.TargetToolId, TargetSourceKind = kind, TargetSourceDetail = "Different source" };
			FakeItem changedTarget = new FakeItem(entry.TargetToolId, kind) { Latest = Latest(), Source = new ToolSourceInfo(kind, "Different source") };
			ToolMigrationCoordinator restarted = Create(new FakeCatalog(changedTarget), changed);
			MigrationItemViewModel recovery = restarted.GetItem(entry.UgsToolId)!;
			Assert.Equal("Original source", recovery.Entry.TargetSourceDetail);
			Assert.False(recovery.IsConfigured);
			Assert.False(recovery.CanMigrate);
			recovery.Migrate();
			Assert.Equal(0, changedTarget.InstallCalls);
			Assert.Equal(1, ugs.UninstallCalls);
			Assert.Equal(saved, File.ReadAllText(StateFile.FullName));
		}

		[Fact]
		public void DestinationSourceChangeDuringInstallCannotBecomeSuccessfulMigration()
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("ugs-tool"), TargetToolId = new ToolId("target-tool"), TargetSourceKind = ToolSourceKind.External, TargetSourceDetail = "Studio registry" };
			FakeItem ugs = Ugs(entry);
			FakeItem target = new FakeItem(entry.TargetToolId, ToolSourceKind.External) { Latest = Latest(), Source = new ToolSourceInfo(ToolSourceKind.External, "Studio registry") };
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(ugs, target), entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			item.Migrate();
			ugs.FinishRemoval();
			target.Source = new ToolSourceInfo(ToolSourceKind.External, "Other registry");
			target.FinishInstall();
			Assert.Equal(MigrationItemState.Failed, item.State);
			Assert.False(item.CanMigrate);
			Assert.Equal(1, PendingCount());
		}

		// A failed or omitted refresh is not proof that UGS removed a tool, and unknown state never hides a card.
		[Fact]
		public void UnknownUgsStateBlocksMigrationAndNeverHidesTheReplacement()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			ToolMigrationCoordinator model = Create(catalog, entry);
			Assert.False(model.GetItem(entry.UgsToolId)!.CanMigrate);
			Assert.False(model.IsHiddenReplacement(horde));

			_installed = new HashSet<ToolId> { entry.UgsToolId };
			catalog.SetItems(ugs, horde);
			Assert.True(model.GetItem(entry.UgsToolId)!.CanMigrate);
			Assert.True(model.IsHiddenReplacement(horde));
			Assert.False(model.IsHiddenReplacement(ugs));

			catalog.SetItems(horde);
			Assert.False(model.GetItem(entry.UgsToolId)!.CanMigrate);

			_installed = null;
			catalog.SetItems(ugs, horde);
			Assert.False(model.IsHiddenReplacement(horde));

			_installed = new HashSet<ToolId>();
			catalog.SetItems(horde);
			Assert.False(model.IsHiddenReplacement(horde));
		}

		[Fact]
		public void MappingsFollowUgsDefinitionsAndUnknownDiscoveryKeepsTheLastSet()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			_mappings = null;
			ToolMigrationCoordinator model = CreateWithCurrentMappings(catalog);
			Assert.Null(model.GetItem(entry.UgsToolId));
			Assert.False(model.IsHiddenReplacement(horde));

			_mappings = new[] { entry };
			catalog.SetItems(ugs, horde);
			Assert.True(model.GetItem(entry.UgsToolId)!.CanMigrate);
			Assert.True(model.IsHiddenReplacement(horde));

			_mappings = null;
			catalog.SetItems(ugs, horde);
			Assert.NotNull(model.GetItem(entry.UgsToolId));
			Assert.True(model.IsHiddenReplacement(horde));

			// Removing the definition's keys switches the tool off again.
			_mappings = Array.Empty<ToolMigrationEntry>();
			catalog.SetItems(ugs, horde);
			Assert.Null(model.GetItem(entry.UgsToolId));
			Assert.False(model.IsHiddenReplacement(horde));
		}

		[Fact]
		public void OverlappingMappingsDisableOnlyTheToolsInvolved()
		{
			ToolMigrationEntry first = Entry("-a");
			ToolMigrationEntry second = new ToolMigrationEntry { UgsToolId = new ToolId("ugs-tool-b"), TargetToolId = first.TargetToolId, TargetSourceKind = ToolSourceKind.Horde };
			ToolMigrationEntry independent = Entry("-c");
			_installed = new HashSet<ToolId> { first.UgsToolId, second.UgsToolId, independent.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(Ugs(first), Ugs(second), Ugs(independent), Horde(first), Horde(independent)), first, second, independent);

			Assert.Null(model.GetItem(first.UgsToolId));
			Assert.Null(model.GetItem(second.UgsToolId));
			Assert.True(model.GetItem(independent.UgsToolId)!.CanMigrate);
			Assert.False(model.HasError);
		}

		[Fact]
		public void RemovalInstallationAndFailedRetryRetainEntryUntilVerifiedComplete()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(catalog, entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;

			item.Migrate();
			Assert.Equal(1, ugs.UninstallCalls);
			Assert.Equal(1, PendingCount());
			ugs.FinishRemoval();
			Assert.Equal(1, horde.InstallCalls);
			_installed = new HashSet<ToolId>();
			catalog.SetItems(horde);
			Assert.False(model.IsHiddenReplacement(horde));

			horde.Fail("Download failed");
			Assert.True(item.CanMigrate);
			Assert.Equal("Retry", item.ActionText);
			item.Migrate();
			Assert.Equal(MigrationItemState.Installing, item.State);
			Assert.Equal(1, ugs.UninstallCalls);
			Assert.Equal(2, horde.InstallCalls);
			horde.FinishInstall();
			Assert.Equal(MigrationItemState.Completed, item.State);
			Assert.Equal(0, PendingCount());
		}

		[Fact]
		public void FailureSummariesKeepFullDetailsAndRetryChangesTheDiagnostic()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(ugs, horde), entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			const string RemovalFailure = "UGS reported an uninstall failure: Unable to create process (code 0x00000002). Repair its UGS installation before retrying.";
			const string InstallFailure = "Another process is using a required file or folder. Close the tool and apps using its files, then retry. Choose Show Log for details.";

			item.Migrate();
			ugs.Fail(RemovalFailure);
			Assert.Equal("Removal failed", item.StatusText);
			Assert.Equal(RemovalFailure, item.StatusDetail);
			Assert.Equal(0, horde.InstallCalls);
			item.Migrate();
			Assert.Equal("Removing UGS version...", item.StatusDetail);
			ugs.FinishRemoval();
			horde.Fail(InstallFailure);
			Assert.Equal("Install failed", item.StatusText);
			Assert.Equal(InstallFailure, item.StatusDetail);
			item.Migrate();
			Assert.Equal("Installing Horde version...", item.StatusDetail);
			Assert.Equal(2, ugs.UninstallCalls);
			Assert.Equal(2, horde.InstallCalls);
			horde.FinishInstall();
			Assert.Equal("Migrated", item.StatusDetail);
		}

		[Fact]
		public void VerifiedCompletionDoesNotReturnToCheckingWhileUgsSnapshotCatchesUp()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(catalog, entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			item.Migrate();
			ugs.FinishRemoval();
			horde.FinishInstall();

			// Unrelated catalog changes must not undo the stronger, verified removal result.
			catalog.SetItems(ugs, horde);
			Assert.Equal("Horde version installed", item.StatusText);
			Assert.False(item.IsBusy);
			Assert.False(item.CanMigrate);
			Assert.Equal(0, PendingCount());
			_installed = new HashSet<ToolId>();
			catalog.SetItems(horde);
			Assert.Equal("Horde version installed", item.StatusText);

			// A real later UGS installation is new work, not a completed migration.
			ugs.Current = Current();
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			catalog.SetItems(ugs, horde);
			Assert.Equal(MigrationItemState.Ready, item.State);
			Assert.True(item.CanMigrate);
		}

		[Fact]
		public void StaleSnapshotCannotHideRecoverySaveFailureAfterTargetInstallation()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			FakeCatalog catalog = new FakeCatalog(ugs, horde);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(catalog, entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			item.Migrate();
			ugs.FinishRemoval();
			File.Delete(StateFile.FullName);
			Directory.CreateDirectory(StateFile.FullName);
			horde.FinishInstall();
			catalog.SetItems(ugs, horde);

			Assert.Equal(MigrationItemState.Failed, item.State);
			Assert.Equal("Cannot finish", item.StatusText);
			Assert.Contains("recovery state could not be cleared", item.StatusDetail);
			Assert.True(item.CanMigrate);
		}

		[Fact]
		public void RestartPreservesRecoveryAndDoesNotAutomaticallyRunToolOperations()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator original = Create(new FakeCatalog(ugs, horde), entry);
			original.GetItem(entry.UgsToolId)!.Migrate();
			original.Dispose();
			ugs.FinishRemoval();
			Assert.Equal(0, horde.InstallCalls);

			_installed = new HashSet<ToolId>();
			ToolMigrationCoordinator restarted = Create(new FakeCatalog(horde), entry);
			MigrationItemViewModel recovery = restarted.GetItem(entry.UgsToolId)!;
			Assert.Equal(MigrationItemState.RecoveryRequired, recovery.State);
			Assert.Equal(0, horde.InstallCalls);
			recovery.Migrate();
			Assert.Equal(1, horde.InstallCalls);
			horde.FinishInstall();
			Assert.Equal(0, PendingCount());
		}

		// While UGS still has the tool, nothing was removed, so an attempt whose mapping changed or disappeared has nothing to recover and
		// must not strand the UGS card on "Mapping unavailable".
		[Fact]
		public void AttemptThatRemovedNothingIsDiscardedWhenItsMappingGoes()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator original = Create(new FakeCatalog(ugs, Horde(entry)), entry);
			original.GetItem(entry.UgsToolId)!.Migrate();
			original.Dispose();
			Assert.Equal(1, PendingCount());

			ToolMigrationCoordinator restarted = Create(new FakeCatalog(ugs, Horde(entry)));

			Assert.Null(restarted.GetItem(entry.UgsToolId));
			Assert.Equal(0, PendingCount());
		}

		[Fact]
		public void RemovedMappingKeepsRecoveryVisibleButBlocked()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator original = Create(new FakeCatalog(ugs, horde), entry);
			original.GetItem(entry.UgsToolId)!.Migrate();
			original.Dispose();
			ugs.FinishRemoval();
			_installed = new HashSet<ToolId>();

			ToolMigrationCoordinator restarted = Create(new FakeCatalog(horde));
			MigrationItemViewModel recovery = restarted.GetItem(entry.UgsToolId)!;
			Assert.False(recovery.IsConfigured);
			Assert.False(recovery.CanMigrate);
			Assert.Equal("Mapping unavailable", recovery.StatusText);
			recovery.Migrate();
			Assert.Equal(0, horde.InstallCalls);
			Assert.Equal(1, PendingCount());
		}

		[Fact]
		public void RestartRecognizesAlreadyCompletedTargetWithoutReinstalling()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator original = Create(new FakeCatalog(ugs, horde), entry);
			original.GetItem(entry.UgsToolId)!.Migrate();
			ugs.FinishRemoval();
			original.Dispose();
			horde.FinishInstall();
			_installed = new HashSet<ToolId>();
			ToolMigrationCoordinator restarted = Create(new FakeCatalog(horde), entry);
			Assert.Equal(1, horde.InstallCalls);
			Assert.Equal(0, PendingCount());
			Assert.Equal(MigrationItemState.Completed, restarted.GetItem(entry.UgsToolId)?.State);
		}

		[Fact]
		public void ExistingTargetInstallationIsPreservedAndRemovalFailureStopsTheHandoff()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem horde = Horde(entry);
			horde.Current = Current();
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(ugs, horde), entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			item.Migrate();
			ugs.Fail("Locked UGS tool");
			Assert.Equal(0, horde.InstallCalls);
			item.Migrate();
			Assert.Equal(MigrationItemState.Uninstalling, item.State);
			ugs.FinishRemoval();
			Assert.Equal(MigrationItemState.Completed, item.State);
			Assert.Equal(0, horde.InstallCalls);
		}

		// UGS removals share UGS state, so only one migration may run at a time.
		[Fact]
		public void OnlyOneMigrationRunsAtATime()
		{
			ToolMigrationEntry first = Entry("-a");
			ToolMigrationEntry second = Entry("-b");
			FakeItem firstUgs = Ugs(first);
			FakeItem firstHorde = Horde(first);
			FakeItem secondUgs = Ugs(second);
			FakeItem secondHorde = Horde(second);
			_installed = new HashSet<ToolId> { first.UgsToolId, second.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(firstUgs, firstHorde, secondUgs, secondHorde), first, second);
			model.GetItem(first.UgsToolId)!.Migrate();
			Assert.False(model.GetItem(second.UgsToolId)!.CanMigrate);
			model.GetItem(second.UgsToolId)!.Migrate();
			Assert.Equal(0, secondUgs.UninstallCalls);

			firstUgs.FinishRemoval();
			Assert.False(model.GetItem(second.UgsToolId)!.CanMigrate);
			firstHorde.FinishInstall();
			Assert.True(model.GetItem(second.UgsToolId)!.CanMigrate);
			model.GetItem(second.UgsToolId)!.Migrate();
			Assert.Equal(1, secondUgs.UninstallCalls);
		}

		[Fact]
		public void RecoverySaveFailurePreventsRemoval()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(ugs, Horde(entry)), entry);
			Directory.CreateDirectory(StateFile.FullName);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			item.Migrate();
			Assert.Equal(0, ugs.UninstallCalls);
			Assert.Equal(MigrationItemState.Failed, item.State);
			Assert.Contains("the UGS copy was not removed", item.StatusDetail);

			// The retry must really save the recovery record before removing anything, not trust a copy cached by the failed save
			Directory.Delete(StateFile.FullName);
			item.Migrate();
			Assert.Equal(1, ugs.UninstallCalls);
			Assert.Equal(1, PendingCount());
		}

		// A mapping that changes while its migration runs must not leave Retry pointing at the old target.
		[Fact]
		public void MappingChangedDuringMigrationDisablesRetry()
		{
			ToolMigrationEntry entry = Entry();
			ToolMigrationEntry changed = new ToolMigrationEntry { UgsToolId = entry.UgsToolId, TargetToolId = new ToolId("other-target"), TargetSourceKind = ToolSourceKind.Horde };
			FakeItem ugs = Ugs(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			FakeCatalog catalog = new FakeCatalog(ugs, Horde(entry), Horde(changed));
			ToolMigrationCoordinator model = Create(catalog, entry);
			MigrationItemViewModel item = model.GetItem(entry.UgsToolId)!;
			item.Migrate();
			Assert.True(item.IsBusy);

			_mappings = new[] { changed };
			catalog.SetItems(catalog.Items.ToArray());
			ugs.Fail("UGS reported an uninstall failure");

			Assert.Equal(MigrationItemState.Failed, item.State);
			Assert.False(item.CanMigrate);
		}

		[Fact]
		public void MalformedRecoveryStateFailsClosed()
		{
			Directory.CreateDirectory(_directory);
			File.WriteAllText(StateFile.FullName, "not json");
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(ugs, Horde(entry)), entry);
			Assert.True(model.HasError);
			Assert.False(model.GetItem(entry.UgsToolId)!.CanMigrate);
			model.GetItem(entry.UgsToolId)!.Migrate();
			Assert.Equal(0, ugs.UninstallCalls);
			Assert.Equal("not json", File.ReadAllText(StateFile.FullName));
		}

		[Fact]
		public void WrongMarketplaceOwnerCannotBecomeAMigrationTarget()
		{
			ToolMigrationEntry entry = Entry();
			FakeItem ugs = Ugs(entry);
			FakeItem impostor = new FakeItem(entry.TargetToolId, ToolSourceKind.GitHub) { Latest = Latest() };
			_installed = new HashSet<ToolId> { entry.UgsToolId };
			ToolMigrationCoordinator model = Create(new FakeCatalog(ugs, impostor), entry);
			Assert.False(model.GetItem(entry.UgsToolId)!.CanMigrate);
			model.GetItem(entry.UgsToolId)!.Migrate();
			Assert.Equal(0, ugs.UninstallCalls);
			Assert.False(model.IsHiddenReplacement(impostor));
		}

		public void Dispose()
		{
			foreach (ToolMigrationCoordinator model in _models)
			{
				model.Dispose();
			}
			if (Directory.Exists(_directory))
			{
				Directory.Delete(_directory, recursive: true);
			}
		}

		sealed class FakeCatalog(params IToolCatalogItem[] items) : IToolCatalog
		{
			public IReadOnlyList<IToolCatalogItem> Items { get; private set; } = items;
			public bool AutoUpdate { get; set; }
			public Task InitialRefreshCompletedTask => Task.CompletedTask;
			public event Action? OnItemsChanged;
			public void RequestUpdate() { }
			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken) => Task.FromResult(ToolCatalogRefreshResult.Success);
			public void SetPinned(ToolId id, bool pinned) { }
			public void SetItems(params IToolCatalogItem[] value) { Items = value; OnItemsChanged?.Invoke(); }
		}

		sealed class FakeItem(ToolId id, ToolSourceKind source) : IToolCatalogItem
		{
			public ToolId Id => id;
			public string Name => "Test tool";
			public string Description => String.Empty;
			public ToolSourceInfo? Source { get; set; } = new ToolSourceInfo(source, source.ToString());
			public CurrentToolDeploymentInfo? Current { get; set; }
			public ToolDeploymentInfo? Latest { get; set; }
			public bool IsInstallReady => true;
			public PendingToolDeploymentInfo? Pending { get; set; }
			public IReadOnlyList<string> DependencyNames => Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames => Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions => Array.Empty<ToolExtensionInfo>();
			public bool IsPinned => false;
			public int PinOrder => 0;
			public int InstallCalls { get; private set; }
			public int UninstallCalls { get; private set; }
			public event Action? OnItemChanged;
			public void Install() => InstallCalls++;
			public void Uninstall() => UninstallCalls++;
			public void Cancel() { }
			public void Run() { }
			public void OpenDirectory() { }
			public void FinishRemoval() { Current = null; Pending = null; OnItemChanged?.Invoke(); }
			public void FinishInstall() { Current = ToolMigrationCoordinatorTests.Current(); Pending = null; OnItemChanged?.Invoke(); }
			public void Fail(string message) { Pending = new PendingToolDeploymentInfo(true, message, null); OnItemChanged?.Invoke(); }
		}
	}
}
