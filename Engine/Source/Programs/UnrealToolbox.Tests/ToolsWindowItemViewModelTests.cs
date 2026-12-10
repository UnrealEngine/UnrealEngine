// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using System.Threading;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers tool-row behavior including dependency and removal state, install readiness,
	/// launch and open-folder actions, and workspace-profile loading status.
	/// Visible to this assembly via [InternalsVisibleTo("UnrealToolbox.Tests")] in
	/// UnrealToolbox/AssemblyInfo.cs.
	/// </summary>
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class ToolsWindowItemViewModelTests
	{
		static readonly byte[] s_marketplaceIcon = Convert.FromBase64String("iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAAAQSURBVBhXY1Bo+P+fARkAACcVAp/R/Pj0AAAAAElFTkSuQmCC");

		// Mutable fake: properties use `set` (not `init`) so tests can change state after the
		// VM has subscribed to OnItemChanged, then call RaiseChanged() to verify the VM
		// re-derives. Object initializer syntax still works at construction time.
		internal sealed class FakeCatalogItem : IToolProfileCatalogItem
		{
			public static FakeCatalogItem Available(ToolSourceKind sourceKind)
			{
				return new FakeCatalogItem
				{
					Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0"),
					Source = new ToolSourceInfo(sourceKind, "test source"),
					SupportsManagedRootSelection = sourceKind != ToolSourceKind.UnrealGameSync,
				};
			}

			public ToolId Id { get; init; } = new ToolId("test-tool");
			public string Name { get; set; } = "TestTool";
			public string Description { get; set; } = "Test description";
			public ToolDeploymentInfo? Latest { get; set; }
			public bool IsInstallReady { get; set; } = true;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public bool SupportsManagedRootSelection { get; set; }
			public string? ManagedToolsRoot { get; set; }
			public string? LifecycleError { get; set; }
			public string? MarketplaceRefreshError { get; set; }
			public bool CanRetrySaving { get; set; }
			public bool CanRecheckLocation { get; set; }
			public int RetrySavingCalls { get; private set; }
			public int RecheckLocationCalls { get; private set; }
			public Task RetrySavingAsync()
			{
				RetrySavingCalls++;
				return Task.CompletedTask;
			}
			public Task RecheckLocationAsync()
			{
				RecheckLocationCalls++;
				return Task.CompletedTask;
			}
			public string? ObservedVersion { get; set; }
			public ToolRuntimeStatus? RuntimeStatus { get; set; }
			public Func<Func<ToolCloseReason, CancellationToken, Task<bool>>, CancellationToken, Task<ToolCloseResult>>? CloseHandler { get; set; }
			public Task<ToolCloseResult> CloseAsync(Func<ToolCloseReason, CancellationToken, Task<bool>> confirmForceClose, CancellationToken cancellationToken = default)
				=> CloseHandler?.Invoke(confirmForceClose, cancellationToken) ?? Task.FromResult(new ToolCloseResult(false));
			public PendingToolDeploymentInfo? Pending { get; set; }
			public ToolSourceInfo? Source { get; set; }
			public byte[]? MarketplaceIcon { get; set; }
			public IReadOnlyList<string> DependencyNames { get; set; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; set; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; set; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned { get; set; }
			public int PinOrder { get; set; }
			public IReadOnlyList<ToolLaunchProfile> Profiles { get; set; } = Array.Empty<ToolLaunchProfile>();
			public bool HasSavedProfileSelection { get; set; }
			public ToolLaunchProfile? SelectedProfile => Profiles.Count == 1 ? Profiles[0] : null;
			public bool CanRun => SelectedProfile != null;
			public void SelectProfile(ToolLaunchProfileId profileId) => throw new NotSupportedException();

			public int InstallCalls { get; private set; }
			public ManagedToolInstallRequest? InstallRequest { get; private set; }
			public int UninstallCalls { get; private set; }
			public bool CanRepair { get; set; }
			public int RepairCalls { get; private set; }
			public void Repair() => RepairCalls++;
			public int RunCalls { get; private set; }
			public int OpenDirectoryCalls { get; private set; }

			public ToolOwnedToolInfo? ToolOwned { get; set; }
			public List<(ExternalToolOperationKind Kind, string Revision, Guid? ConfirmedPrevious, bool ConfirmedRemoval, string? SnapshotKey)> OwnerRequests { get; } = new();
			public Task<bool> OwnerRequestResult { get; set; } = new TaskCompletionSource<bool>().Task;
			public Task<bool> RequestOwnerOperationAsync(ExternalToolOperationKind kind, string expectedRevision, Guid? confirmedPreviousOperation = null, bool confirmedRemoval = false, string? expectedSnapshotKey = null, CancellationToken cancellationToken = default)
			{
				OwnerRequests.Add((kind, expectedRevision, confirmedPreviousOperation, confirmedRemoval, expectedSnapshotKey));
				return OwnerRequestResult;
			}
			public int CancelCalls { get; private set; }
			public event Action? OnItemChanged;
			public void Cancel() => CancelCalls++;
			public void Install() => InstallCalls++;
			public Task InstallAsync(ManagedToolInstallRequest request)
			{
				InstallCalls++;
				InstallRequest = request;
				return Task.CompletedTask;
			}
			public void Uninstall() => UninstallCalls++;
			public void Run() => RunCalls++;
			public void OpenDirectory() => OpenDirectoryCalls++;
			public IReadOnlyList<ToolLaunchProfile> GetProfiles() => Profiles;
			public bool RunProfile(ToolLaunchProfileId profileId) => false;
			public int TerminalCalls { get; private set; }
			public string? TerminalDirectory { get; private set; }
			public ToolLaunchProfileId? TerminalProfile { get; private set; }
			public TerminalLaunchResult TerminalResult { get; set; } = new TerminalLaunchResult(true, null);
			public Func<ToolLaunchProfileId, string?, TerminalLaunchResult>? TerminalLaunchHandler { get; set; }
			public TerminalLaunchResult RunProfileInTerminal(ToolLaunchProfileId profileId, string? workingDirectory)
			{
				TerminalCalls++;
				TerminalDirectory = workingDirectory;
				TerminalProfile = profileId;
				return TerminalLaunchHandler?.Invoke(profileId, workingDirectory) ?? TerminalResult;
			}

			/// <summary>Raises OnItemChanged. Tests should mutate state first, then call this.</summary>
			public void RaiseChanged() => OnItemChanged?.Invoke();
		}

		sealed class FakeCatalog : IToolCatalog, IWorkspaceProfileLoading
		{
			public IReadOnlyList<IToolCatalogItem> Items { get; } = Array.Empty<IToolCatalogItem>();
			public Task InitialRefreshCompletedTask { get; } = Task.CompletedTask;
			public bool AutoUpdate { get; set; } = true;
			public bool IsLoadingWorkspaceProfiles { get; set; }
			public bool HasStaleWorkspaceProfiles { get; set; }
			public DateTimeOffset? WorkspaceProfileLoadingStartedAt { get; set; }
			public ProjectContextSnapshot WorkspaceSnapshot { get; set; } = ProjectContextSnapshot.Empty;
			public Task RefreshWorkspaceProfilesAsync(CancellationToken cancellationToken) => Task.CompletedTask;
#pragma warning disable CS0067 // Event needed to satisfy IToolCatalog; tests don't fire it.
			public event Action? OnItemsChanged;
#pragma warning restore CS0067
			public event Action? OnWorkspaceProfileLoadingChanged;
			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RequestUpdate();
				return Task.FromResult(ToolCatalogRefreshResult.Success);
			}

			public void RequestUpdate() { }
			public void SetPinned(ToolId id, bool pinned) { }
			public void RaiseProfileLoadingChanged() => OnWorkspaceProfileLoadingChanged?.Invoke();
		}

		internal static FakeCatalogItem CreateTerminalItem(string? helper = "terminal", string? workingDirectory = null)
		{
			ToolCommand command = new ToolCommand { FileName = "native.exe", LaunchHelper = helper, WorkingDirectory = workingDirectory };
			ToolDeploymentId deployment = ToolDeploymentId.Parse("000000000000000000000001");
			return new FakeCatalogItem
			{
				Current = new CurrentToolDeploymentInfo(deployment, "1", new DirectoryReference(Path.GetTempPath()), new ToolConfig { RunCommand = command }),
				Profiles = new[] { new ToolLaunchProfile { Name = "Run", Id = new ToolLaunchProfileId { DeploymentId = deployment, ToolDefinedIndex = 0 }, Command = command } }
			};
		}

		[AvaloniaFact]
		public async Task TerminalHelperRunAndExplicitActionUseTheSameDialogWithoutDirectLaunch()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem();
			int dialogs = 0;
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, new FakeCatalog(), showTerminalDialog: _ => { dialogs++; return Task.CompletedTask; });
			viewModel.Run();
			await viewModel.RunInTerminalAsync();
			Assert.Equal(2, dialogs);
			Assert.Equal(0, item.RunCalls);
			Assert.Equal(0, item.TerminalCalls);
			Assert.True(viewModel.ShowRunInTerminal);
			item.Profiles[0].Command.LaunchHelper = null;
			viewModel.Run();
			Assert.Equal(1, item.RunCalls);
			item.Profiles[0].Command.FileName = "ushell.bat";
			item.RaiseChanged();
			Assert.False(viewModel.ShowRunInTerminal);
			viewModel.Run();
			Assert.Equal(2, item.RunCalls);
		}

		[AvaloniaFact]
		public void CloseActionFollowsRunningStatusWithoutChangingLaunchOrInstallationState()
		{
			FakeCatalogItem item = CreateTerminalItem(helper: null);
			CurrentToolDeploymentInfo? installation = item.Current;
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			foreach (ToolRuntimeStatus? status in new ToolRuntimeStatus?[] { ToolRuntimeStatus.Running, ToolRuntimeStatus.NotRunning, ToolRuntimeStatus.Unknown, null, ToolRuntimeStatus.Running })
			{
				item.RuntimeStatus = status;
				item.RaiseChanged();
				Assert.Equal(status is ToolRuntimeStatus.Running or ToolRuntimeStatus.Unknown, viewModel.ShowClose);
				Assert.Equal(status == ToolRuntimeStatus.Running, viewModel.ShowCloseButton);
				Assert.Equal(status != ToolRuntimeStatus.Running, viewModel.ShowPlay);
				Assert.Same(installation, item.Current);
				Assert.Equal(0, item.RunCalls);
				Assert.Equal(0, item.InstallCalls);
			}
		}

		[AvaloniaTheory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(false, true)]
		[InlineData(true, true)]
		public async Task ManualUpdateWaitsForTheCloseDecisionBeforeInstalling(bool approve, bool retry)
		{
			FakeCatalogItem item = CreateTerminalItem(helper: null);
			item.RuntimeStatus = ToolRuntimeStatus.Running;
			item.Latest = new ToolDeploymentInfo(ToolDeploymentId.Parse("000000000000000000000002"), "2");
			item.Pending = retry ? new PendingToolDeploymentInfo(true, "Retry update", item.Latest) : null;
			TaskCompletionSource<bool> decision = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			int closeRequests = 0;
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, new FakeCatalog(), showCloseDialog: candidate =>
			{
				Assert.Same(item, candidate);
				closeRequests++;
				return decision.Task;
			});
			Task<bool> update = retry ? viewModel.TryAddAsync() : viewModel.UpdateAsync();
			Assert.Equal(1, closeRequests);
			Assert.Equal(0, item.InstallCalls);
			Assert.False(update.IsCompleted);
			decision.SetResult(approve);
			Assert.Equal(approve, await update);
			Assert.Equal(approve ? 1 : 0, item.InstallCalls);
		}

		[AvaloniaFact]
		public async Task TerminalDialogRequiresAnExplicitProfileAndDoesNotPersistTheTemporaryChoice()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem();
			ToolLaunchProfile first = item.Profiles[0];
			ToolLaunchProfile second = first with { Name = "Second", Id = first.Id with { ToolDefinedIndex = 1 } };
			item.Profiles = new[] { first, second };
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item);
			Assert.Null(viewModel.SelectedProfile);
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(0, item.TerminalCalls);
			viewModel.SelectedProfile = second;
			viewModel.WorkingDirectory = Path.GetTempPath();
			await viewModel.ValidationTask;
			Assert.True(await viewModel.TryLaunchAsync());
			Assert.Equal(second.Id, item.TerminalProfile);
			Assert.Null(item.SelectedProfile);
		}

		[AvaloniaFact]
		public async Task TerminalDialogHonorsFixedDirectoryAndRechecksPendingStateAtLaunch()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem(workingDirectory: Path.GetTempPath());
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item);
			Assert.True(viewModel.IsDirectoryFixed);
			Assert.False(viewModel.CanChooseDirectory);
			viewModel.WorkingDirectory = "not a valid directory";
			Assert.Equal(Path.GetTempPath(), viewModel.WorkingDirectory);
			await viewModel.ValidationTask;
			Assert.True(viewModel.CanLaunch);
			item.Pending = new PendingToolDeploymentInfo(false, "Installing", item.Current!);
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(0, item.TerminalCalls);
		}

		[AvaloniaFact]
		public async Task TerminalDialogReportsInvalidFoldersAndHostFailureInsteadOfChildSuccess()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem();
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item);
			viewModel.WorkingDirectory = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N"));
			await viewModel.ValidationTask;
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(0, item.TerminalCalls);
			viewModel.WorkingDirectory = Path.GetTempPath();
			await viewModel.ValidationTask;
			item.TerminalResult = new TerminalLaunchResult(false, "Host could not start");
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal("Host could not start", viewModel.Error);
			Assert.True(viewModel.CanLaunch);
			item.TerminalResult = new TerminalLaunchResult(true, null);
			Assert.True(await viewModel.TryLaunchAsync());
		}

		[AvaloniaFact]
		public async Task TerminalDialogRejectsProfileChangesRatherThanRunningWithUndisplayedSettings()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem(workingDirectory: Path.GetTempPath());
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item);
			await viewModel.ValidationTask;
			item.Profiles[0].Command.Arguments = new List<string> { "changed after opening" };
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Contains("profile changed", viewModel.Error);
			Assert.Equal(0, item.TerminalCalls);
		}
		[AvaloniaFact]
		public async Task TerminalDialogCancelNeverStartsTheHelper()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem(workingDirectory: Path.GetTempPath());
			Window owner = new Window();
			TerminalLaunchDialog dialog = new TerminalLaunchDialog(item);
			try
			{
				owner.Show();
				dialog.Show(owner);
				Assert.True(Assert.Single(dialog.GetLogicalDescendants().OfType<TextBox>()).IsReadOnly);
				Button cancel = Assert.Single(dialog.GetLogicalDescendants().OfType<Button>(), button => Equals(button.Content, "Cancel"));
				cancel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
				Assert.False(dialog.IsVisible);
				TerminalLaunchViewModel viewModel = Assert.IsType<TerminalLaunchViewModel>(dialog.DataContext);
				await viewModel.ValidationTask;
				Assert.False(viewModel.CanLaunch);
				Assert.Equal(0, item.TerminalCalls);
			}
			finally
			{
				dialog.Close();
				owner.Close();
			}
		}
		[AvaloniaFact]
		public async Task TerminalDialogExplainsUnsupportedAnnotatedScripts()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			foreach (string fileName in new[] { "ushell.bat", "launch.cmd", "script.ps1" })
			{
				FakeCatalogItem item = CreateTerminalItem();
				item.Profiles[0].Command.FileName = fileName;
				using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item);
				Assert.Empty(viewModel.Profiles);
				Assert.Contains(".exe and .com", viewModel.Error);
				Assert.Contains("not scripts or batch launchers", viewModel.Error);
				Assert.False(await viewModel.TryLaunchAsync());
				Assert.Equal(0, item.TerminalCalls);
			}
		}

		[AvaloniaFact]
		public async Task TerminalDirectoryProbeDoesNotBlockTheUiOrEnableAnUnvalidatedLaunch()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			TaskCompletionSource<bool> probeThread = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, _ =>
			{
				bool onUiThread = Dispatcher.UIThread.CheckAccess();
				probeThread.TrySetResult(onUiThread);
				// A regression must fail rather than deadlock the test's dispatcher.
				return !onUiThread && release.Wait(TimeSpan.FromSeconds(10));
			});
			try
			{
				Assert.False(await probeThread.Task.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken));
				TaskCompletionSource dispatched = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				Dispatcher.UIThread.Post(() => dispatched.SetResult());
				await dispatched.Task.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
				Assert.True(viewModel.IsValidating);
				Assert.False(viewModel.CanLaunch);
				Assert.False(await viewModel.TryLaunchAsync());
				Assert.Equal(0, item.TerminalCalls);
			}
			finally
			{
				release.Set();
				await viewModel.ValidationTask.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
			}
			Assert.True(viewModel.CanLaunch);
			Assert.False(viewModel.IsValidating);
		}

		[AvaloniaFact]
		public async Task TerminalDirectoryProbeCannotOverwriteANewerDirectoryResult()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem();
			string firstDirectory = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
			string secondDirectory = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N"));
			using ManualResetEventSlim releaseFirst = new ManualResetEventSlim();
			TaskCompletionSource firstStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, directory =>
			{
				if (directory != firstDirectory)
				{
					return false;
				}
				firstStarted.TrySetResult();
				return releaseFirst.Wait(TimeSpan.FromSeconds(10));
			});
			Task firstValidation = viewModel.ValidationTask;
			try
			{
				await firstStarted.Task.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
				viewModel.WorkingDirectory = secondDirectory;
				await viewModel.ValidationTask.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
				Assert.False(viewModel.CanLaunch);
				Assert.Contains("existing, fully qualified folder", viewModel.Error);
			}
			finally
			{
				releaseFirst.Set();
				await firstValidation.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
			}
			Assert.Equal(secondDirectory, viewModel.WorkingDirectory);
			Assert.False(viewModel.CanLaunch);
			Assert.Contains("existing, fully qualified folder", viewModel.Error);
		}

		[AvaloniaFact]
		public async Task TerminalDirectoryProbeRechecksProfileStateBeforeEnablingLaunch()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, _ =>
			{
				started.TrySetResult();
				return release.Wait(TimeSpan.FromSeconds(10));
			});
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
				item.Profiles[0].Command.Arguments = new List<string> { "changed while checking" };
			}
			finally
			{
				release.Set();
				await viewModel.ValidationTask.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
			}
			Assert.False(viewModel.CanLaunch);
			Assert.Contains("profile changed", viewModel.Error);
			Assert.False(await viewModel.TryLaunchAsync());
			Assert.Equal(0, item.TerminalCalls);
		}

		[AvaloniaFact]
		public async Task ClosingTerminalDialogDiscardsAnInFlightDirectoryProbe()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			FakeCatalogItem item = CreateTerminalItem();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using TerminalLaunchViewModel viewModel = new TerminalLaunchViewModel(item, _ =>
			{
				started.TrySetResult();
				return release.Wait(TimeSpan.FromSeconds(10));
			});
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
				viewModel.Dispose();
				Assert.False(viewModel.IsValidating);
				Assert.False(await viewModel.TryLaunchAsync());
			}
			finally
			{
				release.Set();
				await viewModel.ValidationTask.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
			}
			Assert.False(viewModel.CanLaunch);
			Assert.Equal(0, item.TerminalCalls);
		}

		sealed class CultureScope : IDisposable
		{
			readonly CultureInfo _originalCulture;

			public CultureScope(string decimalSeparator)
			{
				_originalCulture = CultureInfo.CurrentCulture;
				CultureInfo testCulture = (CultureInfo)_originalCulture.Clone();
				testCulture.NumberFormat.NumberDecimalSeparator = decimalSeparator;
				CultureInfo.CurrentCulture = testCulture;
			}

			public void Dispose()
			{
				CultureInfo.CurrentCulture = _originalCulture;
			}
		}

		static readonly ExternalToolObservation s_ownedAbsent = new ExternalToolObservation(ExternalToolPresence.Absent, LastConfirmedPresence: ExternalToolPresence.Absent);
		static readonly ExternalToolObservation s_ownedPresent = new ExternalToolObservation(ExternalToolPresence.Present, @"C:\Apps\LaunchIt\LaunchIt.exe", "3.1", LastConfirmedPresence: ExternalToolPresence.Present);

		static FakeCatalogItem CreateToolOwnedItem(ToolOwnedToolInfo owned)
		{
			ToolCommand command = new ToolCommand { FileName = @"C:\Apps\LaunchIt\LaunchIt.exe" };
			return new FakeCatalogItem
			{
				Name = "LaunchIt",
				// A catalog version must never stand in for what the owner installed.
				Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "9.9"),
				Source = new ToolSourceInfo(ToolSourceKind.Horde, "test source"),
				ToolOwned = owned,
				Profiles = owned.CanLaunch ? new[] { new ToolLaunchProfile { Name = "Run", Id = new ToolLaunchProfileId { ToolDefinedIndex = 0 }, Command = command } } : Array.Empty<ToolLaunchProfile>(),
			};
		}

		static ToolOwnedToolInfo Owned(ExternalToolObservation observation, ExternalToolOperation? operation = null, bool canInstall = false, bool canRemove = false, bool canLaunch = false, string? managementUrl = null, bool sourceAvailable = true, bool processRunning = false, string? sourceName = null)
			=> new ToolOwnedToolInfo("Acme Shell", "rev-1", observation, sourceAvailable, managementUrl, operation, processRunning, canInstall, canRemove, "snapshot-1", canLaunch, sourceName);

		static ExternalToolOperation OwnerOperation(ExternalToolOperationStatus status, ExternalToolOperationKind kind = ExternalToolOperationKind.Install)
			=> new ExternalToolOperation(Guid.NewGuid(), kind, "rev-1", DateTimeOffset.UtcNow, status, $"Owner said {status}");

		[AvaloniaTheory]
		[InlineData(ToolSourceKind.Horde, "Horde")]
		[InlineData(ToolSourceKind.GitHub, "GitHub")]
		[InlineData(ToolSourceKind.External, "Marketplace")]
		public void DistributedToolActionsRemainEnabled(ToolSourceKind kind, string detail)
		{
			FakeCatalogItem item = CreateTerminalItem(helper: null);
			item.Source = new ToolSourceInfo(kind, detail);
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.True(vm.AreActionsEnabled);
			vm.Run();
			Assert.Equal(1, item.RunCalls);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ExternalListingsPreserveEvidenceWithoutStartingActions(bool installed)
		{
			ToolOwnedToolInfo owned = Owned(installed ? s_ownedPresent : s_ownedAbsent,
				canInstall: !installed, canRemove: installed, canLaunch: installed, sourceName: "External");
			FakeCatalogItem item = CreateToolOwnedItem(owned);
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.False(vm.AreActionsEnabled);
			Assert.False(vm.CanInstall);
			Assert.Equal("External", vm.SourceLabel);
			Assert.Equal(installed ? "Installed" : "Install", vm.StatusText);
			Assert.Equal(installed ? "3.1" : String.Empty, vm.VersionText);
			Assert.NotNull(vm.ActionsDisabledReason);

			vm.Run();
			await vm.RunInTerminalAsync();
			vm.OpenFolder();
			await vm.AddAsync();
			await vm.UpdateAsync();
			vm.Remove();
			vm.StopWaiting();
			await vm.StatusBadgeCommandAsync();
			vm.SecondaryBadgeCommand();
			Assert.False(vm.RequestOwnerOperation(owned, ExternalToolOperationKind.Install));
			Assert.False(vm.RequestOwnerOperation(owned, ExternalToolOperationKind.Remove));
			Assert.Equal(0, item.RunCalls);
			Assert.Equal(0, item.TerminalCalls);
			Assert.Equal(0, item.OpenDirectoryCalls);
			Assert.Equal(0, item.InstallCalls);
			Assert.Equal(0, item.UninstallCalls);
			Assert.Equal(0, item.CancelCalls);
			Assert.Empty(item.OwnerRequests);

			item.ToolOwned = owned with { SourceName = "Marketplace" };
			item.RaiseChanged();
			Assert.True(vm.AreActionsEnabled);
			Assert.Null(vm.ActionsDisabledReason);
			Assert.Equal(!installed, vm.CanInstall);
			if (installed)
			{
				vm.Run();
				Assert.Equal(1, item.RunCalls);
			}
			else
			{
				await vm.AddAsync();
				Assert.Equal(1, item.InstallCalls);
			}
		}

		static void AssertNoManagedActions(ToolsWindowItemViewModel vm)
		{
			Assert.False(vm.ShowUpdate);
			Assert.False(vm.ShowRemove);
			Assert.False(vm.ShowRepair);
			Assert.False(vm.ShowForgetInstallation);
			Assert.False(vm.ShowAdditionalArguments);
		}

		[AvaloniaFact]
		public void ToolOwnedCardWithoutDeclaredDistributionHidesTheSourceChip()
		{
			using ToolsWindowItemViewModel vm = CreateVm(CreateToolOwnedItem(Owned(s_ownedPresent, canLaunch: true)));

			// The catalog that listed the tool does not distribute it, so its name would mislead.
			Assert.False(vm.ShowSource);
		}

		[AvaloniaFact]
		public async Task AbsentToolOwnedCardOffersOnlyTheOwnerInstallAndHidesTheCatalogVersion()
		{
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedAbsent, canInstall: true, sourceName: "Acme Store"));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.True(vm.ShowAdd);
			Assert.True(vm.CanInstall);
			Assert.Equal("Install", vm.StatusText);
			Assert.True(vm.IsStatusBadgeClickable);
			// The browsing group is External. Hover details identify the owner's distribution.
			Assert.True(vm.ShowSource);
			Assert.Equal("External", vm.SourceLabel);
			Assert.Equal("Acme Store", vm.SourceTooltip);
			Assert.Equal(String.Empty, vm.VersionText);
			Assert.Equal(ToolItemCategory.Available, vm.Category);
			Assert.False(vm.ShowRun);
			Assert.False(vm.ShowOwnerRemove);
			AssertNoManagedActions(vm);

			// The owner chooses the install location, so the managed install dialog must not appear.
			await vm.StatusBadgeCommandAsync();
			Assert.Equal(1, item.InstallCalls);
			Assert.Null(item.InstallRequest);
		}

		[AvaloniaFact]
		public void InstalledToolOwnedCardLaunchesWithoutAManagedDeployment()
		{
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedPresent, canLaunch: true));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Null(item.Current);
			Assert.True(vm.ShowRun);
			Assert.True(vm.ShowPlay);
			Assert.Equal("Run", vm.SecondaryBadgeText);
			Assert.Equal("Installed", vm.StatusText);
			Assert.Equal("3.1", vm.VersionText);
			Assert.Equal(ToolItemCategory.Installed, vm.Category);
			Assert.False(vm.ShowAdd);
			AssertNoManagedActions(vm);

			vm.Run();
			Assert.Equal(1, item.RunCalls);
		}

		[AvaloniaFact]
		public void InstalledToolOwnedCardWithoutVersionEvidenceSaysTheVersionIsUnknown()
		{
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedPresent with { Version = null }, canLaunch: true));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Equal("Installed version unknown", vm.VersionText);
			Assert.True(vm.ShowRun);
		}

		[AvaloniaFact]
		public void FailedStatusCheckKeepsTheConfirmedInstallationLaunchableAndOffersTheLog()
		{
			ExternalToolObservation failedCheck = s_ownedPresent with { Presence = ExternalToolPresence.Unknown, Error = "The status check failed.", IsStale = true };
			FakeCatalogItem item = CreateToolOwnedItem(Owned(failedCheck, canLaunch: true));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Equal("Installed", vm.StatusText);
			Assert.True(vm.ShowRun);
			Assert.True(vm.ShowStatusLink);
			Assert.Equal("The status check failed.", vm.Status);
			Assert.Equal("3.1", vm.VersionText);
			Assert.Contains("Last observed version 3.1", vm.VersionTooltip, StringComparison.Ordinal);
		}

		[AvaloniaFact]
		public void RunningOwnerInstallerBlocksActionsAndOnlyOffersToStopWaiting()
		{
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedAbsent, OwnerOperation(ExternalToolOperationStatus.Running), processRunning: true));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.True(vm.IsBusy);
			Assert.Equal("Installing...", vm.StatusText);
			Assert.Equal(ToolItemCategory.Installed, vm.Category);
			Assert.False(vm.ShowAdd);
			Assert.False(vm.ShowOwnerRetryInstall);
			Assert.False(vm.ShowRefreshStatus);
			Assert.False(vm.ShowRun);
			Assert.True(vm.ShowStopWaiting);

			vm.StopWaiting();
			Assert.Equal(1, item.CancelCalls);
		}

		[AvaloniaFact]
		public void OpenedSetupPageNeedsADeliberateRetryThatConfirmsTheEarlierHandoff()
		{
			ExternalToolOperation handoff = OwnerOperation(ExternalToolOperationStatus.HandoffOpened);
			ToolOwnedToolInfo owned = Owned(s_ownedAbsent, handoff, canInstall: true);
			FakeCatalogItem item = CreateToolOwnedItem(owned);
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Equal("Setup opened", vm.StatusText);
			Assert.Equal(handoff.Message, vm.Status);
			Assert.True(vm.ShowRefreshStatus);
			// A browser tab is not proof that setup finished, so a plain Install could start a duplicate setup.
			Assert.False(vm.ShowAdd);
			Assert.False(vm.CanInstall);
			Assert.True(vm.ShowOwnerRetryInstall);

			Assert.True(vm.RequestOwnerOperation(owned, ExternalToolOperationKind.Install));
			Assert.Equal((ExternalToolOperationKind.Install, "rev-1", (Guid?)handoff.Id, false, (string?)"snapshot-1"), Assert.Single(item.OwnerRequests));
		}

		[AvaloniaTheory]
		[InlineData(ExternalToolOperationStatus.Failed, "Failed")]
		[InlineData(ExternalToolOperationStatus.Unknown, "Install not verified")]
		public void FailedOrUnconfirmedOwnerOperationOffersTheLogWithoutPendingState(ExternalToolOperationStatus status, string expectedBadge)
		{
			ExternalToolOperation operation = OwnerOperation(status);
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedAbsent, operation, canInstall: true));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Null(item.Pending);
			Assert.Equal(expectedBadge, vm.StatusText);
			Assert.True(vm.ShowStatusLink);
			Assert.True(vm.ShowStatusText);
			Assert.Equal(operation.Message, vm.Status);
			Assert.Equal(status == ExternalToolOperationStatus.Failed, vm.ShowAdd);
			Assert.Equal(status == ExternalToolOperationStatus.Unknown, vm.ShowOwnerRetryInstall);
		}

		[AvaloniaTheory]
		[InlineData(ExternalToolOperationKind.Install, "Install not verified")]
		[InlineData(ExternalToolOperationKind.Update, "Update not verified")]
		[InlineData(ExternalToolOperationKind.Remove, "Removal not verified")]
		public void UnknownOwnerResultNamesTheActionAndRetainsRecovery(ExternalToolOperationKind kind, string expectedBadge)
		{
			ExternalToolOperation operation = OwnerOperation(ExternalToolOperationStatus.Unknown, kind);
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedAbsent, operation, canInstall: true));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Equal(expectedBadge, vm.StatusText);
			Assert.True(vm.ShowRefreshStatus);
			Assert.True(vm.ShowStatusLink);
			Assert.Same(operation, item.ToolOwned!.Operation);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void FreshInstalledHostClearsUnknownInstallBadgeWithoutChangingTheAttempt(bool stale)
		{
			ExternalToolOperation operation = OwnerOperation(ExternalToolOperationStatus.Unknown);
			ExternalToolObservation observation = s_ownedPresent with { LastSuccessfulObservation = operation.RequestedAt.AddMinutes(1), IsStale = stale };
			FakeCatalogItem item = CreateToolOwnedItem(Owned(observation, operation, canLaunch: true) with { RequiresInstallPlan = true });
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Equal(stale ? "Install not verified" : "Installed", vm.StatusText);
			Assert.Equal(stale, vm.ShowStatusText);
			Assert.True(vm.ShowRun);
			Assert.True(vm.ShowStatusLink);
			Assert.Same(operation, item.ToolOwned!.Operation);
		}

		[AvaloniaFact]
		public void UnavailableToolSourceKeepsTheInstalledApplicationLaunchable()
		{
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedPresent, canLaunch: true, sourceAvailable: false));
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.True(vm.ShowRun);
			Assert.Equal("Installed", vm.StatusText);
		}

		[AvaloniaFact]
		public void OwnerRemovalSendsTheConfirmedSnapshotAndManagementLinkCoversOwnersWithoutAnUninstaller()
		{
			ToolOwnedToolInfo owned = Owned(s_ownedPresent, canRemove: true, canLaunch: true, managementUrl: "https://example.com/manage");
			FakeCatalogItem item = CreateToolOwnedItem(owned);
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.True(vm.ShowOwnerRemove);
			Assert.True(vm.ShowManage);
			AssertNoManagedActions(vm);

			Assert.True(vm.RequestOwnerOperation(owned, ExternalToolOperationKind.Remove));
			Assert.Equal((ExternalToolOperationKind.Remove, "rev-1", (Guid?)null, true, (string?)"snapshot-1"), Assert.Single(item.OwnerRequests));
			Assert.Equal(0, item.UninstallCalls);

			item.ToolOwned = owned with { CanRemove = false };
			item.RaiseChanged();
			Assert.False(vm.ShowOwnerRemove);
			Assert.True(vm.ShowManage);
		}

		[AvaloniaFact]
		public void RejectedOwnerRequestIsReportedSoTheUserIsNotLeftWithoutFeedback()
		{
			ToolOwnedToolInfo owned = Owned(s_ownedPresent, canRemove: true, canLaunch: true);
			FakeCatalogItem item = CreateToolOwnedItem(owned);
			item.OwnerRequestResult = Task.FromResult(false);
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.False(vm.RequestOwnerOperation(owned, ExternalToolOperationKind.Remove));
		}

		[AvaloniaFact]
		public void ManagedCardKeepsItsOwnLabelsAndHidesOwnerActions()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			using ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.Equal("Install", vm.InstallActionTooltip);
			Assert.False(vm.ShowOwnerRetryInstall);
			Assert.False(vm.ShowOwnerRemove);
			Assert.False(vm.ShowManage);
			Assert.False(vm.ShowRefreshStatus);
			Assert.False(vm.ShowStopWaiting);
		}

		static ToolsWindowItemViewModel CreateVm(FakeCatalogItem item)
			=> CreateVm(item, new FakeCatalog());

		static ToolsWindowItemViewModel CreateVm(FakeCatalogItem item, IToolCatalog catalog, ManagedToolInstallDialogDelegate? showInstallDialog = null)
			=> new ToolsWindowItemViewModel(item, catalog, showInstallDialog);

		static void AssertProfileLoadingText(string prefix, string actual)
		{
			string decimalSeparator = Regex.Escape(CultureInfo.CurrentCulture.NumberFormat.NumberDecimalSeparator);
			Assert.Matches($"^{Regex.Escape(prefix)}\\(\\d+{decimalSeparator}\\ds\\)$", actual);
		}

		static CurrentToolDeploymentInfo MakeCurrent(ToolConfig config)
			=> new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				"1.0",
				new DirectoryReference(Path.GetTempPath()),
				config);

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task RecoveryBadgeRoutesToSafeActionAndRestoresNormalActions(bool retrySaving)
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.LifecycleError = "Storage unavailable.";
			item.CanRetrySaving = retrySaving;
			item.CanRecheckLocation = !retrySaving;
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.Equal(retrySaving ? "Retry saving" : "Recheck location", viewModel.StatusText);
			Assert.Equal(item.LifecycleError, viewModel.Status);
			Assert.True(viewModel.IsStatusBadgeClickable);
			Assert.False(viewModel.CanInstall);
			Assert.False(viewModel.ShowRemove);
			await viewModel.StatusBadgeCommandAsync();
			Assert.Equal(retrySaving ? 1 : 0, item.RetrySavingCalls);
			Assert.Equal(retrySaving ? 0 : 1, item.RecheckLocationCalls);
			Assert.Equal(0, item.InstallCalls);
			Assert.Equal(0, item.UninstallCalls);
			item.LifecycleError = null;
			item.CanRetrySaving = false;
			item.CanRecheckLocation = false;
			item.RaiseChanged();
			Assert.True(viewModel.CanInstall);
			Assert.False(viewModel.ShowRetrySaving);
			Assert.False(viewModel.ShowRecheckLocation);
		}
		[AvaloniaFact]
		public async Task FreshManagedInstallPassesDialogRequestToCatalogItem()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			ManagedToolInstallRequest expected = new ManagedToolInstallRequest(Path.Combine(Path.GetTempPath(), "managed-tools"));
			using ToolsWindowItemViewModel viewModel = CreateVm(item, new FakeCatalog(), _ => Task.FromResult<ManagedToolInstallRequest?>(expected));

			await viewModel.AddAsync();

			Assert.Equal(expected, item.InstallRequest);
			Assert.Equal(1, item.InstallCalls);
		}

		[AvaloniaFact]
		public async Task CancelledDialogQueuesNothing()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			using ToolsWindowItemViewModel viewModel = CreateVm(item, new FakeCatalog(), _ => Task.FromResult<ManagedToolInstallRequest?>(null));

			await viewModel.AddAsync();

			Assert.Equal(0, item.InstallCalls);
			Assert.Null(item.Pending);
		}

		[AvaloniaFact]
		public async Task MissingDialogDelegateUsesDefaultInstallEntryPoint()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			await viewModel.AddAsync();

			Assert.Equal(1, item.InstallCalls);
			Assert.Null(item.InstallRequest);
		}

		[AvaloniaFact]
		public async Task UgsInstallNeverCallsManagedLocationDialog()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.UnrealGameSync);
			bool dialogCalled = false;
			using ToolsWindowItemViewModel viewModel = CreateVm(item, new FakeCatalog(), _ =>
			{
				dialogCalled = true;
				return Task.FromResult<ManagedToolInstallRequest?>(null);
			});

			await viewModel.AddAsync();

			Assert.False(dialogCalled);
			Assert.Equal(1, item.InstallCalls);
			Assert.Null(item.InstallRequest);
		}

		[AvaloniaFact]
		public async Task UpdateNeverPromptsAndUsesExistingInstallEntryPoint()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.Current = MakeCurrent(new ToolConfig());
			bool dialogCalled = false;
			using ToolsWindowItemViewModel viewModel = CreateVm(item, new FakeCatalog(), _ =>
			{
				dialogCalled = true;
				return Task.FromResult<ManagedToolInstallRequest?>(null);
			});

			await viewModel.UpdateAsync();

			Assert.False(dialogCalled);
			Assert.Equal(1, item.InstallCalls);
			Assert.Null(item.InstallRequest);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FixedHostUpdateUsesAndAwaitsItsConfirmedOwnerDialog(bool accepted)
		{
			ExternalToolObservation observation = s_ownedPresent with { LatestVersion = "4.0", LastSuccessfulUpdateCheck = DateTimeOffset.UtcNow };
			FakeCatalogItem item = CreateToolOwnedItem(Owned(observation) with { RequiresInstallPlan = true, SupportsUpdate = true, CanUpdate = true });
			item.IsInstallReady = false;
			TaskCompletionSource<bool> confirmation = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, new FakeCatalog(),
				showHostInstallDialog: (confirmedItem, isUpdate) =>
				{
					Assert.Same(item, confirmedItem);
					Assert.True(isUpdate);
					return confirmation.Task;
				});
			Assert.True(viewModel.ShowUpdate);
			Assert.True(viewModel.CanInstall);
			Assert.Equal(ToolItemCategory.UpdateAvailable, viewModel.Category);
			Assert.Equal("Update", viewModel.StatusText);
			Assert.Equal("3.1 \u2192 4.0", viewModel.VersionText);
			Assert.DoesNotContain("Waiting for the tool source", viewModel.GridTooltip, StringComparison.Ordinal);
			Task<bool> request = viewModel.UpdateAsync();
			Assert.False(request.IsCompleted);
			Assert.Equal(0, item.InstallCalls);
			confirmation.SetResult(accepted);
			Assert.Equal(accepted, await request);
			Assert.Equal(0, item.InstallCalls);
		}

		[AvaloniaFact]
		public async Task FixedHostUpdateUsesAnExactSourceOfferWithoutInventingAReleaseVersion()
		{
			ExternalToolObservation observation = s_ownedPresent with { OwnerUpdateAvailable = true, LastSuccessfulUpdateCheck = DateTimeOffset.UtcNow };
			FakeCatalogItem item = CreateToolOwnedItem(Owned(observation) with { RequiresInstallPlan = true, SupportsUpdate = true, CanUpdate = true });
			int confirmations = 0;
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, new FakeCatalog(),
				showHostInstallDialog: (confirmedItem, isUpdate) =>
				{
					Assert.Same(item, confirmedItem);
					Assert.True(isUpdate);
					confirmations++;
					return Task.FromResult(true);
				});
			Assert.True(viewModel.ShowUpdate);
			Assert.True(viewModel.CanInstall);
			Assert.Equal(ToolItemCategory.UpdateAvailable, viewModel.Category);
			Assert.Equal("3.1", viewModel.VersionText);
			Assert.True(await viewModel.UpdateAsync());
			Assert.Equal(1, confirmations);
			Assert.Equal(0, item.InstallCalls);
		}

		[AvaloniaFact]
		public void OwnerUpdateProgressUsesTheUpdateLabel()
		{
			FakeCatalogItem item = CreateToolOwnedItem(Owned(s_ownedPresent,
				OwnerOperation(ExternalToolOperationStatus.Running, ExternalToolOperationKind.Update), processRunning: true));
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.Equal("Updating...", viewModel.StatusText);
			Assert.True(viewModel.IsBusy);
			Assert.False(viewModel.CanInstall);
		}

		[AvaloniaTheory]
		[InlineData(ExternalToolOperationStatus.Failed, "4.0", false)]
		[InlineData(ExternalToolOperationStatus.Failed, "5.0", false)]
		[InlineData(ExternalToolOperationStatus.Unknown, "4.0", false)]
		[InlineData(ExternalToolOperationStatus.Unknown, "5.0", true)]
		public void FreshInstalledUpdateRestoresCurrentStatusAndRetainsTheAttempt(ExternalToolOperationStatus status, string installedVersion, bool newerUpdate)
		{
			ExternalToolOperation operation = OwnerOperation(status, ExternalToolOperationKind.Update) with { UpdateTarget = "4.0.0" };
			ToolOwnedToolInfo owned = Owned(s_ownedPresent, operation, canLaunch: true) with { SupportsUpdate = true };
			FakeCatalogItem item = CreateToolOwnedItem(owned);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.Equal(status == ExternalToolOperationStatus.Failed ? "Failed" : "Update not verified", viewModel.StatusText);

			item.ToolOwned = owned with
			{
				Observation = s_ownedPresent with { Version = installedVersion, LatestVersion = newerUpdate ? "6.0" : "4.0.0", LastSuccessfulObservation = operation.RequestedAt.AddMinutes(1) },
				CanUpdate = newerUpdate,
			};
			item.RaiseChanged();

			Assert.Equal(newerUpdate ? "Update" : "Installed", viewModel.StatusText);
			Assert.Equal(newerUpdate ? ToolItemCategory.UpdateAvailable : ToolItemCategory.Installed, viewModel.Category);
			Assert.Equal(newerUpdate, viewModel.ShowUpdate);
			Assert.True(viewModel.ShowRun);
			Assert.True(viewModel.ShowStatusLink);
			Assert.False(viewModel.ShowStatusText);
			Assert.Same(operation, item.ToolOwned.Operation);
		}

		[AvaloniaTheory]
		[InlineData("unchanged")]
		[InlineData("stale")]
		[InlineData("unknown")]
		[InlineData("missing-version")]
		[InlineData("unparseable-version")]
		[InlineData("missing-target")]
		[InlineData("older-observation")]
		[InlineData("unusable")]
		[InlineData("observation-error")]
		[InlineData("source-still-offers-update")]
		[InlineData("install")]
		[InlineData("remove")]
		public void UnresolvedOwnerAttemptKeepsItsFailureStatus(string scenario)
		{
			ExternalToolOperation operation = OwnerOperation(ExternalToolOperationStatus.Failed, ExternalToolOperationKind.Update) with { UpdateTarget = "4.0" };
			ExternalToolObservation observation = s_ownedPresent with { Version = "4.0", LastSuccessfulObservation = operation.RequestedAt.AddMinutes(1) };
			observation = scenario switch
			{
				"unchanged" => observation with { Version = "3.1" },
				"stale" => observation with { IsStale = true },
				"unknown" => observation with { Presence = ExternalToolPresence.Unknown },
				"missing-version" => observation with { Version = null },
				"unparseable-version" => observation with { Version = "unknown" },
				"older-observation" => observation with { LastSuccessfulObservation = operation.RequestedAt.AddMinutes(-1) },
				"observation-error" => observation with { Error = "The installation check failed." },
				"source-still-offers-update" => observation with { OwnerUpdateAvailable = true },
				_ => observation,
			};
			operation = scenario switch
			{
				"missing-target" => operation with { UpdateTarget = null },
				"install" => operation with { Kind = ExternalToolOperationKind.Install },
				"remove" => operation with { Kind = ExternalToolOperationKind.Remove },
				_ => operation,
			};
			FakeCatalogItem item = CreateToolOwnedItem(Owned(observation, operation, canLaunch: scenario != "unusable") with { SupportsUpdate = true });
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal("Failed", viewModel.StatusText);
			Assert.Equal(operation.Message, viewModel.Status);
			Assert.True(viewModel.ShowStatusLink);
			Assert.Same(operation, item.ToolOwned!.Operation);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void RegisteredPackageShowsTheApplicationVersionWithoutComparingDifferentVersionSchemes(bool hasApplicationVersion)
		{
			string? applicationVersion = hasApplicationVersion ? "26.1027.30824" : null;
			ExternalHostInstallation installation = new ExternalHostInstallation("package", @"C:\Apps\ChatGPT.exe", "Windows registered package", "OpenAI.Codex", "26.1027.3384.0")
			{
				ApplicationVersion = applicationVersion,
			};
			ExternalToolObservation observation = s_ownedPresent with
			{
				Version = installation.Version,
				ApplicationVersion = applicationVersion,
				LatestVersion = "26.1027.6604.0",
				Installations = new[] { installation },
				SelectedInstallationId = installation.Id,
			};
			FakeCatalogItem item = CreateToolOwnedItem(Owned(observation, canLaunch: true) with { RequiresInstallPlan = true, SupportsUpdate = true, CanUpdate = true });
			item.IsInstallReady = false;
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal(applicationVersion ?? "Installed version unknown", viewModel.VersionText);
			Assert.Contains("Installed package version: 26.1027.3384.0", viewModel.VersionTooltip, StringComparison.Ordinal);
			Assert.Contains("Available package version: 26.1027.6604.0", viewModel.VersionTooltip, StringComparison.Ordinal);
			Assert.Equal("26.1027.3384.0", observation.Version);
			Assert.True(observation.HasUpdate);
			Assert.True(viewModel.ShowUpdate);
			Assert.True(viewModel.ShowRun);
			Assert.Equal(ToolItemCategory.UpdateAvailable, viewModel.Category);
			string saved = System.Text.Json.JsonSerializer.Serialize(observation);
			ExternalToolObservation restored = Assert.IsType<ExternalToolObservation>(System.Text.Json.JsonSerializer.Deserialize<ExternalToolObservation>(saved));
			Assert.Equal(applicationVersion, restored.DisplayVersion);
			Assert.Equal("26.1027.3384.0", restored.Version);
			Assert.True(restored.HasUpdate);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ActiveDeploymentBlocksInstallAndUpdateActions(bool isUpdate)
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.Current = isUpdate ? MakeCurrent(new ToolConfig()) : null;
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.True(viewModel.CanInstall);
			Assert.True(viewModel.IsStatusBadgeClickable);

			foreach (string message in new[] { "Preparing 2.0", "Updating to 2.0", "Running installer..." })
			{
				item.Pending = new PendingToolDeploymentInfo(false, message, item.Latest);
				item.RaiseChanged();

				Assert.True(viewModel.IsBusy);
				Assert.Equal(message, viewModel.StatusText);
				Assert.False(viewModel.CanInstall);
				Assert.False(viewModel.IsStatusBadgeClickable);
				Assert.False(viewModel.ShowSecondaryBadge);
				Assert.DoesNotContain("Connecting", viewModel.InstallActionTooltip, StringComparison.Ordinal);
				Assert.DoesNotContain("Waiting for the tool source", viewModel.GridTooltip, StringComparison.Ordinal);

				await viewModel.UpdateAsync();
				await viewModel.AddAsync();
				await viewModel.StatusBadgeCommandAsync();

				Assert.Equal(0, item.InstallCalls);
			}
		}

		[AvaloniaFact]
		public async Task FailedUpdateRestoresRetryAfterBusyState()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.Current = MakeCurrent(new ToolConfig());
			item.Pending = new PendingToolDeploymentInfo(false, "Preparing 2.0", item.Latest);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.False(viewModel.CanInstall);

			item.Pending = new PendingToolDeploymentInfo(true, "Installer failed.", item.Latest);
			item.RaiseChanged();

			Assert.False(viewModel.IsBusy);
			Assert.True(viewModel.CanInstall);
			Assert.True(viewModel.IsStatusBadgeClickable);
			Assert.Equal("Retry", viewModel.StatusText);
			Assert.Equal("Installer failed.", viewModel.InstallActionTooltip);

			await viewModel.StatusBadgeCommandAsync();

			Assert.Equal(1, item.InstallCalls);
		}

		[AvaloniaFact]
		public void SuccessfulUpdateClearsBusyStateAndRestoresInstalledActions()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.Current = MakeCurrent(new ToolConfig());
			item.Pending = new PendingToolDeploymentInfo(false, "Preparing 2.0", item.Latest);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.False(viewModel.ShowSecondaryBadge);

			item.Current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")),
				"2.0",
				new DirectoryReference(Path.GetTempPath()),
				new ToolConfig());
			item.Pending = null;
			item.RaiseChanged();

			Assert.False(viewModel.IsBusy);
			Assert.True(viewModel.CanInstall);
			Assert.False(viewModel.ShowUpdate);
			Assert.False(viewModel.IsStatusBadgeClickable);
			Assert.Equal("Installed", viewModel.StatusText);
			Assert.True(viewModel.ShowSecondaryBadge);
		}

		[AvaloniaFact]
		public async Task GitHubManagedArchiveSupportsRootSelection()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.GitHub);
			ManagedToolInstallRequest expected = new ManagedToolInstallRequest(Path.Combine(Path.GetTempPath(), "github-managed-tools"));
			using ToolsWindowItemViewModel viewModel = CreateVm(item, new FakeCatalog(), _ => Task.FromResult<ManagedToolInstallRequest?>(expected));

			await viewModel.AddAsync();

			Assert.Equal(expected, item.InstallRequest);
		}

		[AvaloniaFact]
		public async Task LocalToolDoesNotSupportManagedRootSelection()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.SupportsManagedRootSelection = false;
			bool dialogCalled = false;
			using ToolsWindowItemViewModel viewModel = CreateVm(item, new FakeCatalog(), _ =>
			{
				dialogCalled = true;
				return Task.FromResult<ManagedToolInstallRequest?>(null);
			});

			await viewModel.AddAsync();

			Assert.False(dialogCalled);
			Assert.Equal(1, item.InstallCalls);
		}

		[AvaloniaFact]
		public void LifecycleErrorDisablesRunOpenUpdateAndRemove()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.Current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				"1.0",
				null,
				new ToolConfig { RunCommand = new ToolCommand { FileName = "tool.exe" } });
			item.LifecycleError = "The managed tool location is unavailable.";
			item.Pending = new PendingToolDeploymentInfo(false, "The deployment state could not be saved.", item.Latest);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal(item.LifecycleError, viewModel.Status);
			Assert.Equal(item.LifecycleError, viewModel.StatusText);
			Assert.Equal(item.LifecycleError, viewModel.InstallActionTooltip);
			Assert.False(viewModel.IsBusy);
			Assert.False(viewModel.ShowRun);
			Assert.False(viewModel.ShowOpenFolder);
			Assert.False(viewModel.ShowUpdate);
			Assert.False(viewModel.ShowRemove);
			Assert.Equal("1.0", viewModel.VersionText);
		}

		[AvaloniaFact]
		public void InstalledMsiWithoutStagingDirectoryStillOffersRemove()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					"1.0",
					null,
					new ToolConfig()),
			};
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.True(viewModel.ShowRemove);
			Assert.False(viewModel.ShowRun);
			Assert.False(viewModel.ShowOpenFolder);
			Assert.False(viewModel.ShowUpdate);
		}

		[AvaloniaFact]
		public void UninstalledLifecycleErrorIsNotReportedAsMarketplaceConnection()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.LifecycleError = "The managed tool location is unavailable.";
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal(item.LifecycleError, viewModel.Status);
			Assert.DoesNotContain("Waiting for the tool source", viewModel.GridTooltip, StringComparison.Ordinal);
		}

		[AvaloniaFact]
		public void FailedStatusWithLogLinkShowsFailureTextAndLogAction()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.Horde);
			item.Pending = new PendingToolDeploymentInfo(true, "Installation failed.", item.Latest, ShowLogLink: true);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.True(viewModel.ShowStatusLink);
			Assert.True(viewModel.ShowStatusText);
		}

		[AvaloniaFact]
		public void FailedUninstallWithoutUsableCurrentCannotRetry()
		{
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				"1.0",
				null,
				new ToolConfig());
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = current,
				Pending = new PendingToolDeploymentInfo(true, "Uninstall failed.", current),
			};
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.False(viewModel.IsStatusBadgeClickable);
			Assert.Equal("Failed", viewModel.StatusText);
		}

		[AvaloniaFact]
		public void UnavailableDirectoryDoesNotResolveAnIcon()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					"1.0",
					null,
					new ToolConfig { Icon = "icon.png" }),
			};
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.False(viewModel.ShowIcon);
			Assert.True(viewModel.ShowInitialsAvatar);
		}

		[AvaloniaFact]
		public void LifecycleErrorDoesNotResolveLocalIconOrUseMarketplaceFallback()
		{
			string deploymentDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolsWindowItemViewModelTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(deploymentDirectory);
			try
			{
				File.WriteAllBytes(Path.Combine(deploymentDirectory, "icon.png"), s_marketplaceIcon);
				FakeCatalogItem item = new FakeCatalogItem
				{
					Current = new CurrentToolDeploymentInfo(
						new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
						"1.0",
						new DirectoryReference(deploymentDirectory),
						new ToolConfig { Icon = "icon.png" }),
					MarketplaceIcon = s_marketplaceIcon,
				};
				using ToolsWindowItemViewModel viewModel = CreateVm(item);

				Assert.True(viewModel.ShowIcon);
				Assert.Equal(0, viewModel.AvatarBackground.Color.A);

				item.LifecycleError = "The managed tool location is unavailable.";
				item.RaiseChanged();

				Assert.False(viewModel.ShowIcon);
				Assert.True(viewModel.ShowInitialsAvatar);
				Assert.Equal(255, viewModel.AvatarBackground.Color.A);
			}
			finally
			{
				try
				{
					Directory.Delete(deploymentDirectory, recursive: true);
				}
				catch (IOException)
				{
				}
				catch (UnauthorizedAccessException)
				{
				}
			}
		}

		[AvaloniaFact]
		public void ExternalToolUsesItsSourceDetailInsteadOfGitHubLabel()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Source = new ToolSourceInfo(ToolSourceKind.External, "Internal Catalog"),
			};

			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal("Internal Catalog", viewModel.SourceLabel);
			Assert.Equal("Internal Catalog", viewModel.SourceTooltip);
		}

		[AvaloniaFact]
		public void InstalledUnrealGameSyncToolExplainsOwnershipAndPotentialDuplicateInstallation()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.UnrealGameSync);
			item.Current = MakeCurrent(new ToolConfig());
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal("Managed by UGS", viewModel.SourceLabel);
			Assert.Equal("Installed and managed by UnrealGameSync. A separately installed Toolbox version may also appear.", viewModel.SourceTooltip);
		}

		[AvaloniaFact]
		public void InstalledUnrealGameSyncToolWithoutToolboxDirectoryStillOffersUpdate()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.UnrealGameSync);
			item.Current = new CurrentToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")), "1.0", null, new ToolConfig());
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.True(viewModel.ShowUpdate);
			Assert.False(viewModel.ShowRun);
			Assert.False(viewModel.ShowOpenFolder);
		}

		[AvaloniaFact]
		public void InstalledUnrealGameSyncToolNeverOffersLaunchOrSyntheticFolderActions()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.UnrealGameSync);
			item.Current = MakeCurrent(new ToolConfig
			{
				RunCommand = new ToolCommand { FileName = "Tool.exe", WorkspaceTool = true },
			});
			item.Profiles = new[]
			{
				new ToolLaunchProfile
				{
					Id = new ToolLaunchProfileId
					{
						DeploymentId = item.Current.Id,
					},
					Name = "First Profile",
					Command = new ToolCommand { FileName = "Tool.exe" },
				},
				new ToolLaunchProfile
				{
					Id = new ToolLaunchProfileId
					{
						DeploymentId = item.Current.Id,
					},
					Name = "Second Profile",
					Command = new ToolCommand { FileName = "Tool.exe" },
				},
			};
			FakeCatalog catalog = new FakeCatalog { IsLoadingWorkspaceProfiles = true };
			using ToolsWindowItemViewModel viewModel = CreateVm(item, catalog);

			Assert.False(viewModel.ShowRun);
			Assert.False(viewModel.ShowOpenFolder);
			Assert.False(viewModel.ShowAdditionalArguments);
			Assert.False(viewModel.ShowSecondaryBadge);
			Assert.False(viewModel.HasProfiles);
			Assert.False(viewModel.ShowProfileLoading);
			Assert.Empty(viewModel.Profiles);

			viewModel.Run();
			viewModel.OpenFolder();
			Assert.Equal(0, item.RunCalls);
			Assert.Equal(0, item.OpenDirectoryCalls);
		}

		[AvaloniaFact]
		public void AvailableUnrealGameSyncToolDoesNotClaimExistingOwnership()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.UnrealGameSync);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal("UGS", viewModel.SourceLabel);
			Assert.Equal("test source", viewModel.SourceTooltip);
		}

		[AvaloniaFact]
		public void UnrealGameSyncOwnershipIndicatorUpdatesWhenInstallationStateChanges()
		{
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.UnrealGameSync);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			item.Current = MakeCurrent(new ToolConfig());
			item.RaiseChanged();
			Assert.Equal("Managed by UGS", viewModel.SourceLabel);

			item.Current = null;
			item.RaiseChanged();
			Assert.Equal("UGS", viewModel.SourceLabel);
			Assert.Equal("test source", viewModel.SourceTooltip);
		}

		[AvaloniaFact]
		public void UninstalledToolUsesMarketplaceIconBeforeInstall()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				MarketplaceIcon = s_marketplaceIcon,
			};

			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.True(viewModel.ShowIcon);
			Assert.False(viewModel.ShowInitialsAvatar);
		}

		[AvaloniaFact]
		public void UninstalledToolUsesTransparentAvatarBackgroundWithMarketplaceIcon()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				MarketplaceIcon = s_marketplaceIcon,
			};

			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal(0, viewModel.AvatarBackground.Color.A);
		}

		[AvaloniaFact]
		public void ToolRowsDoNotShareThreadAffineBrushes()
		{
			FakeCatalogItem firstItem = new FakeCatalogItem
			{
				MarketplaceIcon = s_marketplaceIcon,
			};
			FakeCatalogItem secondItem = new FakeCatalogItem
			{
				MarketplaceIcon = s_marketplaceIcon,
			};

			using ToolsWindowItemViewModel firstViewModel = CreateVm(firstItem);
			using ToolsWindowItemViewModel secondViewModel = CreateVm(secondItem);

			Assert.NotSame(firstViewModel.AvatarBackground, secondViewModel.AvatarBackground);
			Assert.NotSame(firstViewModel.StatusBrush, secondViewModel.StatusBrush);
			Assert.NotSame(firstViewModel.SecondaryBadgeBrush, secondViewModel.SecondaryBadgeBrush);
		}

		[AvaloniaFact]
		public void OnItemChangedInstallingToolWithoutPackageIconHidesMarketplaceIcon()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				MarketplaceIcon = s_marketplaceIcon,
			};

			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.True(viewModel.ShowIcon);

			item.Current = MakeCurrent(new ToolConfig());
			item.RaiseChanged();

			Assert.False(viewModel.ShowIcon);
			Assert.True(viewModel.ShowInitialsAvatar);
			Assert.Equal(255, viewModel.AvatarBackground.Color.A);
		}

		[AvaloniaFact]
		public void OnItemChangedUninstallingToolWithoutPackageIconRestoresMarketplaceIcon()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig()),
				MarketplaceIcon = s_marketplaceIcon,
			};

			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.False(viewModel.ShowIcon);

			item.Current = null;
			item.RaiseChanged();

			Assert.True(viewModel.ShowIcon);
			Assert.False(viewModel.ShowInitialsAvatar);
			Assert.Equal(0, viewModel.AvatarBackground.Color.A);
		}

		[AvaloniaFact]
		public void ToolOwnedApplicationShowsItsExecutableIconOnlyOnceInstalled()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Only Windows executables carry an associated icon.");
			// Toolbox-shipped descriptors cannot reference an icon file, so the observed executable is the only icon source.
			FakeCatalogItem item = CreateToolOwnedItem(Owned(new ExternalToolObservation(ExternalToolPresence.Absent, Environment.ProcessPath, LastConfirmedPresence: ExternalToolPresence.Absent)));
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.False(viewModel.ShowIcon);
			Assert.True(viewModel.ShowInitialsAvatar);

			item.ToolOwned = Owned(new ExternalToolObservation(ExternalToolPresence.Present, Environment.ProcessPath, "1.0", LastConfirmedPresence: ExternalToolPresence.Present));
			item.RaiseChanged();

			Assert.True(viewModel.ShowIcon);
			Assert.False(viewModel.ShowInitialsAvatar);
			Assert.Equal(0, viewModel.AvatarBackground.Color.A);
		}

		// ---------- Derived display properties (Theory tables) ----------

		// DependencyNames serialized as a comma-separated string in [InlineData] because
		// attribute arguments must be compile-time constants and array initializers aren't.
		// Empty string maps to an empty list. Names containing CamelCase boundaries are
		// expanded by SplitCamelCase ("MyDepName" -> "My Dep Name").
		[AvaloniaTheory]
		[InlineData("",                    "",                              false)]
		[InlineData("Dep1",                "Requires: Dep1",                true)]
		[InlineData("Alpha,Beta,Gamma",    "Requires: Alpha, Beta, Gamma",  true)]
		[InlineData("MyDepName",           "Requires: My Dep Name",         true)]
		[InlineData("AlreadySpaced Name",  "Requires: AlreadySpaced Name",  true)] // SplitCamelCase no-ops on names that already contain a space
		public void DependencyTextDerivedFromDependencyNames(string namesCsv, string expectedText, bool expectedShow)
		{
			string[] names = String.IsNullOrEmpty(namesCsv) ? Array.Empty<string>() : namesCsv.Split(',');
			ToolsWindowItemViewModel vm = CreateVm(new FakeCatalogItem
			{
				DependencyNames = names,
			});

			Assert.Equal(expectedText, vm.DependencyText);
			Assert.Equal(expectedShow, vm.ShowDependencies);
		}

		// RequiredBy state drives both the explanatory text AND the CanRemove guard, so the
		// table also pins the cross-property contract: empty -> CanRemove=true with generic
		// tooltip, populated -> CanRemove=false with descriptive tooltip.
		[AvaloniaTheory]
		[InlineData("",        "",                       false, true,  "Remove")]
		[InlineData("Other",   "Required by: Other",     true,  false, "Required by Other")]
		[InlineData("A,B",     "Required by: A, B",      true,  false, "Required by A, B")]
		[InlineData("MyTool",  "Required by: My Tool",   true,  false, "Required by My Tool")]
		public void RequiredByDrivesTextShowAndRemoveState(
			string requirersCsv,
			string expectedText,
			bool expectedShow,
			bool expectedCanRemove,
			string expectedTooltip)
		{
			string[] requirers = String.IsNullOrEmpty(requirersCsv) ? Array.Empty<string>() : requirersCsv.Split(',');
			ToolsWindowItemViewModel vm = CreateVm(new FakeCatalogItem
			{
				RequiredByNames = requirers,
			});

			Assert.Equal(expectedText, vm.RequiredByText);
			Assert.Equal(expectedShow, vm.ShowRequiredBy);
			Assert.Equal(expectedCanRemove, vm.CanRemove);
			Assert.Equal(expectedTooltip, vm.RemoveTooltip);
		}

		[AvaloniaFact]
		public void RemoveNoOpWhenRequiredBySomethingElse()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				RequiredByNames = new[] { "Blocker" },
			};
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.CanRemove);

			vm.Remove();

			Assert.Equal(0, item.UninstallCalls);
		}

		[AvaloniaFact]
		public void RemoveCallsUninstallWhenAllowed()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.True(vm.CanRemove);

			vm.Remove();

			Assert.Equal(1, item.UninstallCalls);
		}

		[AvaloniaFact]
		public async Task CachedMarketplaceMetadataBlocksInstallUntilLiveRefresh()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0"),
				IsInstallReady = false,
			};
			ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.True(vm.ShowAdd);
			Assert.False(vm.CanInstall);
			Assert.False(vm.IsStatusBadgeClickable);
			Assert.Equal("Connecting...", vm.StatusText);
			await vm.AddAsync();
			Assert.Equal(0, item.InstallCalls);

			item.IsInstallReady = true;
			item.RaiseChanged();

			Assert.True(vm.CanInstall);
			Assert.True(vm.IsStatusBadgeClickable);
			Assert.Equal("Install", vm.StatusText);
			await vm.AddAsync();
			Assert.Equal(1, item.InstallCalls);
		}

		[AvaloniaFact]
		public async Task MarketplaceVerificationFailureStopsConnectingAndClearsAfterRefresh()
		{
			const string message = "Verification was interrupted. Contact Toolbox support with the logs.";
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.External);
			item.IsInstallReady = false;
			item.MarketplaceRefreshError = message;
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal("Verification failed", viewModel.StatusText);
			Assert.Equal(message, viewModel.Status);
			Assert.Equal(message, viewModel.StatusTooltip);
			Assert.Equal(message, viewModel.InstallActionTooltip);
			Assert.True(viewModel.ShowStatusText);
			Assert.False(viewModel.IsBusy);
			Assert.False(viewModel.CanInstall);
			await viewModel.AddAsync();
			Assert.Equal(0, item.InstallCalls);

			item.MarketplaceRefreshError = null;
			item.IsInstallReady = true;
			item.RaiseChanged();
			Assert.Equal("Install", viewModel.StatusText);
			Assert.False(viewModel.ShowStatusText);
			Assert.True(viewModel.CanInstall);
			await viewModel.AddAsync();
			Assert.Equal(1, item.InstallCalls);
		}

		[AvaloniaFact]
		public void MarketplaceVerificationFailurePreservesInstalledLaunchAndRemoval()
		{
			FakeCatalogItem item = CreateTerminalItem(helper: null);
			item.IsInstallReady = false;
			item.MarketplaceRefreshError = "Verification needs recovery.";
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal("Verification failed", viewModel.StatusText);
			Assert.True(viewModel.ShowRun);
			Assert.True(viewModel.ShowRemove);
			Assert.True(viewModel.CanRemove);
			viewModel.Run();
			viewModel.Remove();
			Assert.Equal(1, item.RunCalls);
			Assert.Equal(1, item.UninstallCalls);
		}

		[AvaloniaTheory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task LatestVerificationGuidanceSurvivesAnOlderFailureAndLocalRetry(bool failedPending, bool locallyReady)
		{
			const string message = "The latest verification needs cache recovery.";
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.External);
			item.IsInstallReady = locallyReady;
			item.MarketplaceRefreshError = message;
			item.Pending = failedPending ? new PendingToolDeploymentInfo(true, "An older installation failed.", item.Latest) : null;
			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.Equal(failedPending ? message + Environment.NewLine + item.Pending!.Message : message, viewModel.Status);
			Assert.Equal(message, viewModel.StatusTooltip);
			Assert.Equal(message, viewModel.InstallActionTooltip);
			Assert.True(viewModel.ShowStatusText);
			Assert.False(viewModel.IsBusy);
			Assert.Equal(locallyReady, viewModel.CanInstall);
			Assert.Equal(locallyReady ? (failedPending ? "Retry" : "Install") : "Verification failed", viewModel.StatusText);
			await viewModel.AddAsync();
			Assert.Equal(locallyReady ? 1 : 0, item.InstallCalls);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task VerificationFailureKeepsAnIndependentRemovalOrRepairRetryAndBothFailureMessages(bool repair)
		{
			const string sourceMessage = "The latest verification needs cache recovery.";
			const string operationMessage = "Close the other installer before retrying.";
			FakeCatalogItem item = FakeCatalogItem.Available(ToolSourceKind.External);
			item.Current = MakeCurrent(new ToolConfig());
			item.IsInstallReady = false;
			item.CanRepair = repair;
			item.MarketplaceRefreshError = sourceMessage;
			item.Pending = new PendingToolDeploymentInfo(true, operationMessage, repair
				? new MsiRepairDeploymentInfo(item.Current.Id, item.Current.Version) : item.Current);
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.Equal("Retry", viewModel.StatusText);
			Assert.True(viewModel.IsStatusBadgeClickable);
			Assert.True(viewModel.ShowStatusText);
			Assert.False(viewModel.ShowStatusLink);
			Assert.Equal(sourceMessage + Environment.NewLine + operationMessage, viewModel.Status);
			Assert.Equal(sourceMessage, viewModel.StatusTooltip);
			Assert.Equal(sourceMessage, viewModel.InstallActionTooltip);
			await viewModel.StatusBadgeCommandAsync();
			Assert.Equal(repair ? 1 : 0, item.RepairCalls);
			Assert.Equal(repair ? 0 : 1, item.UninstallCalls);
			Assert.Equal(0, item.InstallCalls);
		}

		[AvaloniaFact]
		public void ObservedLatestVersionMarksSelfUpdatedToolInstalled()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig()),
				Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0"),
				ObservedVersion = "2.0",
			};

			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.False(viewModel.ShowUpdate);
			Assert.Equal("Installed", viewModel.StatusText);
			Assert.Equal("2.0", viewModel.VersionText);
		}

		[AvaloniaFact]
		public void MismatchedObservedVersionKeepsMarketplaceUpdateAvailable()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig()),
				Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0"),
				ObservedVersion = "2.0.0",
			};

			using ToolsWindowItemViewModel viewModel = CreateVm(item);

			Assert.True(viewModel.ShowUpdate);
			Assert.Equal("Update", viewModel.StatusText);
			Assert.Equal("2.0.0 \u2192 2.0", viewModel.VersionText);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void InstalledToolWithoutRunCommandOffersOpenFolder(bool hasSavedSelection)
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig()),
				HasSavedProfileSelection = hasSavedSelection
			};
			ToolsWindowItemViewModel vm = CreateVm(item);

			Assert.False(vm.ShowRun);
			Assert.False(vm.ShowPlay);
			Assert.True(vm.ShowOpenFolder);
			Assert.Contains("No launch command", vm.OpenFolderTooltip, StringComparison.Ordinal);

			vm.OpenFolder();

			Assert.Equal(1, item.OpenDirectoryCalls);
		}

		[AvaloniaFact]
		public void RemovingLaunchCommandRestoresFolderWithoutDiscardingSavedSelection()
		{
			ToolConfig launchConfig = new ToolConfig { RunCommand = new ToolCommand { FileName = "Tool.exe" } };
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(launchConfig),
				HasSavedProfileSelection = true
			};
			using ToolsWindowItemViewModel viewModel = CreateVm(item);
			Assert.True(viewModel.ShowPlay);
			Assert.False(viewModel.ShowRun);
			Assert.False(viewModel.ShowOpenFolder);

			item.Current = MakeCurrent(new ToolConfig());
			item.RaiseChanged();
			Assert.False(viewModel.ShowPlay);
			Assert.False(viewModel.ShowRun);
			Assert.True(viewModel.ShowOpenFolder);
			Assert.True(item.HasSavedProfileSelection);

			// Restoring launch support must still offer the unresolved saved-profile chooser.
			item.Current = MakeCurrent(launchConfig);
			item.RaiseChanged();
			Assert.True(viewModel.ShowPlay);
			Assert.False(viewModel.ShowRun);
			Assert.False(viewModel.ShowOpenFolder);
		}

		[AvaloniaTheory]
		[InlineData(".")]
		[InlineData(",")]
		public void WorkspaceToolShowsProfileLoadingUntilDiscoveryCompletes(string decimalSeparator)
		{
			using CultureScope cultureScope = new CultureScope(decimalSeparator);
			FakeCatalog catalog = new FakeCatalog
			{
				IsLoadingWorkspaceProfiles = true,
				WorkspaceProfileLoadingStartedAt = DateTimeOffset.UtcNow.AddSeconds(-2.2),
			};
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig
				{
					RunCommand = new ToolCommand { WorkspaceTool = true, FileName = "Tool.exe" },
				}),
			};

			using ToolsWindowItemViewModel vm = CreateVm(item, catalog);

			Assert.True(vm.ShowProfileLoading);
			Assert.True(vm.IsProfileRefreshing);
			AssertProfileLoadingText("Loading profiles...", vm.ProfileLoadingText);

			catalog.IsLoadingWorkspaceProfiles = false;
			catalog.RaiseProfileLoadingChanged();

			Assert.True(vm.ShowProfileLoading);
			Assert.False(vm.IsProfileRefreshing);
			Assert.True(vm.ShowWorkspaceSettings);
			Assert.Contains("No applicable profile", vm.ProfileLoadingText);
		}

		[AvaloniaFact]
		public void CachedWorkspaceProfilesShowRefreshStatus()
		{
			FakeCatalog catalog = new FakeCatalog
			{
				IsLoadingWorkspaceProfiles = true,
				WorkspaceProfileLoadingStartedAt = DateTimeOffset.UtcNow,
			};
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig
				{
					RunCommand = new ToolCommand { WorkspaceTool = true, FileName = "Tool.exe" },
				}),
				Profiles = new[]
				{
					new ToolLaunchProfile
					{
						Id = new ToolLaunchProfileId
						{
							DeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
						},
						Name = "Cached Profile",
						Command = new ToolCommand { FileName = "Tool.exe" },
					},
				},
			};

			using ToolsWindowItemViewModel vm = CreateVm(item, catalog);

			Assert.True(vm.ShowProfileLoading);
			Assert.True(vm.IsProfileRefreshing);
			AssertProfileLoadingText("Cached profiles, refreshing workspaces...", vm.ProfileLoadingText);
		}

		// A workspace template inside a profile array still marks the tool as waiting on workspace discovery
		[AvaloniaFact]
		public void MixedWorkspaceToolShowsRefreshStatusWhilePlainProfileIsAvailable()
		{
			FakeCatalog catalog = new FakeCatalog
			{
				IsLoadingWorkspaceProfiles = true,
				WorkspaceProfileLoadingStartedAt = DateTimeOffset.UtcNow,
			};
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig
				{
					RunCommand = new ToolCommand
					{
						Children = new List<ToolCommand>
						{
							new ToolCommand { Name = "Default", FileName = "Tool.exe" },
							new ToolCommand { Name = "$(DisplayName)", FileName = "Tool.exe", WorkspaceTool = true },
						},
					},
				}),
				Profiles = new[]
				{
					new ToolLaunchProfile
					{
						Id = new ToolLaunchProfileId
						{
							DeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
							ToolDefinedIndex = 0,
						},
						Name = "Default",
						Command = new ToolCommand { Name = "Default", FileName = "Tool.exe" },
					},
				},
			};

			using ToolsWindowItemViewModel vm = CreateVm(item, catalog);

			Assert.True(vm.ShowProfileLoading);
			Assert.True(vm.IsProfileRefreshing);
			Assert.False(vm.ShowWorkspaceSettings);
		}

		[AvaloniaFact]
		public void StaleCachedWorkspaceProfilesRemainVisibleAfterRefreshFailure()
		{
			FakeCatalog catalog = new FakeCatalog
			{
				HasStaleWorkspaceProfiles = true,
			};
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig
				{
					RunCommand = new ToolCommand { WorkspaceTool = true, FileName = "Tool.exe" },
				}),
				Profiles = new[]
				{
					new ToolLaunchProfile
					{
						Id = new ToolLaunchProfileId
						{
							DeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
						},
						Name = "Cached Profile",
						Command = new ToolCommand { FileName = "Tool.exe" },
					},
				},
			};

			using ToolsWindowItemViewModel vm = CreateVm(item, catalog);

			Assert.True(vm.ShowProfileLoading);
			Assert.False(vm.IsProfileRefreshing);
			Assert.Equal("Using cached profiles (refresh incomplete)", vm.ProfileLoadingText);
		}

		// ---------- OnItemChanged re-derivation tests ----------
		// The VM subscribes to _item.OnItemChanged in its ctor and calls UpdateFromModel on
		// every fire. A regression where it stops listening would silently freeze the UI
		// at the catalog state at construction time. These tests pin that contract.

		[AvaloniaFact]
		public void OnItemChangedAddingDependencyUpdatesDependencyText()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.ShowDependencies);
			Assert.Equal("Test description", vm.GridTooltip);

			item.DependencyNames = new[] { "NewDep" };
			item.RaiseChanged();

			Assert.Equal("Requires: New Dep", vm.DependencyText);
			Assert.True(vm.ShowDependencies);
			Assert.Equal("Test description" + Environment.NewLine + "Requires: New Dep", vm.GridTooltip);
		}

		[AvaloniaFact]
		public void OnItemChangedGainingRequirerBlocksRemove()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.True(vm.CanRemove);

			item.RequiredByNames = new[] { "Consumer" };
			item.RaiseChanged();

			Assert.False(vm.CanRemove);
			Assert.Equal("Required by Consumer", vm.RemoveTooltip);
			Assert.Equal("Test description" + Environment.NewLine + "Required by: Consumer", vm.GridTooltip);
		}

		[AvaloniaFact]
		public void OnItemChangedLosingRequirerRestoresRemove()
		{
			FakeCatalogItem item = new FakeCatalogItem
			{
				RequiredByNames = new[] { "Consumer" },
			};
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.CanRemove);

			item.RequiredByNames = Array.Empty<string>();
			item.RaiseChanged();

			Assert.True(vm.CanRemove);
			Assert.Equal("Remove", vm.RemoveTooltip);
			Assert.Equal("Test description", vm.GridTooltip);
		}

		[AvaloniaFact]
		public void DisposeUnsubscribesFromOnItemChangedLaterChangesAreIgnored()
		{
			FakeCatalogItem item = new FakeCatalogItem();
			ToolsWindowItemViewModel vm = CreateVm(item);
			Assert.False(vm.ShowDependencies);

			vm.Dispose();

			// Mutate after dispose. If the VM is still subscribed, this would update
			// DependencyText/ShowDependencies. The contract says it must not.
			item.DependencyNames = new[] { "PostDispose" };
			item.RaiseChanged();

			Assert.False(vm.ShowDependencies);
			Assert.Equal(String.Empty, vm.DependencyText);
		}

		[AvaloniaFact]
		public void QueuedProfileLoadingTickAfterDisposeDoesNotMutateText()
		{
			FakeCatalog catalog = new FakeCatalog
			{
				IsLoadingWorkspaceProfiles = true,
				WorkspaceProfileLoadingStartedAt = DateTimeOffset.UtcNow,
			};
			FakeCatalogItem item = new FakeCatalogItem
			{
				Current = MakeCurrent(new ToolConfig
				{
					RunCommand = new ToolCommand { WorkspaceTool = true, FileName = "Tool.exe" },
				}),
			};
			ToolsWindowItemViewModel vm = CreateVm(item, catalog);
			string originalText = vm.ProfileLoadingText;
			vm.Dispose();

			FieldInfo startedAtField = Assert.IsAssignableFrom<FieldInfo>(typeof(ToolsWindowItemViewModel).GetField("_profileLoadingStartedAt", BindingFlags.Instance | BindingFlags.NonPublic));
			startedAtField.SetValue(vm, DateTimeOffset.UtcNow.AddMinutes(-1.0));
			MethodInfo tickMethod = Assert.IsAssignableFrom<MethodInfo>(typeof(ToolsWindowItemViewModel).GetMethod("OnProfileLoadingTimerTick", BindingFlags.Instance | BindingFlags.NonPublic));
			tickMethod.Invoke(vm, new object?[] { null, EventArgs.Empty });

			Assert.Equal(originalText, vm.ProfileLoadingText);
		}
	}
}
