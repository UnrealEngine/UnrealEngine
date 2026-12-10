// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData(1)]
		[InlineData(5709)]
		public void CatalogRecoveryDetectsZeroFilledStateBeforeCleanup(int length)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			byte[] damaged = new byte[length];
			FileReference.WriteAllBytes(_configFile, damaged);
			string staging = Path.Combine(_toolsDir.FullName, "example", ".000000000000000000000101.staging-0123456789abcdef0123456789abcdef");
			Directory.CreateDirectory(staging);
			File.WriteAllText(Path.Combine(staging, "payload.txt"), "keep");

			ZeroFilledCatalogException exception = Assert.Throws<ZeroFilledCatalogException>(() => CreateCatalog());

			Assert.Equal(_configFile, exception.File);
			Assert.Equal(damaged, FileReference.ReadAllBytes(_configFile));
			Assert.Equal("keep", File.ReadAllText(Path.Combine(staging, "payload.txt")));
			Assert.False(ToolCatalog.HasValidStateBackup(_configFile));
		}

		[Theory]
		[InlineData("")]
		[InlineData("\0{\0")]
		public void CatalogRecoveryDoesNotResetOtherMalformedState(string contents)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, contents);
			Assert.Throws<InvalidDataException>(() => CreateCatalog());
			Assert.Equal(contents, FileReference.ReadAllText(_configFile));
			Assert.False(DirectoryReference.Exists(_toolsDir));
		}

		[Fact]
		public async Task CatalogRecoveryBackupIsHiddenAndReplacedOnEachSave()
		{
			await using ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("backup-test");
			ApplyAndFlush(catalog, MakeTool(toolId, "Before", latest: MakeMarketplaceDeployment()));
			await SaveStateAsync(catalog);
			byte[] before = FileReference.ReadAllBytes(_configFile);
			ApplyAndFlush(catalog, MakeTool(toolId, "After", latest: MakeMarketplaceDeployment()));
			await SaveStateAsync(catalog);

			FileReference backup = ToolCatalog.GetStateBackupFile(_configFile);
			byte[] after = FileReference.ReadAllBytes(_configFile);
			Assert.NotEqual(before, after);
			Assert.Equal(after, FileReference.ReadAllBytes(backup));
			Assert.True(ToolCatalog.HasValidStateBackup(_configFile));
			Assert.Equal(2, Directory.GetFiles(_tempRoot.FullName).Length);
			if (OperatingSystem.IsWindows())
			{
				Assert.True(File.GetAttributes(backup.FullName).HasFlag(FileAttributes.Hidden));
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task CatalogRecoveryWriteFailureKeepsAUsableSnapshot(bool failBackup)
		{
			byte[] before = Encoding.UTF8.GetBytes("{\"autoUpdate\":false,\"items\":[]}");
			byte[] after = Encoding.UTF8.GetBytes("{\"autoUpdate\":true,\"items\":[]}");
			await ToolCatalog.WriteStateFileAsync(_configFile, before, NullLogger.Instance, CancellationToken.None);
			FileReference backup = ToolCatalog.GetStateBackupFile(_configFile);
			string blockedPath = (failBackup ? backup.FullName : _configFile.FullName) + ".incoming";
			using (FileStream blocked = new FileStream(blockedPath, FileMode.Create, FileAccess.Write, FileShare.None))
			{
				if (failBackup)
				{
					await ToolCatalog.WriteStateFileAsync(_configFile, after, NullLogger.Instance, CancellationToken.None);
				}
				else
				{
					await Assert.ThrowsAnyAsync<IOException>(() => ToolCatalog.WriteStateFileAsync(_configFile, after, NullLogger.Instance, CancellationToken.None));
				}
				Assert.Equal(failBackup ? after : before, FileReference.ReadAllBytes(_configFile));
				Assert.Equal(failBackup ? before : after, FileReference.ReadAllBytes(backup));
				Assert.True(ToolCatalog.HasValidStateBackup(_configFile));
			}
			await ToolCatalog.WriteStateFileAsync(_configFile, after, NullLogger.Instance, CancellationToken.None);
			Assert.Equal(after, FileReference.ReadAllBytes(_configFile));
			Assert.Equal(2, Directory.GetFiles(_tempRoot.FullName).Length);
		}

		[Fact]
		public async Task CatalogRecoveryKeepsUnreadableBackupAvailableForRetry()
		{
			byte[] saved = Encoding.UTF8.GetBytes("{\"autoUpdate\":true,\"items\":[]}");
			await ToolCatalog.WriteStateFileAsync(_configFile, saved, NullLogger.Instance, CancellationToken.None);
			byte[] damaged = new byte[5709];
			FileReference.WriteAllBytes(_configFile, damaged);
			FileReference backup = ToolCatalog.GetStateBackupFile(_configFile);
			using (FileStream blocked = new FileStream(backup.FullName, FileMode.Open, FileAccess.Read, FileShare.None))
			{
				Assert.ThrowsAny<IOException>(() => ToolCatalog.HasValidStateBackup(_configFile));
				Assert.Equal(damaged, FileReference.ReadAllBytes(_configFile));
				Assert.Empty(Directory.GetDirectories(_tempRoot.FullName));
			}
			Assert.Equal(saved, FileReference.ReadAllBytes(backup));
			Assert.True(ToolCatalog.HasValidStateBackup(_configFile));
			Assert.True(await ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, null, CatalogRecoveryAction.RestoreBackup, NullLogger.Instance, CancellationToken.None));
			Assert.Equal(saved, FileReference.ReadAllBytes(_configFile));
		}

		[Theory]
		[InlineData("\0\0", typeof(JsonException))]
		[InlineData("{ invalid", typeof(JsonException))]
		[InlineData("{}", typeof(InvalidDataException))]
		[InlineData("{\"items\":[null]}", typeof(InvalidDataException))]
		[InlineData("{\"items\":[{\"id\":\"duplicate\"},{\"id\":\"duplicate\"}]}", typeof(InvalidDataException))]
		[InlineData("{\"items\":[{}]}", typeof(InvalidDataException))]
		[InlineData("{\"items\":[{\"id\":\"bad-root\",\"managedToolsRoot\":\"relative-root\"}]}", typeof(InvalidDataException))]
		[InlineData("{\"items\":[{\"id\":\"bad id\"}]}", typeof(ArgumentException))]
		[InlineData("{\"items\":[{\"id\":\"bad-deployment\",\"current\":{\"id\":\"invalid\"}}]}", typeof(FormatException))]
		public async Task CatalogRecoveryRejectsInvalidBackupWithoutChangingFiles(string contents, Type exceptionType)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			byte[] damaged = new byte[5709];
			FileReference.WriteAllBytes(_configFile, damaged);
			FileReference backup = ToolCatalog.GetStateBackupFile(_configFile);
			FileReference.WriteAllText(backup, contents);

			Assert.False(ToolCatalog.HasValidStateBackup(_configFile));
			Assert.IsAssignableFrom(exceptionType, await Record.ExceptionAsync(() => ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, null, CatalogRecoveryAction.RestoreBackup, NullLogger.Instance, CancellationToken.None)));
			Assert.Equal(damaged, FileReference.ReadAllBytes(_configFile));
			Assert.Equal(contents, FileReference.ReadAllText(backup));
			Assert.Empty(Directory.GetDirectories(_tempRoot.FullName));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task CatalogRecoveryPreservesUntrackedFilesThroughCleanupAndRestart(bool restoreBackup)
		{
			CatalogRecoveryAction action = restoreBackup ? CatalogRecoveryAction.RestoreBackup : CatalogRecoveryAction.Reset;
			ToolId toolId = new ToolId("recover-installed");
			ToolDeploymentId currentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000101"));
			DirectoryReference current = CreateManagedStagingDirectory(toolId, currentId);
			File.WriteAllText(Path.Combine(current.FullName, "current.txt"), "installed tool");
			WriteState(new PersistedToolState(toolId, currentId, IsPinned: true, ManagedToolsRoot: _toolsDir.FullName));
			byte[] saved = FileReference.ReadAllBytes(_configFile);
			await ToolCatalog.WriteStateFileAsync(_configFile, saved, NullLogger.Instance, CancellationToken.None);
			foreach (string name in new[] { "000000000000000000000102", "000000000000000000000103.dead", ".000000000000000000000104.staging-0123456789abcdef0123456789abcdef" })
			{
				string path = Path.Combine(_toolsDir.FullName, toolId.ToString(), name);
				Directory.CreateDirectory(path);
				File.WriteAllText(Path.Combine(path, "keep.txt"), name);
			}
			string customRoot = Path.Combine(_tempRoot.FullName, "CustomTools");
			ToolId customTool = new ToolId("untracked-custom");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(customRoot, customTool, out string? error), error);
			string customDeployment = ManagedToolStorage.GetDeploymentDirectory(customRoot, customTool, currentId).FullName;
			Directory.CreateDirectory(customDeployment);
			File.WriteAllText(Path.Combine(customDeployment, "custom.txt"), "custom tool");
			byte[] damaged = new byte[5709];
			FileReference.WriteAllBytes(_configFile, damaged);
			File.WriteAllText(_configFile.FullName + ".incoming", "pending evidence");
			byte[] pendingBackup = Encoding.UTF8.GetBytes("{\"autoUpdate\":true,\"items\":[]}");
			File.WriteAllBytes(ToolCatalog.GetStateBackupFile(_configFile).FullName + ".incoming", pendingBackup);

			Assert.True(await ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, customRoot, action, NullLogger.Instance, CancellationToken.None));
			string evidence = Assert.Single(Directory.GetDirectories(Path.Combine(_tempRoot.FullName, "CatalogRecovery")));
			Assert.Equal(damaged, File.ReadAllBytes(Path.Combine(evidence, "Tools.json")));
			Assert.Equal("pending evidence", File.ReadAllText(Path.Combine(evidence, "Tools.json.incoming")));
			Assert.Equal(saved, File.ReadAllBytes(Path.Combine(evidence, ".Tools.json.bak")));
			Assert.Equal(pendingBackup, File.ReadAllBytes(Path.Combine(evidence, ".Tools.json.bak.incoming")));
			for (int restart = 0; restart < 2; restart++)
			{
				await using ToolCatalog catalog = CreateCatalog();
				if (action == CatalogRecoveryAction.RestoreBackup)
				{
					IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
					Assert.Equal(currentId, item.Current?.Id);
					Assert.True(item.IsPinned);
					Assert.Equal("installed tool", File.ReadAllText(Path.Combine(current.FullName, "current.txt")));
				}
				else
				{
					if (restart == 0)
					{
						Assert.Empty(((IToolCatalog)catalog).Items);
					}
					ApplyAndFlush(catalog, MakeTool(toolId, "Relisted tool", latest: MakeMarketplaceDeployment()));
					Assert.Equal("installed tool", File.ReadAllText(Assert.Single(Directory.GetFiles(Path.Combine(_toolsDir.FullName, ".catalog-recovery"), "current.txt", SearchOption.AllDirectories))));
				}
				Assert.True(catalog.CleanupOnce());
				Assert.Equal(3, Directory.GetFiles(Path.Combine(_toolsDir.FullName, ".catalog-recovery"), "keep.txt", SearchOption.AllDirectories).Length);
				Assert.Equal("custom tool", File.ReadAllText(Assert.Single(Directory.GetFiles(Path.Combine(customRoot, ".catalog-recovery"), "custom.txt", SearchOption.AllDirectories))));
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task CatalogRecoveryLeavesUnownedCustomToolFoldersUntouched(bool fromMsiIntent)
		{
			ToolId toolId = new ToolId("unowned-custom");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000301"));
			string customRoot = Path.Combine(_tempRoot.FullName, "CustomTools");
			DirectoryReference tracked = ManagedToolStorage.GetDeploymentDirectory(customRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(tracked);
			string trackedFile = Path.Combine(tracked.FullName, "tracked.txt");
			File.WriteAllText(trackedFile, "tracked deployment");
			string userDirectory = Path.Combine(customRoot, toolId.ToString(), "UserFiles");
			Directory.CreateDirectory(userDirectory);
			string userFile = Path.Combine(userDirectory, "notes.txt");
			File.WriteAllText(userFile, "user content");
			Assert.False(ManagedToolStorage.TryValidateOwnedToolDirectory(customRoot, toolId, out string? _));
			byte[] saved = JsonSerializer.SerializeToUtf8Bytes(new
			{
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						managedToolsRoot = fromMsiIntent ? null : customRoot,
						current = fromMsiIntent ? null : new { id = deploymentId.ToString(), version = "1.0" },
						msiLifecycleIntent = fromMsiIntent ? new
						{
							operation = MsiLifecycleOperation.Install,
							managedStagingRoot = customRoot,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0",
							expectedProductCode = ManifestProductCode,
						} : null,
					},
				},
			});
			await ToolCatalog.WriteStateFileAsync(_configFile, saved, NullLogger.Instance, CancellationToken.None);
			FileReference.WriteAllBytes(_configFile, new byte[5709]);

			Assert.True(await ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, null, CatalogRecoveryAction.RestoreBackup, NullLogger.Instance, CancellationToken.None));

			Assert.Equal(saved, FileReference.ReadAllBytes(_configFile));
			Assert.Equal("tracked deployment", File.ReadAllText(trackedFile));
			Assert.Equal("user content", File.ReadAllText(userFile));
			Assert.False(Directory.Exists(Path.Combine(customRoot, ".catalog-recovery")));
		}

		[Theory]
		[InlineData("nested-tools")]
		[InlineData("nested/tools")]
		public async Task CatalogRecoveryKeepsCurrentDeploymentInNestedManagedRoot(string relativeRoot)
		{
			ToolId toolId = new ToolId("recover-nested");
			ToolDeploymentId currentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000201"));
			Assert.True(ManagedToolStorage.TryValidateSelectedRoot(Path.Combine(_toolsDir.FullName, relativeRoot), toolId, out string customRoot, out string? error), error);
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(customRoot, toolId, out error), error);
			DirectoryReference current = ManagedToolStorage.GetDeploymentDirectory(customRoot, toolId, currentId);
			DirectoryReference.CreateDirectory(current);
			FileReference.WriteAllText(FileReference.Combine(current, "Toolbox.json"), "{}");
			File.WriteAllText(Path.Combine(current.FullName, "current.txt"), "installed tool");
			string untracked = Path.Combine(customRoot, toolId.ToString(), "000000000000000000000202");
			Directory.CreateDirectory(untracked);
			File.WriteAllText(Path.Combine(untracked, "untracked.txt"), "preserved tool");
			WriteState(new PersistedToolState(toolId, currentId, ManagedToolsRoot: customRoot));
			await ToolCatalog.WriteStateFileAsync(_configFile, FileReference.ReadAllBytes(_configFile), NullLogger.Instance, CancellationToken.None);
			FileReference.WriteAllBytes(_configFile, new byte[5709]);

			Assert.True(await ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, null, CatalogRecoveryAction.RestoreBackup, NullLogger.Instance, CancellationToken.None));
			for (int restart = 0; restart < 2; restart++)
			{
				await using ToolCatalog catalog = CreateCatalog();
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Equal(currentId, item.Current?.Id);
				Assert.Equal(current, item.Current?.Dir);
				Assert.True(catalog.CleanupOnce());
				Assert.Equal("installed tool", File.ReadAllText(Path.Combine(current.FullName, "current.txt")));
				Assert.Equal("preserved tool", File.ReadAllText(Assert.Single(Directory.GetFiles(Path.Combine(customRoot, ".catalog-recovery"), "untracked.txt", SearchOption.AllDirectories))));
			}
		}

		[Fact]
		public async Task CatalogRecoveryCancelLeavesCatalogAndToolFilesUntouched()
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			byte[] damaged = new byte[5709];
			FileReference.WriteAllBytes(_configFile, damaged);
			File.WriteAllText(_configFile.FullName + ".incoming", "keep incoming");
			string toolFile = Path.Combine(_toolsDir.FullName, "payload.txt");
			DirectoryReference.CreateDirectory(_toolsDir);
			File.WriteAllText(toolFile, "keep tool");
			string[] files = Directory.GetFiles(_tempRoot.FullName, "*", SearchOption.AllDirectories).Order().ToArray();

			Assert.False(await ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, null, CatalogRecoveryAction.Cancel, NullLogger.Instance, CancellationToken.None));

			Assert.Equal(files, Directory.GetFiles(_tempRoot.FullName, "*", SearchOption.AllDirectories).Order().ToArray());
			Assert.Equal(damaged, FileReference.ReadAllBytes(_configFile));
			Assert.Equal("keep incoming", File.ReadAllText(_configFile.FullName + ".incoming"));
			Assert.Equal("keep tool", File.ReadAllText(toolFile));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task CatalogRecoveryPartialFailureCanBeRetriedFromTheSameBackup(bool failMove)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			byte[] saved = Encoding.UTF8.GetBytes("{\"autoUpdate\":true,\"items\":[]}");
			await ToolCatalog.WriteStateFileAsync(_configFile, saved, NullLogger.Instance, CancellationToken.None);
			byte[] damaged = new byte[5709];
			FileReference.WriteAllBytes(_configFile, damaged);
			FileReference backup = ToolCatalog.GetStateBackupFile(_configFile);
			ToolId toolId = new ToolId("retry-recovery");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000101"));
			string customRoot = Path.Combine(_tempRoot.FullName, "CustomTools");
			string firstDeployment = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId).FullName;
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(customRoot, toolId, out string? error), error);
			string secondDeployment = ManagedToolStorage.GetDeploymentDirectory(customRoot, toolId, deploymentId).FullName;
			Directory.CreateDirectory(firstDeployment);
			Directory.CreateDirectory(secondDeployment);
			string firstFile = Path.Combine(firstDeployment, "first.txt");
			string secondFile = Path.Combine(secondDeployment, "second.txt");
			File.WriteAllText(firstFile, "first tool");
			File.WriteAllText(secondFile, "second tool");
			using (FileStream blocked = new FileStream(failMove ? secondFile : _configFile.FullName, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				Exception? failure = await Record.ExceptionAsync(() => ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, customRoot, CatalogRecoveryAction.RestoreBackup, NullLogger.Instance, CancellationToken.None));
				Assert.True(failure is IOException or UnauthorizedAccessException, failure?.ToString());
				Assert.Equal(damaged, FileReference.ReadAllBytes(_configFile));
				Assert.Equal(saved, FileReference.ReadAllBytes(backup));
				Assert.False(File.Exists(firstFile));
				Assert.Equal(failMove, File.Exists(secondFile));
				Assert.Equal("first tool", File.ReadAllText(Assert.Single(Directory.GetFiles(_toolsDir.FullName, "first.txt", SearchOption.AllDirectories))));
				Assert.Equal("second tool", File.ReadAllText(Assert.Single(Directory.GetFiles(customRoot, "second.txt", SearchOption.AllDirectories))));
			}
			string firstEvidence = Assert.Single(Directory.GetDirectories(Path.Combine(_tempRoot.FullName, "CatalogRecovery")));
			string preservedFirst = Path.Combine(_toolsDir.FullName, ".catalog-recovery", Path.GetFileName(firstEvidence), toolId.ToString(), deploymentId.ToString(), "first.txt");
			Assert.Equal("first tool", File.ReadAllText(preservedFirst));

			Assert.True(await ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, customRoot, CatalogRecoveryAction.RestoreBackup, NullLogger.Instance, CancellationToken.None));
			Assert.Equal(saved, FileReference.ReadAllBytes(_configFile));
			string[] evidenceDirectories = Directory.GetDirectories(Path.Combine(_tempRoot.FullName, "CatalogRecovery"));
			Assert.Equal(2, evidenceDirectories.Length);
			foreach (string evidence in evidenceDirectories)
			{
				Assert.Equal(damaged, File.ReadAllBytes(Path.Combine(evidence, "Tools.json")));
				Assert.Equal(saved, File.ReadAllBytes(Path.Combine(evidence, ".Tools.json.bak")));
			}
			for (int restart = 0; restart < 2; restart++)
			{
				await using ToolCatalog catalog = CreateCatalog();
				Assert.True(catalog.CleanupOnce());
				Assert.Equal(preservedFirst, Assert.Single(Directory.GetFiles(_toolsDir.FullName, "first.txt", SearchOption.AllDirectories)));
				Assert.Equal("first tool", File.ReadAllText(preservedFirst));
				Assert.Equal("second tool", File.ReadAllText(Assert.Single(Directory.GetFiles(Path.Combine(customRoot, ".catalog-recovery"), "second.txt", SearchOption.AllDirectories))));
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task CatalogRecoveryAllowsMissingToolRoots(bool restoreBackup)
		{
			string configuredRoot = Path.Combine(_tempRoot.FullName, "MissingConfiguredTools");
			string itemRoot = Path.Combine(_tempRoot.FullName, "MissingItemTools");
			string stagingRoot = Path.Combine(_tempRoot.FullName, "MissingMsiStaging");
			byte[] saved = JsonSerializer.SerializeToUtf8Bytes(new
			{
				items = new[]
				{
					new
					{
						id = "missing-roots",
						managedToolsRoot = itemRoot,
						msiLifecycleIntent = new
						{
							operation = MsiLifecycleOperation.Install,
							managedStagingRoot = stagingRoot,
							deploymentId = "000000000000000000000101",
							marketplaceVersion = "1.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			});
			await ToolCatalog.WriteStateFileAsync(_configFile, saved, NullLogger.Instance, CancellationToken.None);
			FileReference.WriteAllBytes(_configFile, new byte[5709]);
			Assert.True(ToolCatalog.HasValidStateBackup(_configFile));

			CatalogRecoveryAction action = restoreBackup ? CatalogRecoveryAction.RestoreBackup : CatalogRecoveryAction.Reset;
			Assert.True(await ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, configuredRoot, action, NullLogger.Instance, CancellationToken.None));

			if (restoreBackup)
			{
				Assert.Equal(saved, FileReference.ReadAllBytes(_configFile));
			}
			else
			{
				using JsonDocument reset = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.Empty(reset.RootElement.GetProperty("items").EnumerateArray());
			}
			foreach (string root in new[] { _toolsDir.FullName, configuredRoot, itemRoot, stagingRoot })
			{
				Assert.False(Directory.Exists(root));
			}
		}

		[Fact]
		public async Task CatalogRecoveryPreservesStateWhenACustomToolsFolderIsUnavailable()
		{
			byte[] saved = Encoding.UTF8.GetBytes("{\"items\":[]}");
			await ToolCatalog.WriteStateFileAsync(_configFile, saved, NullLogger.Instance, CancellationToken.None);
			byte[] damaged = new byte[5709];
			FileReference.WriteAllBytes(_configFile, damaged);
			string unavailableRoot = Path.Combine(_tempRoot.FullName, "UnavailableTools");
			File.WriteAllText(unavailableRoot, "A file cannot be used as a tool root.");
			string deployment = Path.Combine(_toolsDir.FullName, "untracked", "000000000000000000000101");
			Directory.CreateDirectory(deployment);
			string payload = Path.Combine(deployment, "keep.txt");
			File.WriteAllText(payload, "keep tool");

			await Assert.ThrowsAsync<IOException>(() => ToolCatalog.RecoverStateAsync(_configFile, _toolsDir, unavailableRoot, CatalogRecoveryAction.Reset, NullLogger.Instance, CancellationToken.None));

			Assert.Equal(damaged, FileReference.ReadAllBytes(_configFile));
			Assert.Equal(saved, FileReference.ReadAllBytes(ToolCatalog.GetStateBackupFile(_configFile)));
			Assert.Equal("keep tool", File.ReadAllText(payload));
			Assert.False(Directory.Exists(Path.Combine(_toolsDir.FullName, ".catalog-recovery")));
		}

		[AvaloniaFact]
		public void CatalogRecoveryHandlesSecondaryLaunchAndDeferredClose()
		{
			foreach (bool closeWhileRecovering in new[] { true, false })
			{
				using EventWaitHandle request = new EventWaitHandle(false, EventResetMode.AutoReset);
				using EventWaitHandle otherRequest = new EventWaitHandle(false, EventResetMode.AutoReset);
				CatalogRecoveryWindow window = new CatalogRecoveryWindow { IsRecovering = true };
				try
				{
					window.Show();
					window.WindowState = WindowState.Minimized;
					window.HandleEvent(closeRequested: false, eventToReplay: request);
					window.HandleEvent(closeRequested: false, eventToReplay: request);
					window.HandleEvent(closeRequested: false, eventToReplay: otherRequest);
					Assert.Equal(WindowState.Normal, window.WindowState);
					Assert.False(window.CloseRequested);
					Assert.False(request.WaitOne(0));
					Assert.False(otherRequest.WaitOne(0));
					if (closeWhileRecovering)
					{
						window.HandleEvent(closeRequested: true);
						Assert.True(window.IsVisible);
						Assert.True(window.CloseRequested);
					}
					window.EndRecovery();
					Assert.False(window.IsRecovering);
					Assert.Equal(!closeWhileRecovering, window.IsVisible);
					Assert.False(request.WaitOne(0));
					Assert.False(otherRequest.WaitOne(0));
					if (!closeWhileRecovering)
					{
						window.ReplayPendingEvents();
						Assert.True(request.WaitOne(0));
						Assert.True(otherRequest.WaitOne(0));
						window.ReplayPendingEvents();
						Assert.False(request.WaitOne(0));
						Assert.False(otherRequest.WaitOne(0));
						window.Close();
						Assert.True(window.CloseRequested);
						Assert.False(window.IsVisible);
					}
				}
				finally
				{
					window.IsRecovering = false;
					window.Close();
				}
			}
		}

		[AvaloniaFact]
		public void CatalogRecoveryPromptDefaultsToClosingWithoutResetting()
		{
			FAContentDialog reset = App.CreateCatalogRecoveryDialog(false);
			Assert.Equal("Reset catalog", reset.PrimaryButtonText);
			Assert.Equal(FAContentDialogButton.Close, reset.DefaultButton);
			Assert.Contains("pins", Assert.IsType<string>(reset.Content), StringComparison.Ordinal);
			Assert.Contains("Automatic tool updates will be turned off", Assert.IsType<string>(reset.Content), StringComparison.Ordinal);
			FAContentDialog restore = App.CreateCatalogRecoveryDialog(true);
			Assert.Equal("Restore backup", restore.PrimaryButtonText);
			Assert.Equal(FAContentDialogButton.Close, restore.DefaultButton);
		}
	}
}
