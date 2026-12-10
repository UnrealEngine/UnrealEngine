// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using CommunityToolkit.Mvvm.Input;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers catalog state, update behavior, dependency projection, workspace launch profiles,
	/// and the related view-model behavior.
	///
	/// Tests use direct catalog seams where possible and the background update pipeline where required.
	/// By default, the fixture clears <see cref="SynchronizationContext"/> so posted snapshot updates execute inline.
	/// Individual tests may install a custom context when they need to exercise deferred snapshot behavior.
	/// </summary>
	[Collection("Sentry")]
	public partial class ToolCatalogTests : IDisposable
	{
		readonly SynchronizationContext? _previousSyncContext;
		readonly DirectoryReference _tempRoot;
		readonly FileReference _configFile;
		readonly DirectoryReference _toolsDir;
		const string ManifestProductCode = "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF";
		const string PreviousManifestProductCode = "11111111-2222-4333-8444-555555555555";
		const string LegacyMsiProductCode = "22222222-2222-4222-8222-222222222222";
		const string TestSystemMsiExecPath = @"C:\Windows\System32\msiexec.exe";
		// Change rights for the well-known Null SID, which has no members and so cannot identify the test runner.
		const string OtherAccountChangeEntry = "(A;OICI;0x1301bf;;;S-1-0-0)";

		sealed class CapturingLogger<T> : ILogger<T>
		{
			public TaskCompletionSource<(Exception Exception, string Message)> WarningLogged { get; } = new TaskCompletionSource<(Exception Exception, string Message)>(TaskCreationOptions.RunContinuationsAsynchronously);

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning && exception != null)
				{
					WarningLogged.TrySetResult((exception, formatter(state, exception)));
				}
			}
		}

		sealed class EmptyUnrealGameSyncInterop : UnrealGameSyncInterop
		{
			public EmptyUnrealGameSyncInterop()
				: base(NullLogger<UnrealGameSyncInterop>.Instance)
			{
			}

			internal override Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
				=> Task.FromResult((0, String.Empty, String.Empty));
		}

		sealed class CapturingTelemetry(string sessionId) : IToolboxTelemetry
		{
			readonly object _lockObject = new object();
			readonly List<ToolboxTelemetryEvent> _events = new List<ToolboxTelemetryEvent>();

			public string SessionId { get; } = sessionId;
			public IReadOnlyList<ToolboxTelemetryEvent> Events
			{
				get
				{
					lock (_lockObject)
					{
						return _events.ToArray();
					}
				}
			}

			public void Record(ToolboxTelemetryEvent telemetryEvent)
			{
				lock (_lockObject)
				{
					_events.Add(telemetryEvent);
				}
			}

			public Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken)
				=> Task.CompletedTask;

			public ValueTask DisposeAsync()
				=> ValueTask.CompletedTask;
		}

		sealed class MigrationUgsCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; init; }
			public string Name { get; init; } = String.Empty;
			public string Description { get; init; } = String.Empty;
			public ToolDeploymentInfo? Latest { get; init; }
			public bool IsInstallReady { get; init; } = true;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public PendingToolDeploymentInfo? Pending { get; init; }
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
			public void Uninstall()
			{
				UninstallCalls++;
				Current = null;
				OnItemChanged?.Invoke();
			}
			public void Run() { }
			public void OpenDirectory() { }
		}

		public ToolCatalogTests()
		{
			_previousSyncContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			_tempRoot = new DirectoryReference(Path.Combine(TestDirectories.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolCatalogTests), Guid.NewGuid().ToString("N")));
			_configFile = FileReference.Combine(_tempRoot, "Tools.json");
			_toolsDir = DirectoryReference.Combine(_tempRoot, "Tools");
		}

		public void Dispose()
		{
			SynchronizationContext.SetSynchronizationContext(_previousSyncContext);
			if (DirectoryReference.Exists(_tempRoot))
			{
				Directory.Delete(_tempRoot.FullName, recursive: true);
			}
		}

		ToolCatalog CreateCatalog(params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			// These fixtures do not launch tool processes, so host process enumeration is unrelated to their contracts.
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, toolProcessIdProbe: _ => null);
		}

		UnrealGameSyncMarketplace CreateUnrealGameSyncMarketplace()
			=> new UnrealGameSyncMarketplace(
				new UnrealGameSyncMarketplaceDeploySettings(),
				new EmptyUnrealGameSyncInterop(),
				FileReference.Combine(_tempRoot, "UnrealGameSyncMarketplace.json"),
				NullLogger<UnrealGameSyncMarketplace>.Instance);

		ToolCatalog CreateCatalog(IToolboxTelemetry telemetry, params IToolMarketplace[] marketplaces)
			=> CreateCatalog(telemetry, null, marketplaces);

		ToolCatalog CreateCatalog(IToolboxTelemetry telemetry, ToolboxSentry? sentry, params IToolMarketplace[] marketplaces)
		{
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, sentry: sentry, toolProcessIdProbe: _ => null);
		}

		ToolCatalog CreateCatalog(IProcessRunner processRunner, params IToolMarketplace[] marketplaces)
			=> CreateCatalogWithUgsVerifier(processRunner, (_, _) => Task.CompletedTask, marketplaces);

		ToolCatalog CreateCatalogWithUgsVerifier(IProcessRunner processRunner, Func<CurrentToolDeploymentInfo, CancellationToken, Task>? verifier, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, processRunner: processRunner, ugsUninstallVerifier: verifier, toolProcessIdProbe: _ => null);
		}

		static IReadOnlyList<ToolboxTelemetryEvent> GetCompletionEvents(CapturingTelemetry telemetry)
			=> telemetry.Events.Where(x => x.EventName == ToolboxTelemetryEventNames.ToolInstallCompleted || x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted).ToArray();

		static ToolboxTelemetryEvent GetCompletionEvent(CapturingTelemetry telemetry, ToolDeploymentId deploymentId)
			=> Assert.Single(GetCompletionEvents(telemetry).Where(x => String.Equals(x.Properties["deploymentId"] as string, deploymentId.ToString(), StringComparison.Ordinal)));

		static void AssertUsesCustomManagedRoot(ToolboxTelemetryEvent telemetryEvent, bool expected)
		{
			Assert.True(telemetryEvent.Properties.TryGetValue("usesCustomManagedRoot", out object? value));
			Assert.Equal(expected, Assert.IsType<bool>(value));
		}

		ToolCatalog CreateCatalog(Action requestCleanup, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, requestCleanup, toolProcessIdProbe: _ => null);
		}

		ToolCatalog CreateCatalogWithContexts(IProjectContextService projectContextService, params IToolMarketplace[] marketplaces)
			=> CreateCatalogWithContexts(projectContextService, NullToolLaunchSettingsService.Instance, marketplaces);

		ToolCatalog CreateCatalogWithContexts(IProjectContextService projectContextService, IToolLaunchSettingsService launchSettingsService, params IToolMarketplace[] marketplaces)
			=> CreateCatalogWithContexts(projectContextService, launchSettingsService, new WorkspaceProfileGenerator(), marketplaces);

		ToolCatalog CreateCatalogWithContexts(IProjectContextService projectContextService, IToolLaunchSettingsService launchSettingsService, IWorkspaceProfileGenerator profileGenerator, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry, builder, launchSettingsService, projectContextService, profileGenerator, _configFile, _toolsDir, toolProcessIdProbe: _ => null);
		}

		DirectoryReference WriteInstalledState(ToolId toolId, ToolDeploymentId deploymentId, string? msiProductId = null)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Sample Tool",
						description = "Test tool",
						msiProductId,
						current = new { id = deploymentId.ToString(), version = "1.0.1" },
						isPinned = true,
					}
				}
			});
			FileReference.WriteAllText(_configFile, state);
			return DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString());
		}

		record class PersistedToolState(
			ToolId ToolId,
			ToolDeploymentId DeploymentId,
			string? CurrentMsiProductCode = null,
			string? CurrentMsiUpgradeCode = null,
			MsiInstallContext? CurrentMsiInstallContext = null,
			string? CurrentMsiUserSid = null,
			bool? CurrentMsiManualInstall = null,
			bool? CurrentMsiRequiresElevation = null,
			bool IsPinned = false,
			bool IncludeCurrent = true,
			string? ManagedToolsRoot = null,
			string? MsiProductId = null,
			ToolSourceKind SourceKind = ToolSourceKind.Horde,
			string SourceDetail = "Horde",
			bool? CurrentMsiIsManifest = null);

		DirectoryReference WriteState(params PersistedToolState[] persistedItems)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			List<object> items = new List<object>();
			foreach (PersistedToolState persistedItem in persistedItems)
			{
				object? current = persistedItem.IncludeCurrent
					? new
					{
						id = persistedItem.DeploymentId.ToString(),
						version = "1.0.1",
					}
					: null;
				items.Add(new
				{
					id = persistedItem.ToolId.ToString(),
					name = persistedItem.ToolId.ToString(),
					description = "Test tool",
					msiProductId = persistedItem.MsiProductId,
					current,
					currentMsiProductCode = persistedItem.CurrentMsiProductCode,
					currentMsiIsManifest = persistedItem.CurrentMsiIsManifest,
					currentMsiUpgradeCode = persistedItem.CurrentMsiUpgradeCode,
					currentMsiInstallContext = persistedItem.CurrentMsiInstallContext,
					currentMsiUserSid = persistedItem.CurrentMsiUserSid,
					currentMsiManualInstall = persistedItem.CurrentMsiManualInstall,
					currentMsiRequiresElevation = persistedItem.CurrentMsiRequiresElevation,
					managedToolsRoot = persistedItem.ManagedToolsRoot,
					sourceKind = persistedItem.SourceKind,
					sourceDetail = persistedItem.SourceDetail,
					isPinned = persistedItem.IsPinned,
				});
			}

			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new { autoUpdate = false, items }));
			return DirectoryReference.Combine(_toolsDir, persistedItems[0].ToolId.ToString(), persistedItems[0].DeploymentId.ToString());
		}

		DirectoryReference CreateManagedStagingDirectory(ToolId toolId, ToolDeploymentId deploymentId)
		{
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), "{}");
			return deploymentDirectory;
		}

		static void CreateDirectorySymbolicLinkOrSkip(string path, string target)
		{
			bool created = false;
			try
			{
				Directory.CreateSymbolicLink(path, target);
				created = true;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
			}
			Assert.SkipUnless(created, "The current user cannot create directory symbolic links.");
		}

		static async Task SaveStateAsync(ToolCatalog catalog)
		{
			MethodInfo saveStateMethod = typeof(ToolCatalog).GetMethod("SaveStateAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task saveTask = Assert.IsAssignableFrom<Task>(saveStateMethod.Invoke(catalog, new object[] { CancellationToken.None }));
			await saveTask;
		}

		static async Task<MsiProcessResult> InvokeMsiCommandRunnerAsync(ToolCatalog catalog, ProcessStartInfo startInfo)
		{
			MethodInfo runMsiCommandMethod = typeof(ToolCatalog).GetMethod("RunMsiCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task<MsiProcessResult> resultTask = Assert.IsAssignableFrom<Task<MsiProcessResult>>(runMsiCommandMethod.Invoke(catalog, new object[] { "test", startInfo, CancellationToken.None }));
			return await resultTask;
		}

		ToolCatalog CreateCatalogWithStateWriter(CatalogStateWriter stateWriter, Action? requestCleanup = null, ILogger<ToolCatalog>? logger = null, IProcessRunner? processRunner = null, ToolboxSentry? sentry = null)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				logger ?? NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				requestCleanup: requestCleanup,
				stateWriter: stateWriter,
				processRunner: processRunner, sentry: sentry, ugsUninstallVerifier: processRunner == null ? null : (_, _) => Task.CompletedTask, toolProcessIdProbe: _ => null);
		}

		ToolCatalog CreateCatalogWithMsiSeams(
			MsiCommandRunner msiCommandRunner,
			MsiPackageProductCodeReader msiPackageProductCodeReader,
			MsiProductRegistrationQuery msiProductRegistrationQuery,
			MsiWindowsPredicate isWindows,
			MsiExecutablePathResolver msiExecutablePath,
			Action? requestCleanup = null,
			CatalogStateWriter? stateWriter = null,
			MsiPackageIdentityReader? msiPackageIdentityReader = null,
			MsiProductResolver? msiProductResolver = null,
			MsiProductVersionReader? msiProductVersionReader = null,
			ManagedToolRootProbe? managedToolRootProbe = null,
			ManagedToolPathProbe? managedToolPathProbe = null,
			IToolboxTelemetry? telemetry = null, ToolboxSentry? sentry = null, IProcessRunner? processRunner = null, ILogger<ToolCatalog>? logger = null,
			ToolProcessIdProbe? toolProcessIdProbe = null)
		{
			IToolboxTelemetry telemetrySink = telemetry ?? new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetrySink.SessionId, "unknown", "unknown");
			return new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				logger ?? NullLogger<ToolCatalog>.Instance,
				telemetrySink,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				requestCleanup: requestCleanup,
				stateWriter: stateWriter,
				msiCommandRunner: msiCommandRunner,
				msiPackageProductCodeReader: msiPackageProductCodeReader,
				msiPackageIdentityReader: msiPackageIdentityReader,
				msiProductRegistrationQuery: msiProductRegistrationQuery,
				msiProductResolver: msiProductResolver,
				msiProductVersionReader: msiProductVersionReader,
				isWindows: isWindows,
				msiExecutablePath: msiExecutablePath,
				managedToolRootProbe: managedToolRootProbe,
				managedToolPathProbe: managedToolPathProbe, sentry: sentry, processRunner: processRunner, toolProcessIdProbe: toolProcessIdProbe ?? (_ => null));
		}

		ToolCatalog CreateCatalogWithManagedToolProbes(ManagedToolRootProbe rootProbe, ManagedToolPathProbe pathProbe, DirectoryReference? toolsDir = null)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				toolsDir ?? _toolsDir,
				managedToolRootProbe: rootProbe,
				managedToolPathProbe: pathProbe, toolProcessIdProbe: _ => null);
		}

		static void InterlockedMax(ref int location, int value)
		{
			int current;
			do
			{
				current = Volatile.Read(ref location);
				if (current >= value)
				{
					return;
				}
			}
			while (Interlocked.CompareExchange(ref location, value, current) != current);
		}

		static object? GetDeploymentTaskOrNull(ToolCatalog catalog, ToolId toolId)
		{
			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object? items = itemsField.GetValue(catalog);
			Assert.NotNull(items);
			object? item = items!.GetType().GetProperty("Item")?.GetValue(items, new object[] { toolId });
			Assert.NotNull(item);
			FieldInfo deploymentTaskField = item.GetType().GetField("_deploymentTask", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!;
			return deploymentTaskField.GetValue(item);
		}

		static object GetDeploymentTask(ToolCatalog catalog, ToolId toolId)
		{
			object? deploymentTask = GetDeploymentTaskOrNull(catalog, toolId);
			Assert.NotNull(deploymentTask);
			return deploymentTask!;
		}

		static void SetWorkerPendingWithoutUpdatingMainThread(ToolCatalog catalog, ToolId toolId, PendingToolDeploymentInfo pending)
		{
			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object? items = itemsField.GetValue(catalog);
			Assert.NotNull(items);
			object? item = items!.GetType().GetProperty("Item")!.GetValue(items, new object[] { toolId });
			Assert.NotNull(item);
			FieldInfo stateField = item!.GetType().GetField("_state", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!;
			object? state = stateField.GetValue(item);
			Assert.NotNull(state);
			Type stateType = state!.GetType();
			ConstructorInfo constructor = stateType.GetConstructors(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)
				.Single(candidate => candidate.GetParameters().Any(parameter => String.Equals(parameter.Name, "Pending", StringComparison.OrdinalIgnoreCase)));
			ParameterInfo[] parameters = constructor.GetParameters();
			object?[] arguments = new object?[parameters.Length];
			for (int index = 0; index < parameters.Length; index++)
			{
				ParameterInfo parameter = parameters[index];
				if (String.Equals(parameter.Name, "Pending", StringComparison.OrdinalIgnoreCase))
				{
					arguments[index] = pending;
				}
				else
				{
					PropertyInfo property = stateType.GetProperty(parameter.Name!, BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.IgnoreCase)!;
					arguments[index] = property.GetValue(state);
				}
			}
			stateField.SetValue(item, constructor.Invoke(arguments));
		}

		static async Task WaitForDeploymentTaskAsync(object deploymentTask)
		{
			FieldInfo taskField = deploymentTask.GetType().GetField("_task", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task task = Assert.IsAssignableFrom<Task>(taskField.GetValue(deploymentTask));
			await task.WaitAsync(TimeSpan.FromSeconds(30));
		}

		static bool GetDeploymentTaskIsCompleted(object deploymentTask)
		{
			PropertyInfo isCompletedProperty = deploymentTask.GetType().GetProperty("IsCompleted", BindingFlags.Instance | BindingFlags.Public)!;
			return Assert.IsType<bool>(isCompletedProperty.GetValue(deploymentTask));
		}

		static object? GetDeploymentTaskCancellationSource(object deploymentTask)
		{
			FieldInfo cancellationSourceField = deploymentTask.GetType().GetField("_cancellationSource", BindingFlags.Instance | BindingFlags.NonPublic)!;
			return cancellationSourceField.GetValue(deploymentTask);
		}

		CurrentToolDeploymentInfo MakeCurrent(string version = "1.0", ToolConfig? config = null)
		{
			DirectoryReference currentDir = DirectoryReference.Combine(_tempRoot, "Current");
			DirectoryReference.CreateDirectory(currentDir);
			return new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				version,
				currentDir,
				config ?? new ToolConfig());
		}

		static FileReference WriteManifestMsi(DirectoryInfo toolDirectory, string manifestName, string packageRelativePath, string productCode, bool manualInstall = false, bool requiresElevation = false, bool hidden = false, string? upgradeCode = null, bool windowsMsiProductVersion = false)
		{
			string packagePath = Path.Combine(toolDirectory.FullName, packageRelativePath.Replace('/', Path.DirectorySeparatorChar));
			string packageDirectory = Path.GetDirectoryName(packagePath) ?? throw new InvalidOperationException("The test MSI package path must have a directory.");
			Directory.CreateDirectory(packageDirectory);
			File.WriteAllBytes(packagePath, Array.Empty<byte>());

			Dictionary<string, object> installer = new Dictionary<string, object>
			{
				["type"] = "msi",
				["path"] = packageRelativePath,
				["productCode"] = productCode,
			};
			if (upgradeCode != null)
			{
				installer["upgradeCode"] = upgradeCode;
			}

			string manifest = JsonSerializer.Serialize(new
			{
				manualInstall,
				requiresElevation,
				hidden,
				installer,
				installedVersion = windowsMsiProductVersion ? new
				{
					windowsMsiProductVersion = true,
				} : null,
				runCommand = new
				{
					fileName = "Tool.exe",
				},
			});
			File.WriteAllText(Path.Combine(toolDirectory.FullName, manifestName), manifest);
			return new FileReference(packagePath);
		}

		/// <summary>
		/// Applies marketplace tools and flushes the main-thread snapshot synchronously.
		/// </summary>
		static void ApplyAndFlush(ToolCatalog catalog, params MarketplaceTool[] tools)
		{
			catalog.SetMarketplaceTools(tools);
			catalog.UpdateMainThread();
		}

		static async Task WaitForProfilesAsync(ToolCatalog catalog, IToolProfileCatalogItem item, int expectedCount)
		{
			TaskCompletionSource profilesReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Action onItemChanged = () =>
			{
				if (item.GetProfiles().Count == expectedCount)
				{
					profilesReady.TrySetResult();
				}
			};

			item.OnItemChanged += onItemChanged;
			try
			{
				catalog.UpdateMainThread();
				onItemChanged();
				await profilesReady.Task.WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				item.OnItemChanged -= onItemChanged;
			}
		}

		static Task GetProjectContextRefreshTask(ToolCatalog catalog)
		{
			FieldInfo refreshTaskField = typeof(ToolCatalog).GetField("_projectContextRefreshTask", BindingFlags.Instance | BindingFlags.NonPublic)!;
			return Assert.IsAssignableFrom<Task>(refreshTaskField.GetValue(catalog));
		}

		sealed class SuppressingSynchronizationContext : SynchronizationContext
		{
			public override void Post(SendOrPostCallback d, object? state)
			{
			}
		}

		sealed class NullToolboxPluginHost : IToolboxPluginHost
		{
			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public void OpenPluginSettings(Type pluginType) { }
			public IToolboxWindow ShowWindow(Control content, string title) => throw new NotSupportedException();
			public void RevealInFileBrowser(string path) { }
			public void ExitApplication() { }
		}

		sealed class CompletedProcessHandle : IAwaitableProcessHandle
		{
			public Task<int> WaitForExitAsync(CancellationToken ct) => Task.FromResult(0);

			public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		}

		sealed class ControlledProcessHandle : IAwaitableProcessHandle
		{
			readonly TaskCompletionSource _waitStarted;
			readonly TaskCompletionSource<int> _exitCode;

			public ControlledProcessHandle(TaskCompletionSource waitStarted, TaskCompletionSource<int> exitCode)
			{
				_waitStarted = waitStarted;
				_exitCode = exitCode;
			}

			public Task<int> WaitForExitAsync(CancellationToken cancellationToken)
			{
				_waitStarted.TrySetResult();
				return _exitCode.Task.WaitAsync(cancellationToken);
			}

			public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		}

		sealed class RecordingProcessRunner : IProcessRunner
		{
			readonly IAwaitableProcessHandle? _handle;

			public RecordingProcessRunner(IAwaitableProcessHandle? handle = null)
			{
				_handle = handle;
			}

			public IAwaitableLaunchBlock? AwaitableLaunch { get; private set; }
			public string? OutputMessage { get; init; }
			public OutputSource OutputStream { get; init; } = OutputSource.StdOut;

			public void Start(ILaunchBlock launch) => throw new NotSupportedException();

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				AwaitableLaunch = launch;
				if (launch is CapturedLaunch captured && OutputMessage != null)
				{
					captured.Output?.Deliver(OutputMessage, OutputStream);
				}
				return _handle ?? new CompletedProcessHandle();
			}
		}

		sealed class DecliningElevationProcessRunner : IProcessRunner
		{
			int _prompts;

			public int Prompts => Volatile.Read(ref _prompts);

			public void Start(ILaunchBlock launch) => throw new NotSupportedException();

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				ElevatedLaunch elevated = Assert.IsType<ElevatedLaunch>(launch);
				Interlocked.Increment(ref _prompts);
				throw BclProcessLaunch.CreateStartException(elevated.CreateStartInfo(), new System.ComponentModel.Win32Exception(1223));
			}
		}

		sealed class SinglePostSynchronizationContext : SynchronizationContext
		{
			readonly object _lockObject = new object();
			TaskCompletionSource _postQueued = CreatePostQueuedSource();
			SendOrPostCallback? _callback;
			object? _state;

			static TaskCompletionSource CreatePostQueuedSource()
				=> new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public override void Post(SendOrPostCallback d, object? state)
			{
				lock (_lockObject)
				{
					_callback = d;
					_state = state;
					_postQueued.TrySetResult();
				}
			}

			public void Reset()
			{
				lock (_lockObject)
				{
					_callback = null;
					_state = null;
					_postQueued = CreatePostQueuedSource();
				}
			}

			public async Task RunPostAsync()
			{
				Task postQueuedTask;
				lock (_lockObject)
				{
					postQueuedTask = _postQueued.Task;
				}
				await postQueuedTask.WaitAsync(TimeSpan.FromSeconds(30));

				SendOrPostCallback callback;
				object? state;
				lock (_lockObject)
				{
					callback = _callback ?? throw new InvalidOperationException("Synchronization callback was not captured.");
					state = _state;
				}
				callback(state);
			}
		}

		[Fact]
		public async Task InjectedStateFileControlsLoadedCatalogState()
		{
			// Tests must not read or write the user's catalog under Program.DataDir.
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new { autoUpdate = false, items = Array.Empty<object>() });
			FileReference.WriteAllText(_configFile, state);

			await using ToolCatalog catalog = CreateCatalog();

			Assert.False(catalog.AutoUpdate);
		}

		[Fact]
		public async Task BackgroundStateWriteFailureIsLogged()
		{
			IOException expected = new IOException("The background state write failed.");
			CapturingLogger<ToolCatalog> logger = new CapturingLogger<ToolCatalog>();
			await using ToolCatalog catalog = CreateCatalogWithStateWriter((_, _, _) => Task.FromException(expected), logger: logger);

			catalog.AutoUpdate = !catalog.AutoUpdate;

			(Exception actual, string message) = await logger.WarningLogged.Task.WaitAsync(TimeSpan.FromSeconds(30));
			Assert.Same(expected, actual);
			Assert.Contains(_configFile.FullName, message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task DefaultInstallAsyncRejectsManagedRootRequest()
		{
			IToolCatalogItem item = new MigrationUgsCatalogItem();

			await Assert.ThrowsAsync<NotSupportedException>(() => item.InstallAsync(new ManagedToolInstallRequest(_tempRoot.FullName)));
		}

		[Fact]
		public async Task InstallRoutesFromWorkerStateWhenMainThreadSnapshotIsStale()
		{
			ToolId toolId = new ToolId("install-worker-state-routing");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001c0"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001c1"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(currentDeploymentId, "1.0", currentDirectory, new ToolConfig());
			int extractCalls = 0;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.Id.ToString(), "2.0", directory =>
			{
				Interlocked.Increment(ref extractCalls);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			SynchronizationContext? previousSynchronizationContext = SynchronizationContext.Current;
			ToolCatalog catalog;
			try
			{
				SynchronizationContext.SetSynchronizationContext(new SuppressingSynchronizationContext());
				catalog = CreateCatalog(() => { });
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousSynchronizationContext);
			}

			await using (catalog)
			{
				catalog.AutoUpdate = false;
				catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "Worker State Routing", latest: latest, source: source) });
				catalog.UpdateMainThread();
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

				catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "Worker State Routing", current: current, latest: latest, source: source) });
				catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "Worker State Routing", current: current, latest: latest, source: source) });
				Assert.Null(item.Current);

				await item.InstallAsync(new ManagedToolInstallRequest(Path.Combine(_tempRoot.FullName, "UnusedSelectedRoot")));
				object updateTask = GetDeploymentTask(catalog, toolId);
				await WaitForDeploymentTaskAsync(updateTask);
				catalog.UpdateMainThread();
				Assert.Equal(latestDeploymentId, item.Current?.Id);

				item.Uninstall();
				object uninstallTask = GetDeploymentTask(catalog, toolId);
				await WaitForDeploymentTaskAsync(uninstallTask);
				Assert.Equal(latestDeploymentId, item.Current?.Id);

				item.Install();
				object reinstallTask = GetDeploymentTask(catalog, toolId);
				Assert.NotSame(uninstallTask, reinstallTask);
				await WaitForDeploymentTaskAsync(reinstallTask);
				catalog.UpdateMainThread();

				Assert.Equal(latestDeploymentId, item.Current?.Id);
				Assert.Null(item.LifecycleError);
				Assert.Equal(2, Volatile.Read(ref extractCalls));
			}
		}

		[Fact]
		public void DefaultOperationDeploymentClearsOutputOnFailure()
		{
			IToolCatalogItem item = new MigrationUgsCatalogItem
			{
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					"1.0",
					null,
					new ToolConfig()),
			};

			Assert.False(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? deployment));
			Assert.Null(deployment);
		}

		[Fact]
		public void DefaultOperationDeploymentRejectsActivePendingOperation()
		{
			IToolCatalogItem item = new MigrationUgsCatalogItem
			{
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					"1.0",
					_tempRoot,
					new ToolConfig()),
				Pending = new PendingToolDeploymentInfo(false, "Installing", null),
			};

			Assert.False(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? deployment));
			Assert.Null(deployment);
		}

		[Fact]
		public async Task FreshInstallPersistsNormalizedRootBeforeCreatingToolFolder()
		{
			ToolId toolId = new ToolId("persisted-managed-root");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory =>
			{
				Assert.Equal(ManagedToolStorage.GetToolDirectory(Path.Combine(_tempRoot.FullName, "ManagedRoot"), toolId).FullName, Directory.GetParent(directory.FullName)!.FullName);
				using JsonDocument stateDocument = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.Equal(Path.Combine(_tempRoot.FullName, "ManagedRoot"), stateDocument.RootElement.GetProperty("items")[0].GetProperty("managedToolsRoot").GetString());
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			string selectedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot") + Path.DirectorySeparatorChar;

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Persisted Managed Root", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(selectedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(Path.Combine(_tempRoot.FullName, "ManagedRoot"), item.ManagedToolsRoot);
			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(Path.Combine(_tempRoot.FullName, "ManagedRoot"), toolId, deployment.Id), item.Current?.Dir);
		}

		[Fact]
		public async Task FreshInstallClaimsMarkerBeforeExtraction()
		{
			ToolId toolId = new ToolId("managed-marker-before-extract");
			string root = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			bool markerWasPresent = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory =>
			{
				string marker = Path.Combine(Directory.GetParent(directory.FullName)!.FullName, ManagedToolStorage.MarkerFileName);
				Volatile.Write(ref markerWasPresent, File.Exists(marker));
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Marker Before Extract", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(root));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(Volatile.Read(ref markerWasPresent));
		}

		[Fact]
		public async Task FreshInstallRejectsLinkedDeploymentBeforeExtraction()
		{
			ToolId toolId = new ToolId("linked-deployment-install");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000131"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			string targetDirectory = Path.Combine(_tempRoot.FullName, "LinkedDeploymentTarget");
			Directory.CreateDirectory(targetDirectory);
			string sentinel = Path.Combine(targetDirectory, "sentinel.txt");
			File.WriteAllText(sentinel, "do not extract");
			string deploymentPath = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId).FullName;
			CreateDirectorySymbolicLinkOrSkip(deploymentPath, targetDirectory);
			bool extractCalled = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0", directory =>
			{
				Volatile.Write(ref extractCalled, true);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});

			await using ToolCatalog catalog = CreateCatalog();
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Linked Deployment Install", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(managedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.False(Volatile.Read(ref extractCalled));
			Assert.Equal("do not extract", File.ReadAllText(sentinel));
			Assert.Null(item.Current);
			Assert.NotNull(item.LifecycleError);
		}

		[Fact]
		public async Task RootWriteFailureDoesNotCreateOrExtractDeployment()
		{
			ToolId toolId = new ToolId("managed-root-write-failure");
			string selectedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			bool extractCalled = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory =>
			{
				Volatile.Write(ref extractCalled, true);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			bool allowSave = false;
			CatalogStateWriter stateWriter = (file, data, _) =>
			{
				if (!allowSave)
				{
					throw new IOException("The root state cannot be written.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Root Write Failure", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Task installTask = item.InstallAsync(new ManagedToolInstallRequest(selectedRoot));
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			await installTask;
			await WaitForDeploymentTaskAsync(deploymentTask);

			Assert.Same(deploymentTask, GetDeploymentTaskOrNull(catalog, toolId));
			Assert.False(Volatile.Read(ref extractCalled));
			Assert.False(Directory.Exists(ManagedToolStorage.GetDeploymentDirectory(selectedRoot, toolId, deployment.Id).FullName));
			Assert.Null(item.ManagedToolsRoot);
			Assert.Equal("The managed tools folder could not be saved.", item.LifecycleError);
			Assert.True(item.CanRetrySaving);
			allowSave = true;
			await item.RetrySavingAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Null(item.LifecycleError);
			Assert.Null(item.Pending);
			Assert.Equal(selectedRoot, item.ManagedToolsRoot);
			Assert.False(extractCalled);
			Assert.Null(item.Current);
			Assert.False(item.CanRetrySaving);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Equal(selectedRoot, Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).GetProperty("managedToolsRoot").GetString());
		}

		[Fact]
		public async Task FreshInstallPublishesPendingStateAndTracksWorkBeforePersistenceCompletes()
		{
			ToolId toolId = new ToolId("managed-root-pending-before-write");
			TaskCompletionSource stateWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseStateWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				stateWriteEntered.TrySetResult();
				await releaseStateWrite.Task.WaitAsync(TimeSpan.FromSeconds(30));
				FileReference.WriteAllBytes(file, data);
			}

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Pending Before Write", latest: MakeMarketplaceDeployment(), source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				catalog.UpdateMainThread();
				await stateWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				item.Install();
				Assert.Same(deploymentTask, GetDeploymentTaskOrNull(catalog, toolId));
			}
			finally
			{
				releaseStateWrite.TrySetResult();
				await WaitForDeploymentTaskAsync(deploymentTask);
			}
		}

		[Fact]
		public async Task ManagedRootWriteFailureDoesNotOverwriteNewerMarketplaceRefresh()
		{
			ToolId toolId = new ToolId("managed-root-write-refresh-race");
			string selectedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			bool firstExtractCalled = false;
			bool secondExtractCalled = false;
			ToolDeploymentId firstDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000132"));
			ToolDeploymentId secondDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000133"));
			MarketplaceToolDeployment firstDeployment = MakeMarketplaceDeployment(firstDeploymentId.ToString(), "1.0", directory =>
			{
				Volatile.Write(ref firstExtractCalled, true);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			MarketplaceToolDeployment secondDeployment = MakeMarketplaceDeployment(secondDeploymentId.ToString(), "2.0", directory =>
			{
				Volatile.Write(ref secondExtractCalled, true);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			TaskCompletionSource stateWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseStateWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				stateWriteEntered.TrySetResult();
				await releaseStateWrite.Task;
				throw new IOException("The root state cannot be written.");
			}

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "First Marketplace Name", latest: firstDeployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Task installTask = item.InstallAsync(new ManagedToolInstallRequest(selectedRoot));
			try
			{
				await stateWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				ApplyAndFlush(catalog, MakeTool(toolId, "Refreshed Marketplace Name", latest: secondDeployment, source: source));
			}
			finally
			{
				releaseStateWrite.TrySetResult();
			}

			await installTask;
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();

			Assert.Same(deploymentTask, GetDeploymentTaskOrNull(catalog, toolId));
			Assert.False(Volatile.Read(ref firstExtractCalled));
			Assert.False(Volatile.Read(ref secondExtractCalled));
			Assert.Null(item.ManagedToolsRoot);
			Assert.Equal("The managed tools folder could not be saved.", item.LifecycleError);
			Assert.Equal("Refreshed Marketplace Name", item.Name);
			Assert.Equal(secondDeploymentId, item.Latest?.Id);
		}

		[Fact]
		public async Task MsiInstallUsesSelectedRootOnlyForStagingAndAddsNoDestinationProperty()
		{
			ToolId toolId = new ToolId("managed-root-msi-staging");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000108"));
			string selectedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			bool productRegistered = false;
			ProcessStartInfo? invocation = null;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				invocation = startInfo;
				Volatile.Write(ref productRegistered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && Volatile.Read(ref productRegistered),
				() => true,
				() => TestSystemMsiExecPath);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/installer.msi", ManifestProductCode));
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Managed Root MSI", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(selectedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			ProcessStartInfo startInfo = Assert.IsType<ProcessStartInfo>(invocation);
			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(selectedRoot, toolId, deploymentId).FullName, startInfo.WorkingDirectory);
			Assert.Equal(new[] { "/I", Path.Combine(ManagedToolStorage.GetDeploymentDirectory(selectedRoot, toolId, deploymentId).FullName, "nested", "installer.msi"), "/norestart" }, startInfo.ArgumentList);
			Assert.DoesNotContain(startInfo.ArgumentList, argument => argument.Contains('='));
			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(selectedRoot, toolId, deploymentId), item.Current?.Dir);
		}

		[Fact]
		public async Task InstallCompletionReportsBuiltInRootAsNotCustom()
		{
			ToolId toolId = new ToolId("telemetry-built-in-managed-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b0"));
			CapturingTelemetry telemetry = new CapturingTelemetry("test-session");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0");

			await using ToolCatalog catalog = CreateCatalog(telemetry);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Built In Root Telemetry", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			ToolboxTelemetryEvent telemetryEvent = GetCompletionEvent(telemetry, deploymentId);
			Assert.Equal(ToolboxTelemetryEventNames.ToolInstallCompleted, telemetryEvent.EventName);
			AssertUsesCustomManagedRoot(telemetryEvent, false);
		}

		[Fact]
		public async Task InstallCompletionReportsGlobalOrPerToolNonBuiltInRootAsCustom()
		{
			ToolId globalToolId = new ToolId("telemetry-global-managed-root");
			ToolId perToolId = new ToolId("telemetry-per-tool-managed-root");
			ToolDeploymentId globalDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b1"));
			ToolDeploymentId perToolDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b2"));
			string globalRoot = Path.Combine(_tempRoot.FullName, "GlobalManagedRoot");
			string perToolRoot = Path.Combine(_tempRoot.FullName, "PerToolManagedRoot");
			JsonConfig<GeneralSettings> generalSettings = new JsonConfig<GeneralSettings>(FileReference.Combine(_tempRoot, "GeneralSettings.json"));
			Assert.True(generalSettings.UpdateSettings(new GeneralSettings { ManagedToolsRoot = globalRoot }));
			CapturingTelemetry telemetry = new CapturingTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");

			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				generalSettings: generalSettings);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog,
				MakeTool(globalToolId, "Global Root Telemetry", latest: MakeMarketplaceDeployment(globalDeploymentId.ToString(), "1.0"), source: source),
				MakeTool(perToolId, "Per Tool Root Telemetry", latest: MakeMarketplaceDeployment(perToolDeploymentId.ToString(), "1.0"), source: source));

			((IToolCatalog)catalog).Items.Single(x => x.Id == globalToolId).Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, globalToolId));
			await ((IToolCatalog)catalog).Items.Single(x => x.Id == perToolId).InstallAsync(new ManagedToolInstallRequest(perToolRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, perToolId));

			AssertUsesCustomManagedRoot(GetCompletionEvent(telemetry, globalDeploymentId), true);
			AssertUsesCustomManagedRoot(GetCompletionEvent(telemetry, perToolDeploymentId), true);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task UpdateCompletionCarriesAttemptedRootBooleanOnSuccessFailureAndCancellation(bool tracingEnabled)
		{
			using SentryTestScope sentry = new SentryTestScope(tracingEnabled);
			ToolId toolId = new ToolId("telemetry-update-attempted-root");
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b3"));
			ToolDeploymentId successfulDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b4"));
			ToolDeploymentId failedDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b5"));
			ToolDeploymentId cancelledDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b6"));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference currentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, currentDeploymentId);
			DirectoryReference.CreateDirectory(currentDirectory);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: managedRoot));
			CapturingTelemetry telemetry = new CapturingTelemetry("test-session");
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment cancelled = new MarketplaceToolDeployment(cancelledDeploymentId, "4.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				},
			};
			MarketplaceToolDeployment failed = new MarketplaceToolDeployment(failedDeploymentId, "3.0")
			{
				ExtractAsync = (_, _) => Task.FromException(new InvalidOperationException("The attempted update failed.")),
			};

			await using ToolCatalog catalog = CreateCatalog(telemetry, sentry.Sentry);
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Update Root Telemetry", latest: MakeMarketplaceDeployment(successfulDeploymentId.ToString(), "2.0"), source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			ApplyAndFlush(catalog, MakeTool(toolId, "Update Root Telemetry", latest: failed, source: source));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			ApplyAndFlush(catalog, MakeTool(toolId, "Update Root Telemetry", latest: cancelled, source: source));
			item.Install();
			await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
			item.Cancel();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			ToolboxTelemetryEvent successfulEvent = GetCompletionEvent(telemetry, successfulDeploymentId);
			ToolboxTelemetryEvent failedEvent = GetCompletionEvent(telemetry, failedDeploymentId);
			ToolboxTelemetryEvent cancelledEvent = GetCompletionEvent(telemetry, cancelledDeploymentId);
			Assert.Equal(ToolboxTelemetryEventNames.ToolUpdateCompleted, successfulEvent.EventName);
			Assert.Equal(true, successfulEvent.Properties["success"]);
			Assert.Equal(false, failedEvent.Properties["success"]);
			Assert.Equal(false, cancelledEvent.Properties["success"]);
			AssertUsesCustomManagedRoot(successfulEvent, true);
			AssertUsesCustomManagedRoot(failedEvent, true);
			AssertUsesCustomManagedRoot(cancelledEvent, true);
			await sentry.FlushAsync();
			Assert.Single(sentry.Transport.Events);
			if (tracingEnabled)
			{
				JsonElement[] transactions = sentry.Transport.Transactions.ToArray();
				Assert.Equal(3, transactions.Length);
				Assert.All(transactions, transaction => Assert.Equal("tool.update", transaction.GetProperty("transaction").GetString()));
				Assert.Equal(new[] { "ok", "internal_error", "cancelled" }, transactions.Select(transaction => transaction.GetProperty("contexts").GetProperty("trace").GetProperty("status").GetString()));
				Assert.All(transactions, transaction => Assert.Contains(transaction.GetProperty("spans").EnumerateArray(), span => span.GetProperty("op").GetString() == "payload.acquire_extract"));
			}
			else
			{
				Assert.Empty(sentry.Transport.Transactions);
			}

		}

		[Fact]
		public async Task DialogCancellationAndPreQueueRootFailureEmitNoCompletion()
		{
			ToolId toolId = new ToolId("telemetry-no-prequeue-completion");
			CapturingTelemetry telemetry = new CapturingTelemetry("test-session");

			await using ToolCatalog catalog = CreateCatalog(telemetry);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "No Prequeue Completion", latest: MakeMarketplaceDeployment(), source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog, _ => Task.FromResult<ManagedToolInstallRequest?>(null));

			await viewModel.AddAsync();
			await item.InstallAsync(new ManagedToolInstallRequest("relative-root"));

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Empty(GetCompletionEvents(telemetry));
		}

		[Fact]
		public async Task MsiCompletionBooleanDescribesStagingRoot()
		{
			ToolId toolId = new ToolId("telemetry-msi-staging-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b7"));
			string selectedRoot = Path.Combine(_tempRoot.FullName, "MsiStagingRoot");
			bool productRegistered = false;
			CapturingTelemetry telemetry = new CapturingTelemetry("test-session");
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref productRegistered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && Volatile.Read(ref productRegistered),
				() => true,
				() => TestSystemMsiExecPath,
				telemetry: telemetry);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/installer.msi", ManifestProductCode));
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "MSI Staging Root Telemetry", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(selectedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			AssertUsesCustomManagedRoot(GetCompletionEvent(telemetry, deploymentId), true);
		}

		[Fact]
		public async Task UgsCompletionReportsFalse()
		{
			ToolId toolId = new ToolId("telemetry-ugs-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b8"));
			CapturingTelemetry telemetry = new CapturingTelemetry("test-session");

			await using ToolCatalog catalog = CreateCatalog(telemetry);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Root Telemetry", latest: MakeMarketplaceDeployment(deploymentId.ToString(), "1.0"), source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			AssertUsesCustomManagedRoot(GetCompletionEvent(telemetry, deploymentId), false);
		}

		[Fact]
		public async Task FreshInstallWithoutPriorChoiceUsesGlobalRoot()
		{
			ToolId toolId = new ToolId("migration-default-managed-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000104"));
			string globalRoot = Path.Combine(_tempRoot.FullName, "GlobalManagedRoot");
			FileReference generalSettingsFile = FileReference.Combine(_tempRoot, "GeneralSettings.json");
			JsonConfig<GeneralSettings> generalSettings = new JsonConfig<GeneralSettings>(generalSettingsFile);
			Assert.True(generalSettings.UpdateSettings(new GeneralSettings { ManagedToolsRoot = globalRoot }));

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0", directory =>
			{
				Assert.Equal(ManagedToolStorage.GetToolDirectory(globalRoot, toolId).FullName, Directory.GetParent(directory.FullName)!.FullName);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				generalSettings: generalSettings);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Migration Default Root", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(globalRoot, item.ManagedToolsRoot);
			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(globalRoot, toolId, deployment.Id), item.Current?.Dir);
		}

		[Fact]
		public async Task NoninteractiveMigrationFreshInstallUsesGlobalRootWithoutDialog()
		{
			ToolId ugsToolId = new ToolId("migration-ugs-tool");
			ToolId hordeToolId = new ToolId("migration-horde-tool");
			ToolDeploymentId hordeDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000129"));
			string globalRoot = Path.Combine(_tempRoot.FullName, "MigrationGlobalManagedRoot");
			FileReference generalSettingsFile = FileReference.Combine(_tempRoot, "GeneralSettings.json");
			JsonConfig<GeneralSettings> generalSettings = new JsonConfig<GeneralSettings>(generalSettingsFile);
			Assert.True(generalSettings.UpdateSettings(new GeneralSettings { ManagedToolsRoot = globalRoot }));

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(hordeDeploymentId.ToString(), "1.0", directory =>
			{
				Assert.Equal(ManagedToolStorage.GetToolDirectory(globalRoot, hordeToolId).FullName, Directory.GetParent(directory.FullName)!.FullName);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				generalSettings: generalSettings);
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(hordeToolId, "Migration Horde Tool", latest: deployment, source: source));
			IToolCatalogItem hordeItem = Assert.Single(((IToolCatalog)catalog).Items);
			MigrationUgsCatalogItem ugsItem = new MigrationUgsCatalogItem
			{
				Id = ugsToolId,
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000130")),
					"1.0",
					_toolsDir,
					new ToolConfig()),
			};
			ToolMigrationEntry entry = new ToolMigrationEntry
			{
				UgsToolId = ugsToolId,
				TargetToolId = hordeToolId,
				TargetSourceKind = ToolSourceKind.Horde,
				DisplayName = "Migration Tool",
			};
			using MigrationItemViewModel migration = new MigrationItemViewModel(entry, ugsItem, hordeItem);

			Assert.True(migration.CanMigrate);
			migration.Migrate();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, hordeToolId));

			Assert.Equal(1, ugsItem.UninstallCalls);
			Assert.Equal(MigrationItemState.Completed, migration.State);
			Assert.Equal(globalRoot, hordeItem.ManagedToolsRoot);
			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(globalRoot, hordeToolId, hordeDeploymentId), hordeItem.Current?.Dir);
		}

		[Fact]
		public async Task FreshInstallWithoutMarketplaceSourceUsesBuiltInRoot()
		{
			ToolId toolId = new ToolId("legacy-source-fresh-install");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000122"));
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0");
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Legacy Source Fresh Install", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId), Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir);
			Assert.Null(item.ManagedToolsRoot);
		}

		[Fact]
		public async Task FreshGitHubInstallUsesManagedRootFlow()
		{
			ToolId toolId = new ToolId("github-fresh-install");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000123"));
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.GitHub, "github.example.com");
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "GitHub Fresh Install", latest: deployment, source: source));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(_toolsDir.FullName, item.ManagedToolsRoot);
			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId), Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir);
			Assert.Null(item.LifecycleError);
		}

		[Fact]
		public async Task SourceLessInstallRejectsLinkedBuiltInDeploymentBeforeExtraction()
		{
			ToolId toolId = new ToolId("source-less-linked-deployment");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000139"));
			DirectoryReference toolDirectory = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, toolId);
			DirectoryReference.CreateDirectory(toolDirectory);
			string targetDirectory = Path.Combine(_tempRoot.FullName, "SourceLessLinkedDeploymentTarget");
			Directory.CreateDirectory(targetDirectory);
			string sentinel = Path.Combine(targetDirectory, "sentinel.txt");
			File.WriteAllText(sentinel, "do not extract");
			string deploymentPath = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId).FullName;
			CreateDirectorySymbolicLinkOrSkip(deploymentPath, targetDirectory);
			bool extractCalled = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0", directory =>
			{
				Volatile.Write(ref extractCalled, true);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Source-Less Linked Deployment", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.False(Volatile.Read(ref extractCalled));
			Assert.Equal("do not extract", File.ReadAllText(sentinel));
			Assert.False(File.Exists(Path.Combine(targetDirectory, "Toolbox.json")));
			Assert.Null(item.Current);
			Assert.Null(item.ManagedToolsRoot);
			Assert.NotNull(item.LifecycleError);
		}

		[Fact]
		public async Task UpdateUsesPersistedRootAndNeverConsultsGlobalDefault()
		{
			ToolId toolId = new ToolId("persisted-root-update");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000105"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000106"));
			string persistedRoot = Path.Combine(_tempRoot.FullName, "PersistedManagedRoot");
			string globalRoot = Path.Combine(_tempRoot.FullName, "GlobalManagedRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(persistedRoot, toolId, out string? error), error);
			DirectoryReference currentDirectory = ManagedToolStorage.GetDeploymentDirectory(persistedRoot, toolId, currentDeploymentId);
			DirectoryReference.CreateDirectory(currentDirectory);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: persistedRoot));

			FileReference generalSettingsFile = FileReference.Combine(_tempRoot, "GeneralSettings.json");
			JsonConfig<GeneralSettings> generalSettings = new JsonConfig<GeneralSettings>(generalSettingsFile);
			Assert.True(generalSettings.UpdateSettings(new GeneralSettings { ManagedToolsRoot = globalRoot }));
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.ToString(), "2.0", directory =>
			{
				Assert.Equal(ManagedToolStorage.GetToolDirectory(persistedRoot, toolId).FullName, Directory.GetParent(directory.FullName)!.FullName);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				generalSettings: generalSettings);
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Persisted Root Update", latest: latest, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(persistedRoot, toolId, latestDeploymentId), item.Current?.Dir);
			Assert.False(Directory.Exists(ManagedToolStorage.GetToolDirectory(globalRoot, toolId).FullName));
		}

		[Fact]
		public async Task CleanupPreservesUnmarkedSiblingsAndRefusesLinksAndReparsePoints()
		{
			string foreignDirectory = Path.Combine(_toolsDir.FullName, "foreign-tool");
			Directory.CreateDirectory(foreignDirectory);
			string sentinel = Path.Combine(foreignDirectory, "sentinel.txt");
			File.WriteAllText(sentinel, "do not delete");
			ToolId toolId = new ToolId("nested-link-cleanup-tool");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000132"));
			ToolDeploymentId obsoleteDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000133"));
			ToolDeploymentId deadDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000134"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			DirectoryReference obsoleteDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, obsoleteDeploymentId);
			DirectoryReference deadDirectory = new DirectoryReference(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deadDeploymentId).FullName + ".dead");
			string obsoleteTarget = Path.Combine(_tempRoot.FullName, "ObsoleteNestedLinkTarget");
			string deadTarget = Path.Combine(_tempRoot.FullName, "DeadNestedLinkTarget");
			Directory.CreateDirectory(obsoleteTarget);
			Directory.CreateDirectory(deadTarget);
			string obsoleteSentinel = Path.Combine(obsoleteTarget, "sentinel.txt");
			string deadSentinel = Path.Combine(deadTarget, "sentinel.txt");
			File.WriteAllText(obsoleteSentinel, "do not delete obsolete target");
			File.WriteAllText(deadSentinel, "do not delete dead target");
			Directory.CreateDirectory(Path.Combine(obsoleteDirectory.FullName, "nested"));
			Directory.CreateDirectory(Path.Combine(deadDirectory.FullName, "nested"));
			string obsoleteLink = Path.Combine(obsoleteDirectory.FullName, "nested", "link");
			string deadLink = Path.Combine(deadDirectory.FullName, "nested", "link");
			CreateDirectorySymbolicLinkOrSkip(obsoleteLink, obsoleteTarget);
			CreateDirectorySymbolicLinkOrSkip(deadLink, deadTarget);
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName));

			await using ToolCatalog catalog = CreateCatalog();

			Assert.False(catalog.CleanupOnce());
			Assert.Equal("do not delete", File.ReadAllText(sentinel));
			Assert.True(Directory.Exists(obsoleteLink));
			Assert.Equal("do not delete obsolete target", File.ReadAllText(obsoleteSentinel));
			Assert.True(Directory.Exists(deadLink));
			Assert.Equal("do not delete dead target", File.ReadAllText(deadSentinel));
			Assert.True(Directory.Exists(currentDirectory.FullName));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FailedAndCancelledPendingDeploymentsRetainCurrentDeployment(bool cancelled)
		{
			ToolId toolId = new ToolId(cancelled ? "cancelled-cleanup-candidate" : "failed-cleanup-candidate");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			ToolDeploymentId attemptedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000108"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName, SourceDetail: "horde.example.com"));
			MarketplaceToolDeployment attempted = new MarketplaceToolDeployment(attemptedDeploymentId, "2.0")
			{
				ExtractAsync = (_, cancellationToken) => cancelled
					? Task.FromCanceled(cancellationToken.IsCancellationRequested ? cancellationToken : new CancellationToken(true))
					: Task.FromException(new InvalidOperationException("The attempted deployment failed.")),
			};

			await using ToolCatalog catalog = CreateCatalog(() => { });
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Cleanup Candidate", latest: attempted, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(item.Pending?.Failed);
			Assert.Equal(currentDeploymentId, item.Current?.Id);
			Assert.True(Directory.Exists(currentDirectory.FullName));
		}

		[Fact]
		public async Task CleanupDeletesObsoleteAndDeadDeploymentsOnlyInsideMatchingOwnedFolder()
		{
			ToolId toolId = new ToolId("owned-cleanup-tool");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000109"));
			ToolDeploymentId obsoleteDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000110"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			DirectoryReference obsoleteDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, obsoleteDeploymentId);
			DirectoryReference.CreateDirectory(obsoleteDirectory);
			DirectoryReference deadDirectory = new DirectoryReference(obsoleteDirectory.FullName + ".dead");
			DirectoryReference.CreateDirectory(deadDirectory);

			ToolId otherToolId = new ToolId("other-owned-tool");
			ToolDeploymentId otherDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000111"));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, otherToolId, out string? error), error);
			DirectoryReference otherDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, otherToolId, otherDeploymentId);
			DirectoryReference.CreateDirectory(otherDirectory);
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName));

			await using ToolCatalog catalog = CreateCatalog();

			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(currentDirectory.FullName));
			Assert.False(Directory.Exists(obsoleteDirectory.FullName));
			Assert.False(Directory.Exists(deadDirectory.FullName));
			Assert.True(Directory.Exists(otherDirectory.FullName));
		}

		[Fact]
		public async Task CleanupRemovesEmptyOwnedToolDirectoryButPreservesNonemptyOwnedToolDirectory()
		{
			ToolId removedToolId = new ToolId("empty-owned-cleanup-tool");
			ToolDeploymentId obsoleteDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000135"));
			DirectoryReference obsoleteDirectory = CreateManagedStagingDirectory(removedToolId, obsoleteDeploymentId);
			DirectoryReference removedToolDirectory = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, removedToolId);

			ToolId retainedToolId = new ToolId("nonempty-owned-cleanup-tool");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, retainedToolId, out string? error), error);
			DirectoryReference retainedToolDirectory = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, retainedToolId);
			string retainedSentinel = Path.Combine(retainedToolDirectory.FullName, "sentinel.txt");
			File.WriteAllText(retainedSentinel, "do not delete");

			WriteState(
				new PersistedToolState(removedToolId, obsoleteDeploymentId, IncludeCurrent: false, ManagedToolsRoot: _toolsDir.FullName),
				new PersistedToolState(retainedToolId, new ToolDeploymentId(BinaryId.Parse("000000000000000000000136")), IncludeCurrent: false, ManagedToolsRoot: _toolsDir.FullName));
			await using ToolCatalog catalog = CreateCatalog();

			Assert.True(catalog.CleanupOnce());
			Assert.False(Directory.Exists(obsoleteDirectory.FullName));
			Assert.False(Directory.Exists(removedToolDirectory.FullName));
			Assert.True(Directory.Exists(retainedToolDirectory.FullName));
			Assert.True(File.Exists(Path.Combine(retainedToolDirectory.FullName, ManagedToolStorage.MarkerFileName)));
			Assert.Equal("do not delete", File.ReadAllText(retainedSentinel));
		}

		[Fact]
		public async Task CleanupRefusesDeadDeploymentLinkAndPreservesTarget()
		{
			ToolId toolId = new ToolId("dead-link-cleanup-tool");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000127"));
			ToolDeploymentId deadDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000128"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			string targetDirectory = Path.Combine(_tempRoot.FullName, "DeadDeploymentTarget");
			Directory.CreateDirectory(targetDirectory);
			string sentinel = Path.Combine(targetDirectory, "sentinel.txt");
			File.WriteAllText(sentinel, "do not delete");
			string deadLink = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deadDeploymentId).FullName + ".dead";
			CreateDirectorySymbolicLinkOrSkip(deadLink, targetDirectory);
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName));

			await using ToolCatalog catalog = CreateCatalog();

			Assert.False(catalog.CleanupOnce());
			Assert.True(Directory.Exists(deadLink));
			Assert.Equal("do not delete", File.ReadAllText(sentinel));
			Assert.True(Directory.Exists(currentDirectory.FullName));
		}

		[Theory]
		[InlineData("relative-root")]
		[InlineData("MissingManagedRoot")]
		public async Task CleanupSkipsInvalidAndMissingRetainedRootsWithoutFallback(string root)
		{
			ToolId toolId = new ToolId(root == "relative-root" ? "invalid-cleanup-root" : "missing-cleanup-root");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000112"));
			ToolDeploymentId obsoleteDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000113"));
			CreateManagedStagingDirectory(toolId, currentDeploymentId);
			DirectoryReference obsoleteDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, obsoleteDeploymentId);
			DirectoryReference.CreateDirectory(obsoleteDirectory);
			string persistedRoot = root == "relative-root" ? root : Path.Combine(_tempRoot.FullName, root);
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: persistedRoot));

			await using ToolCatalog catalog = CreateCatalog();

			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(obsoleteDirectory.FullName));
		}

		[Fact]
		public async Task InaccessibleCleanupRootReturnsRetryableFailure()
		{
			ManagedToolRootProbe rootProbe = root => new ManagedToolRootStatus(root, ManagedToolRootAvailability.Inaccessible, "The root is inaccessible.");
			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(rootProbe, ManagedToolStorage.ProbePath);

			Assert.False(catalog.CleanupOnce());
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UninstallRetainsRootAndReinstallOffersIt(bool removedFromMarketplace)
		{
			ToolId toolId = new ToolId("retained-root-reinstall");
			ToolDeploymentId firstDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000114"));
			ToolDeploymentId secondDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000115"));
			string retainedRoot = Path.Combine(_tempRoot.FullName, "RetainedManagedRoot");
			MarketplaceToolDeployment first = MakeMarketplaceDeployment(firstDeploymentId.ToString(), "1.0");
			MarketplaceToolDeployment second = MakeMarketplaceDeployment(secondDeploymentId.ToString(), "2.0", directory =>
				Assert.Equal(ManagedToolStorage.GetToolDirectory(retainedRoot, toolId).FullName, Directory.GetParent(directory.FullName)!.FullName));
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			await using ToolCatalog catalog = CreateCatalog(() => { });
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Retained Root Reinstall", latest: first, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(retainedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			if (removedFromMarketplace)
			{
				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { source });
				catalog.UpdateMainThread();
				Assert.Same(item, Assert.Single(((IToolCatalog)catalog).Items));
				Assert.NotNull(item.Current);
				Assert.Null(item.Latest);
			}

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.Equal(retainedRoot, item.ManagedToolsRoot);
			if (removedFromMarketplace)
			{
				Assert.Empty(((IToolCatalog)catalog).Items);
			}

			ApplyAndFlush(catalog, MakeTool(toolId, "Retained Root Reinstall", latest: second, source: source));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(retainedRoot, item.ManagedToolsRoot);
			Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(retainedRoot, toolId, secondDeploymentId), item.Current?.Dir);
		}

		[Theory]
		[InlineData("install")]
		[InlineData("update")]
		[InlineData("uninstall")]
		[InlineData("failed-extraction")]
		public async Task RetrySavingCommitsCompletedResultWithoutRepeatingDeployment(string operation)
		{
			ToolId toolId = new ToolId("retry-saving");
			ToolDeploymentId previousId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000201"));
			ToolDeploymentId nextId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000202"));
			bool installed = operation is "update" or "uninstall";
			if (installed)
			{
				CreateManagedStagingDirectory(toolId, previousId);
			}
			WriteState(new PersistedToolState(toolId, previousId, IncludeCurrent: installed, ManagedToolsRoot: installed ? _toolsDir.FullName : null, IsPinned: true, SourceKind: ToolSourceKind.External, SourceDetail: "Test marketplace"));
			int writes = 0;
			int extractions = 0;
			int cleanupRequests = 0;
			bool allowSave = false;
			bool isRetry = false;
			Action? refreshDuringFailure = null;
			TaskCompletionSource saveEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseSave = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			async Task WriteAsync(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				int write = Interlocked.Increment(ref writes);
				if (!allowSave && (installed || write > 1))
				{
					refreshDuringFailure?.Invoke();
					throw new IOException("Storage is temporarily unavailable.");
				}
				if (isRetry)
				{
					saveEntered.TrySetResult();
					await releaseSave.Task;
				}
				FileReference.WriteAllBytes(file, data);
			}
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(nextId.ToString(), "2.0", directory =>
			{
				Interlocked.Increment(ref extractions);
				if (operation == "failed-extraction")
				{
					throw new IOException("Extraction failed.");
				}
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Test marketplace");
			await using ToolCatalog catalog = CreateCatalogWithStateWriter(WriteAsync, () => Interlocked.Increment(ref cleanupRequests));
			ApplyAndFlush(catalog, MakeTool(toolId, "Original name", latest: latest, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MarketplaceToolDeployment newer = MakeMarketplaceDeployment("000000000000000000000205", "3.0");
			refreshDuringFailure = () => ApplyAndFlush(catalog, MakeTool(toolId, "Newer catalog", latest: newer, source: source));
			if (operation == "uninstall")
			{
				item.Uninstall();
			}
			else
			{
				await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.True(item.CanRetrySaving);
			Assert.False(item.CanRecheckLocation);
			Assert.False(item.CanForgetInstallation);
			Assert.Equal(installed ? previousId : (ToolDeploymentId?)null, item.Current?.Id);
			Assert.Equal(newer.Id, item.Latest?.Id);
			CurrentToolDeploymentInfo? protectedCurrent = item.Current;
			int originalExtractions = extractions;
			Assert.Equal(operation == "uninstall" ? 0 : 1, originalExtractions);

			// Repeated failures retain both the completed result and cleanup protection.
			PendingToolDeploymentInfo? protectedPending = item.Pending;
			await item.RetrySavingAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.True(item.CanRetrySaving);
			Assert.Same(protectedCurrent, item.Current);
			Assert.Same(protectedPending, item.Pending);
			Assert.False(item.Pending!.Failed);
			Assert.Equal(0, cleanupRequests);
			catalog.CleanupOnce();
			if (operation == "update")
			{
				Assert.True(DirectoryReference.Exists(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, previousId)));
				Assert.True(DirectoryReference.Exists(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, nextId)));
			}

			allowSave = true;
			isRetry = true;
			Task retry = item.RetrySavingAsync();
			try
			{
				await saveEntered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.False(item.CanRetrySaving);
				Assert.Same(protectedCurrent, item.Current);
				// A stale UI command or discovery refresh must not repeat the original operation.
				item.Install();
				item.Uninstall();
				await item.RetrySavingAsync();
				ApplyAndFlush(catalog, MakeTool(toolId, "Refreshed name", latest: newer, source: source));
				ApplyAndFlush(catalog, MakeTool(toolId, "Different owner", latest: latest, source: new ToolSourceInfo(ToolSourceKind.Horde, "another source")));
			}
			finally
			{
				releaseSave.TrySetResult();
				await retry;
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
			catalog.UpdateMainThread();
			Assert.False(item.CanRetrySaving);
			Assert.Null(item.LifecycleError);
			Assert.Equal("Refreshed name", item.Name);
			Assert.True(item.IsPinned);
			Assert.Equal(newer.Id, item.Latest?.Id);
			Assert.Equal(source, item.Source);
			Assert.Equal(originalExtractions, extractions);
			Assert.Equal(1, cleanupRequests);
			if (operation is "install" or "update")
			{
				Assert.Equal(nextId, item.Current?.Id);
				Assert.Null(item.Pending);
			}
			else
			{
				Assert.Null(item.Current);
				Assert.Equal(operation == "failed-extraction", item.Pending?.Failed == true);
			}
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement current = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).GetProperty("current");
			if (operation is "install" or "update")
			{
				Assert.Equal(nextId.ToString(), current.GetProperty("id").GetString());
			}
			else
			{
				Assert.Equal(JsonValueKind.Null, current.ValueKind);
			}
		}

		[Fact]
		public async Task CatalogRefreshDoesNotReadFileVersionAfterStorageBecomesUnavailable()
		{
			ToolId toolId = new ToolId("offline-version-refresh");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000209"));
			DirectoryReference directory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(directory, "ObservedTool.exe"), String.Empty);
			FileReference.WriteAllText(FileReference.Combine(directory, "Toolbox.json"), """{"installedVersion":{"windowsFileVersionPath":"ObservedTool.exe"}}""");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: _toolsDir.FullName));
			bool available = true;
			int versionReads = 0;
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				isWindows: () => true,
				managedToolRootProbe: root => available ? ManagedToolStorage.ProbeRoot(root) : new ManagedToolRootStatus(root, ManagedToolRootAvailability.Inaccessible, "Storage is offline."),
				peFileVersionReader: _ =>
				{
					versionReads++;
					return "1.0.1";
				});
			MarketplaceTool tool = MakeTool(toolId, "Observed Tool", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde"));
			ApplyAndFlush(catalog, tool);
			Assert.True(versionReads > 0);
			int initialVersionReads = versionReads;
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(directory, item.Current?.Dir);

			available = false;
			Assert.False(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? _));
			ApplyAndFlush(catalog, tool);

			// A retained deployment path must not cause refresh to touch storage already known to be unavailable.
			Assert.Equal(initialVersionReads, versionReads);
			Assert.Equal("Storage is offline.", item.LifecycleError);
			Assert.True(item.CanRecheckLocation);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task CatalogRefreshLeavesUnavailableStorageForExplicitRecheck(bool autoUpdate)
		{
			ToolId toolId = new ToolId("offline-refresh");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000207"));
			string offlineRoot = Path.Combine(_tempRoot.FullName, "OfflineRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: offlineRoot, IsPinned: true));
			int rootProbeCount = 0;
			ManagedToolRootStatus ProbeRoot(string root)
			{
				if (ManagedToolStorage.IsSamePath(root, offlineRoot))
				{
					rootProbeCount++;
					return new ManagedToolRootStatus(root, ManagedToolRootAvailability.Inaccessible, "Storage is offline.");
				}
				return ManagedToolStorage.ProbeRoot(root);
			}
			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(ProbeRoot, ManagedToolStorage.ProbePath);
			catalog.AutoUpdate = autoUpdate;
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo? original = item.Current;
			int initialProbeCount = rootProbeCount;
			Assert.True(initialProbeCount > 0);
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000208", "2.0");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");

			ApplyAndFlush(catalog, MakeTool(toolId, "Refreshed name", latest: latest, source: source));
			ApplyAndFlush(catalog, MakeTool(toolId, "Refreshed again", latest: latest, source: source));
			MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task<(ToolCatalogRefreshSummary Summary, ToolCatalogRefreshResult Result)> pollTask = (Task<(ToolCatalogRefreshSummary, ToolCatalogRefreshResult)>)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
			await pollTask;
			catalog.UpdateMainThread();

			// Refresh must not probe unavailable storage and delay discovery, automatic updates, or shutdown.
			Assert.Equal(initialProbeCount, rootProbeCount);
			Assert.Equal("Refreshed again", item.Name);
			Assert.Same(original, item.Current);
			Assert.True(item.IsPinned);
			Assert.Equal("Storage is offline.", item.LifecycleError);
			Assert.True(item.CanRecheckLocation);
			Assert.Null(item.Pending);
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.False(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? _));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task RecheckLocationReloadsReturningStorageWithoutRestart(bool throughRefresh)
		{
			ToolId toolId = new ToolId("recheck-location");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000203"));
			DirectoryReference directory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(directory, "Toolbox.json"), """{"runCommand":{"fileName":"SampleTool.exe"}}""");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: _toolsDir.FullName, IsPinned: true));
			byte[] originalState = FileReference.ReadAllBytes(_configFile);
			bool available = false;
			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(
				root => available ? ManagedToolStorage.ProbeRoot(root) : new ManagedToolRootStatus(root, ManagedToolRootAvailability.Inaccessible, "Storage is offline."),
				ManagedToolStorage.ProbePath);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current?.Dir);
			Assert.True(item.CanRecheckLocation);
			await item.RecheckLocationAsync();
			Assert.Equal("Storage is offline.", item.LifecycleError);
			available = true;
			if (throughRefresh)
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Refreshed name", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
				Assert.Equal("Storage is offline.", item.LifecycleError);
				Assert.True(item.CanRecheckLocation);
			}
			await item.RecheckLocationAsync();
			Assert.Null(item.LifecycleError);
			Assert.False(item.CanRecheckLocation);
			Assert.Equal(directory, item.Current?.Dir);
			Assert.Equal("SampleTool.exe", item.Current?.Config.RunCommand?.FileName);
			Assert.True(item.IsPinned);
			Assert.True(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? current));
			Assert.Equal(deploymentId, current?.Id);
			Assert.Equal(originalState, FileReference.ReadAllBytes(_configFile));
		}

		[Theory]
		[InlineData(false, false, false)]
		[InlineData(false, true, false)]
		[InlineData(true, false, false)]
		[InlineData(true, true, false)]
		[InlineData(false, false, true)]
		public async Task RecheckLocationAllowsOtherOperationsAndDiscardsChangedState(bool throughRefresh, bool changeState, bool stopCatalog)
		{
			ToolId slowId = new ToolId("slow-recheck");
			ToolId otherId = new ToolId("other-installation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000206"));
			string slowRoot = Path.Combine(_tempRoot.FullName, "SlowRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(slowRoot, slowId, out string? error), error);
			DirectoryReference slowDirectory = ManagedToolStorage.GetDeploymentDirectory(slowRoot, slowId, deploymentId);
			DirectoryReference.CreateDirectory(slowDirectory);
			FileReference.WriteAllText(FileReference.Combine(slowDirectory, "Toolbox.json"), "{}");
			CreateManagedStagingDirectory(otherId, deploymentId);
			WriteState(
				new PersistedToolState(slowId, deploymentId, ManagedToolsRoot: slowRoot),
				new PersistedToolState(otherId, deploymentId, ManagedToolsRoot: _toolsDir.FullName));
			bool rechecking = false;
			int probeCalls = 0;
			TaskCompletionSource probeEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim releaseProbe = new ManualResetEventSlim();
			ManagedToolRootStatus ProbeRoot(string root)
			{
				if (ManagedToolStorage.IsSamePath(root, slowRoot))
				{
					if (!Volatile.Read(ref rechecking))
					{
						return new ManagedToolRootStatus(root, ManagedToolRootAvailability.Inaccessible, "Storage is offline.");
					}
					Interlocked.Increment(ref probeCalls);
					probeEntered.TrySetResult();
					if (!releaseProbe.Wait(TimeSpan.FromSeconds(20)))
					{
						throw new TimeoutException("The test did not release the storage probe.");
					}
				}
				return ManagedToolStorage.ProbeRoot(root);
			}
			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(ProbeRoot, ManagedToolStorage.ProbePath);
			IToolCatalogItem slow = ((IToolCatalog)catalog).Items.Single(item => item.Id == slowId);
			IToolCatalogItem other = ((IToolCatalog)catalog).Items.Single(item => item.Id == otherId);
			CurrentToolDeploymentInfo? original = slow.Current;
			Assert.Null(original?.Dir);
			Volatile.Write(ref rechecking, true);
			Task recheck = slow.RecheckLocationAsync();
			Task duplicate = Task.CompletedTask;
			Task otherOperation = Task.CompletedTask;
			PendingToolDeploymentInfo newerPending = new PendingToolDeploymentInfo(false, "New operation", new ToolDeploymentInfo(deploymentId, "2.0"));
			try
			{
				await probeEntered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				duplicate = slow.RecheckLocationAsync();
				Assert.Same(recheck, duplicate);
				otherOperation = Task.Run(async () =>
				{
					if (throughRefresh)
					{
						catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>());
					}
					await other.RecheckLocationAsync();
					other.Uninstall();
					await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, otherId));
					await SaveStateAsync(catalog);
					if (changeState)
					{
						SetWorkerPendingWithoutUpdatingMainThread(catalog, slowId, newerPending);
					}
					if (stopCatalog)
					{
						await catalog.DisposeAsync();
					}
				});
				// Unrelated removal and persistence must finish while the slow storage probe is still blocked.
				await otherOperation.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Null(other.Current);
				Assert.False(recheck.IsCompleted);
			}
			finally
			{
				releaseProbe.Set();
				await Task.WhenAll(recheck, duplicate);
				await otherOperation;
			}
			Assert.Equal(1, Volatile.Read(ref probeCalls));
			catalog.UpdateMainThread();
			if (stopCatalog)
			{
				// Shutdown must neither await unavailable storage nor accept its late result or another probe.
				Assert.Same(original, slow.Current);
				Assert.Equal("Storage is offline.", slow.LifecycleError);
				await slow.RecheckLocationAsync();
				Assert.Equal(1, Volatile.Read(ref probeCalls));
			}
			else if (changeState)
			{
				Assert.Same(original, slow.Current);
				Assert.Same(newerPending, slow.Pending);
				Assert.Equal("Storage is offline.", slow.LifecycleError);
			}
			else
			{
				Assert.Equal(slowDirectory, slow.Current?.Dir);
				Assert.Null(slow.LifecycleError);
			}
		}
		[Theory]
		[InlineData("missing")]
		[InlineData("unowned")]
		[InlineData("mismatched-marker")]
		[InlineData("invalid-manifest")]
		public async Task RecheckLocationPreservesUnusableDeploymentAndDoesNotAdoptFolders(string failure)
		{
			ToolId toolId = new ToolId("recheck-unsafe-location");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000204"));
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: _toolsDir.FullName));
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo? original = item.Current;
			if (failure != "missing")
			{
				DirectoryReference directory = CreateManagedStagingDirectory(toolId, deploymentId);
				string marker = Path.Combine(directory.ParentDirectory!.FullName, ManagedToolStorage.MarkerFileName);
				if (failure == "unowned")
				{
					File.Delete(marker);
				}
				else if (failure == "mismatched-marker")
				{
					File.WriteAllText(marker, "another-tool");
				}
				else
				{
					FileReference.WriteAllText(FileReference.Combine(directory, "Toolbox.json"), "{ invalid json");
				}
			}
			await item.RecheckLocationAsync();
			Assert.Same(original, item.Current);
			Assert.NotNull(item.LifecycleError);
			Assert.False(item.TryGetOperationDeployment(out _));
			Assert.True(item.CanRecheckLocation);
			if (failure == "unowned")
			{
				Assert.False(File.Exists(Path.Combine(ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, toolId).FullName, ManagedToolStorage.MarkerFileName)));
			}
		}
		[Fact]
		public async Task ArchiveInstallFinalWriteFailureRestoresPreOperationStateAndSkipsCleanup()
		{
			using SentryTestScope sentry = new SentryTestScope();
			ToolId toolId = new ToolId("archive-install-state-write-failure");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000116"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			int writes = 0;
			int cleanupRequests = 0;
			CatalogStateWriter stateWriter = (file, data, _) =>
			{
				if (Interlocked.Increment(ref writes) == 2)
				{
					throw new IOException("The final deployment state cannot be written.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}"));

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter, () => Interlocked.Increment(ref cleanupRequests), sentry: sentry.Sentry);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Archive Install State Write Failure", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(managedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(2, Volatile.Read(ref writes));
			Assert.Equal(0, Volatile.Read(ref cleanupRequests));
			Assert.Null(item.Current);
			Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.Equal(deploymentId, item.Pending?.Deployment?.Id);
			Assert.Equal(managedRoot, item.ManagedToolsRoot);
			Assert.Equal("The deployment state could not be saved.", item.LifecycleError);
			await sentry.FlushAsync();
			JsonElement transaction = Assert.Single(sentry.Transport.Transactions);
			Assert.Equal("tool.install", transaction.GetProperty("transaction").GetString());
			Assert.Equal("internal_error", transaction.GetProperty("contexts").GetProperty("trace").GetProperty("status").GetString());
			Assert.Contains(transaction.GetProperty("spans").EnumerateArray(), span => span.GetProperty("op").GetString() == "catalog.persist" && span.GetProperty("status").GetString() == "internal_error");
			Assert.Single(sentry.Transport.Events);

		}

		[Fact]
		public async Task ArchiveUpdateFinalWriteFailureProtectsPreviousAndAttemptedDeployments()
		{
			ToolId toolId = new ToolId("archive-update-state-write-failure");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000117"));
			ToolDeploymentId attemptedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000118"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			DirectoryReference previousDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, previousDeploymentId);
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference.CreateDirectory(previousDirectory);
			File.WriteAllText(Path.Combine(previousDirectory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, previousDeploymentId, ManagedToolsRoot: managedRoot));
			int cleanupRequests = 0;
			CatalogStateWriter stateWriter = (_, _, _) => throw new IOException("The final update state cannot be written.");
			MarketplaceToolDeployment attempted = MakeMarketplaceDeployment(attemptedDeploymentId.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}"));

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter, () => Interlocked.Increment(ref cleanupRequests));
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Archive Update State Write Failure", latest: attempted, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref cleanupRequests));
			Assert.Equal(previousDeploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.Equal(attemptedDeploymentId, item.Pending?.Deployment?.Id);
			Assert.True(Directory.Exists(previousDirectory.FullName));
			Assert.True(Directory.Exists(ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, attemptedDeploymentId).FullName));
		}

		[Fact]
		public async Task ArchiveUninstallFinalWriteFailureProtectsPreviousDeployment()
		{
			ToolId toolId = new ToolId("archive-uninstall-state-write-failure");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000119"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			File.WriteAllText(Path.Combine(deploymentDirectory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));
			int cleanupRequests = 0;
			CatalogStateWriter stateWriter = (_, _, _) => throw new IOException("The final uninstall state cannot be written.");

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter, () => Interlocked.Increment(ref cleanupRequests));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref cleanupRequests));
			Assert.Equal(deploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.Equal(deploymentId, item.Pending?.Deployment?.Id);
			Assert.True(Directory.Exists(deploymentDirectory.FullName));
		}

		[Fact]
		public async Task ArchiveCancellationPersistsTerminalStateBeforeCleanup()
		{
			ToolId toolId = new ToolId("archive-cancellation-terminal-state");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000120"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int stateWrites = 0;
			int cleanupRequests = 0;
			bool terminalStateWrittenBeforeCleanup = false;
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "1.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				},
			};
			void RequestCleanup()
			{
				Interlocked.Increment(ref cleanupRequests);
				Volatile.Write(ref terminalStateWrittenBeforeCleanup, Volatile.Read(ref stateWrites) == 2);
			}

			await using ToolCatalog catalog = CreateCatalogWithStateWriter((file, data, _) =>
			{
				Interlocked.Increment(ref stateWrites);
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			}, RequestCleanup);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Archive Cancellation Terminal State", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(managedRoot));
			await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
			item.Cancel();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.Equal(1, Volatile.Read(ref cleanupRequests));
			Assert.True(Volatile.Read(ref terminalStateWrittenBeforeCleanup));
		}

		[Fact]
		public async Task TerminalStateWriteFailureNeverRequestsCleanup()
		{
			ToolId toolId = new ToolId("archive-terminal-state-write-failure");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000121"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			int writes = 0;
			int cleanupRequests = 0;
			CatalogStateWriter stateWriter = (file, data, _) =>
			{
				if (Interlocked.Increment(ref writes) == 2)
				{
					throw new IOException("The terminal state cannot be written.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "1.0")
			{
				ExtractAsync = (_, _) => Task.FromException(new InvalidOperationException("The archive extraction failed.")),
			};

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter, () => Interlocked.Increment(ref cleanupRequests));
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(toolId, "Archive Terminal State Write Failure", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			await item.InstallAsync(new ManagedToolInstallRequest(managedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(2, Volatile.Read(ref writes));
			Assert.Equal(0, Volatile.Read(ref cleanupRequests));
			Assert.Null(item.Current);
			Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.Equal(deploymentId, item.Pending?.Deployment?.Id);
			Assert.Equal("The deployment state could not be saved.", item.LifecycleError);
		}

		[Fact]
		public async Task UgsStateWriteFailureRestoresPreviousCurrent()
		{
			ToolId toolId = new ToolId("ugs-state-write-failure");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001ac"));
			ToolDeploymentId attemptedDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001ad"));
			DirectoryReference previousDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), previousDeploymentId.ToString());
			DirectoryReference.CreateDirectory(previousDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousDirectory, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, previousDeploymentId, SourceKind: ToolSourceKind.UnrealGameSync, SourceDetail: "UnrealGameSync"));
			MarketplaceToolDeployment attempted = MakeMarketplaceDeployment(attemptedDeploymentId.ToString(), "2.0");

			await using ToolCatalog catalog = CreateCatalogWithStateWriter((_, _, _) => throw new IOException("The UGS state cannot be written."));
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS state write failure", latest: attempted, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(previousDeploymentId, item.Current?.Id);
			Assert.Equal(previousDirectory, item.Current?.Dir);
			Assert.Equal(attemptedDeploymentId, item.Pending?.Deployment?.Id);
			Assert.Equal("The deployment state could not be saved.", item.LifecycleError);
		}

		[Fact]
		public async Task UgsExternalUpdateDoesNotCreateToolboxDeploymentDirectory()
		{
			ToolId toolId = new ToolId("ugs-external-update");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001ae"));
			ToolDeploymentId updatedDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001af"));
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs" } };
			CurrentToolDeploymentInfo previous = new CurrentToolDeploymentInfo(previousDeploymentId, "11111111-1111-1111-1111-111111111111", null, config);
			bool installCalled = false;
			MarketplaceToolDeployment updated = MakeMarketplaceDeployment(updatedDeploymentId.ToString(), previous.Version, directory =>
			{
				Assert.Equal(AppContext.BaseDirectory.TrimEnd(Path.DirectorySeparatorChar), directory.FullName.TrimEnd(Path.DirectorySeparatorChar));
				installCalled = true;
			});

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "Externally Managed UGS Tool", current: previous, latest: updated, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(installCalled);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(updatedDeploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.Same(config, current.Config);
			Assert.False(DirectoryReference.Exists(_toolsDir));
		}

		[Theory]
		[InlineData(OutputSource.StdOut)]
		[InlineData(OutputSource.StdErr)]
		public async Task UgsReportedFailureWithZeroExitRetainsInstallationAndDoesNotVerifySuccess(OutputSource stream)
		{
			ToolId toolId = new ToolId("ugs-reported-failure");
			RecordingProcessRunner runner = new RecordingProcessRunner
			{
				OutputMessage = "Exception while removing tool 11111111-1111-1111-1111-111111111111: Unable to create process (code 0x00000002)",
				OutputStream = stream,
			};
			int verifications = 0;
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(runner, (_, _) => { verifications++; return Task.CompletedTask; });
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS failure", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(current.Id, item.Current?.Id);
			Assert.True(item.Pending?.Failed);
			Assert.Contains("UGS reported an uninstall failure", item.Pending?.Message);
			Assert.Equal(0, verifications);
		}

		// Saved UGS tools stay listed while the UGS source is turned off, and without it the removal could never be confirmed.
		[Fact]
		public async Task UgsRemovalWithoutTheUgsSourceRemovesNothing()
		{
			ToolId toolId = new ToolId("ugs-no-source");
			RecordingProcessRunner runner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(runner, null);
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS without source", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(runner.AwaitableLaunch);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Contains("Nothing was removed", item.Pending?.Message ?? item.LifecycleError, StringComparison.Ordinal);
		}

		// UGS explains a failed removal in its output, which tells the user more than the exit code.
		[Fact]
		public async Task UgsNonzeroExitKeepsTheReportedFailure()
		{
			ToolId toolId = new ToolId("ugs-nonzero-exit");
			TaskCompletionSource<int> exitCode = new TaskCompletionSource<int>();
			exitCode.SetResult(1);
			RecordingProcessRunner runner = new RecordingProcessRunner(new ControlledProcessHandle(new TaskCompletionSource(), exitCode))
			{
				OutputMessage = "Exception while removing tool 11111111-1111-1111-1111-111111111111: Unable to create process (code 0x00000002)",
			};
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(runner, (_, _) => Task.CompletedTask);
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS nonzero exit", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Contains("Unable to create process", item.Pending?.Message, StringComparison.Ordinal);
			Assert.True(item.Pending?.ShowLogLink);
		}

		// Removal is only confirmed by the tool's GUID, so a UGS tool without one must not be removed at all.
		[Fact]
		public async Task UgsRemovalWithoutAToolIdentityRemovesNothing()
		{
			ToolId toolId = new ToolId("ugs-no-identity");
			RecordingProcessRunner runner = new RecordingProcessRunner();
			int verifications = 0;
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(runner, (_, _) => { verifications++; return Task.CompletedTask; });
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			CurrentToolDeploymentInfo current = MakeCurrent("1.0", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS without identity", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(runner.AwaitableLaunch);
			Assert.Equal(0, verifications);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Contains("Nothing was removed", item.Pending?.Message ?? item.LifecycleError, StringComparison.Ordinal);
		}

		// ugs tools -Uninstall also updates every other tool, so their failures must not fail a removal that worked
		[Fact]
		public async Task UgsFailureOfAnotherToolDoesNotFailThisRemoval()
		{
			ToolId toolId = new ToolId("ugs-other-failure");
			RecordingProcessRunner runner = new RecordingProcessRunner { OutputMessage = "Exception while updating tool: The process cannot access the file" };
			int verifications = 0;
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(runner, (_, _) => { verifications++; return Task.CompletedTask; });
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS removal", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(1, verifications);
			Assert.Null(item.Current);
			Assert.False(item.Pending?.Failed ?? false);
		}

		[Fact]
		public async Task UgsZeroExitMustWaitForVerificationBeforeClearingCurrentAndRefreshing()
		{
			ToolId toolId = new ToolId("ugs-verification-wait");
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource verified = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(new RecordingProcessRunner(), async (_, token) =>
			{
				started.TrySetResult();
				await verified.Task.WaitAsync(token);
			});
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS verification", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			AsyncEvent refreshEvent = (AsyncEvent)typeof(ToolCatalog).GetField("_updateEvent", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(catalog)!;
			Task refresh = refreshEvent.Task;
			item.Uninstall();
			object task = GetDeploymentTask(catalog, toolId);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
				catalog.UpdateMainThread();
				Assert.NotNull(item.Current);
				Assert.False(refresh.IsCompleted);
			}
			finally
			{
				verified.TrySetResult();
				await WaitForDeploymentTaskAsync(task);
			}
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.True(refresh.IsCompleted);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UgsUnverifiedOrCancelledRemovalRetainsCurrent(bool cancelled)
		{
			ToolId toolId = new ToolId("ugs-unverified-removal");
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(new RecordingProcessRunner(), (_, _) => cancelled
				? Task.FromException(new OperationCanceledException())
				: Task.FromException(new UnrealGameSyncCommandException("UGS still reports this tool as installed.")));
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS unverified", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.True(item.Pending?.Failed);
		}

		[Fact]
		public async Task UgsRemovalWithoutAVerificationSourceFailsClosed()
		{
			ToolId toolId = new ToolId("ugs-no-verifier");
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(new RecordingProcessRunner(), null);
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } };
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS missing source", current: MakeCurrent("11111111-1111-1111-1111-111111111111", config), source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.NotNull(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.Contains("cannot be verified", item.Pending?.Message);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UgsRemovalWithoutAnObservableCommandFailsBeforeStartingAProcess(bool elevated)
		{
			ToolId toolId = new ToolId("ugs-unobservable-removal");
			RecordingProcessRunner runner = new RecordingProcessRunner();
			int verifications = 0;
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(runner, (_, _) => { verifications++; return Task.CompletedTask; });
			ToolConfig config = new ToolConfig { RequiresElevation = elevated, UninstallCommand = elevated ? new ToolCommand { FileName = "ugs.exe" } : null };
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", config);
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS unobservable", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(current.Id, item.Current?.Id);
			Assert.True(item.Pending?.Failed);
			Assert.Null(runner.AwaitableLaunch);
			Assert.Equal(0, verifications);
		}

		[Fact]
		public async Task OrdinaryToolUninstallDoesNotInterpretOutputAsUgsOrRequireItsVerifier()
		{
			ToolId toolId = new ToolId("ordinary-uninstall");
			RecordingProcessRunner runner = new RecordingProcessRunner { OutputMessage = "Exception while removing tool is ordinary application output" };
			int verifications = 0;
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(runner, (_, _) =>
			{
				verifications++;
				return Task.FromException(new UnrealGameSyncCommandException("Must not verify non-UGS tools."));
			});
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "uninstall.exe" } };
			ApplyAndFlush(catalog, MakeTool(toolId, "Ordinary tool", current: MakeCurrent(config: config)));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.NotNull(runner.AwaitableLaunch);
			Assert.Null(item.Current);
			Assert.Null(item.Pending);
			Assert.Equal(0, verifications);
		}

		[Fact]
		public async Task UgsExternalUninstallRunsWithoutToolboxDeploymentDirectory()
		{
			ToolId toolId = new ToolId("ugs-external-uninstall");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b0"));
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "11111111-1111-1111-1111-111111111111", null,
				new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs", Arguments = new List<string> { "tools", "-Uninstall=11111111-1111-1111-1111-111111111111" } } });
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "Externally Managed UGS Tool", current: current, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.NotNull(processRunner.AwaitableLaunch);
			Assert.Null(item.Current);
			Assert.False(DirectoryReference.Exists(_toolsDir));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task LegacyUgsUpdatePreservesRemovalAndLeavesExistingFilesUntouched(bool restartBeforeRemoval)
		{
			// Old synthetic folders do not make UGS installations Toolbox-owned.
			ToolId toolId = new ToolId("legacy-ugs-update-remove");
			ToolDeploymentId previousId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b4"));
			ToolDeploymentId updatedId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b5"));
			string toolGuid = "11111111-1111-1111-1111-111111111111";
			DirectoryReference legacyDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), previousId.ToString());
			DirectoryReference updatedDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), updatedId.ToString());
			DirectoryReference.CreateDirectory(legacyDirectory);
			FileReference legacyManifest = FileReference.Combine(legacyDirectory, "Toolbox.json");
			string manifest = "{\"hidden\":true,\"uninstallCommand\":{\"fileName\":\"ugs\"}}";
			FileReference.WriteAllText(legacyManifest, manifest);
			FileReference sentinel = FileReference.Combine(legacyDirectory, "settings.ini");
			FileReference.WriteAllText(sentinel, "preserve legacy tool data");
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Legacy UGS Tool",
						current = new { id = previousId.ToString(), version = toolGuid },
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
					}
				}
			}));

			bool updateCalled = false;
			MarketplaceToolDeployment updated = MakeMarketplaceDeployment(updatedId.ToString(), toolGuid, _ => updateCalled = true);
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();

			void AssertLegacyFilesUntouched(ToolCatalog catalog)
			{
				Assert.True(catalog.CleanupOnce());
				Assert.Equal(manifest, FileReference.ReadAllText(legacyManifest));
				Assert.Equal("preserve legacy tool data", FileReference.ReadAllText(sentinel));
				Assert.False(DirectoryReference.Exists(updatedDirectory));
			}

			async Task VerifyRemovalAsync(ToolCatalog catalog)
			{
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Null(Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir);
				item.Uninstall();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

				CapturedLaunch launch = Assert.IsType<CapturedLaunch>(processRunner.AwaitableLaunch);
				Assert.Equal(OperatingSystem.IsWindows() ? "ugs.exe" : "ugs", Path.GetFileName(launch.Executable));
				Assert.Equal(new[] { "tools", $"-Uninstall={toolGuid}" }, launch.Arguments);
				Assert.Null(item.Current);
				Assert.Null(item.Pending);
				AssertLegacyFilesUntouched(catalog);
			}

			{
				await using ToolCatalog catalog = CreateCatalog(processRunner, marketplace);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				CurrentToolDeploymentInfo previous = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(legacyDirectory, previous.Dir);
				Assert.NotNull(previous.Config.UninstallCommand);
				ApplyAndFlush(catalog, MakeTool(toolId, "Legacy UGS Tool", latest: updated, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));

				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

				Assert.True(updateCalled);
				Assert.Null(item.Pending);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(updatedId, current.Id);
				Assert.Same(previous.Config.UninstallCommand, current.Config.UninstallCommand);
				Assert.Null(current.Dir);
				Assert.Null(processRunner.AwaitableLaunch);
				AssertLegacyFilesUntouched(catalog);
				if (!restartBeforeRemoval)
				{
					await VerifyRemovalAsync(catalog);
				}
			}

			if (restartBeforeRemoval)
			{
				await using ToolCatalog restartedCatalog = CreateCatalog(processRunner, marketplace);
				await VerifyRemovalAsync(restartedCatalog);
			}
		}

		[Fact]
		public async Task UgsLifecycleUsesBuiltInSyntheticRootWithoutDialogMarkerOrManagedCleanup()
		{
			ToolId toolId = new ToolId("ugs-delegated-lifecycle");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000122"));
			ToolDeploymentId staleDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000123"));
			int cleanupRequests = 0;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0", directory =>
			{
				Assert.Equal(DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString()).FullName, directory.FullName);
				Assert.False(File.Exists(Path.Combine(Directory.GetParent(directory.FullName)!.FullName, ManagedToolStorage.MarkerFileName)));
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			DirectoryReference staleDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), staleDeploymentId.ToString());
			DirectoryReference.CreateDirectory(staleDirectory);

			await using ToolCatalog catalog = CreateCatalog(() => Interlocked.Increment(ref cleanupRequests));
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Delegated Lifecycle", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.False(item.SupportsManagedRootSelection);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref cleanupRequests));
			Assert.Null(item.ManagedToolsRoot);
			Assert.Equal(DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString()), item.Current?.Dir);
			Assert.False(File.Exists(Path.Combine(ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, toolId).FullName, ManagedToolStorage.MarkerFileName)));
			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(item.Current?.Dir?.FullName));
			Assert.True(Directory.Exists(staleDirectory.FullName));
		}

		[Fact]
		public async Task UgsInstallRejectsLinkedSyntheticDeploymentBeforeExtraction()
		{
			ToolId toolId = new ToolId("ugs-linked-synthetic-deployment");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000140"));
			DirectoryReference toolDirectory = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, toolId);
			DirectoryReference.CreateDirectory(toolDirectory);
			string targetDirectory = Path.Combine(_tempRoot.FullName, "UgsLinkedSyntheticDeploymentTarget");
			Directory.CreateDirectory(targetDirectory);
			string sentinel = Path.Combine(targetDirectory, "sentinel.txt");
			File.WriteAllText(sentinel, "do not extract");
			string deploymentPath = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId).FullName;
			CreateDirectorySymbolicLinkOrSkip(deploymentPath, targetDirectory);
			bool extractCalled = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0", directory =>
			{
				Volatile.Write(ref extractCalled, true);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Linked Synthetic Deployment", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.False(Volatile.Read(ref extractCalled));
			Assert.Equal("do not extract", File.ReadAllText(sentinel));
			Assert.False(File.Exists(Path.Combine(targetDirectory, "Toolbox.json")));
			Assert.Null(item.Current);
			Assert.Null(item.ManagedToolsRoot);
			Assert.NotNull(item.LifecycleError);
		}

		[Fact]
		public async Task UgsCleanupPreservesPendingAndLegacyDeployments()
		{
			ToolId toolId = new ToolId("ugs-pending-cleanup");
			ToolDeploymentId pendingDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000137"));
			ToolDeploymentId staleDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000138"));
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment pendingDeployment = new MarketplaceToolDeployment(pendingDeploymentId, "1.0")
			{
				ExtractAsync = async (directory, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				}
			};
			DirectoryReference pendingDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), pendingDeploymentId.ToString());
			DirectoryReference staleDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), staleDeploymentId.ToString());
			DirectoryReference.CreateDirectory(staleDirectory);

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Pending Cleanup", latest: pendingDeployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.True(item.Pending is { Failed: false, Deployment: not null });
			Assert.True(Directory.Exists(pendingDirectory.FullName));
			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(pendingDirectory.FullName));
			Assert.True(Directory.Exists(staleDirectory.FullName));

			releaseExtract.TrySetResult();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
		}

		[Fact]
		public async Task UgsCleanupLeavesAllDeploymentChildrenUntouched()
		{
			ToolId toolId = new ToolId("ugs-unknown-cleanup-children");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000141"));
			ToolDeploymentId pendingDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000142"));
			ToolDeploymentId obsoleteDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000143"));
			ToolDeploymentId deadDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000144"));
			DirectoryReference toolDirectory = ManagedToolStorage.GetToolDirectory(_toolsDir.FullName, toolId);
			DirectoryReference currentDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, currentDeploymentId);
			DirectoryReference pendingDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, pendingDeploymentId);
			DirectoryReference obsoleteDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, obsoleteDeploymentId);
			DirectoryReference deadDirectory = new DirectoryReference(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deadDeploymentId).FullName + ".dead");
			string unknownDirectory = Path.Combine(toolDirectory.FullName, "unknown-deployment");
			string unknownDeadDirectory = Path.Combine(toolDirectory.FullName, "unknown-deployment.dead");
			string unknownSentinel = Path.Combine(unknownDirectory, "sentinel.txt");
			string unknownDeadSentinel = Path.Combine(unknownDeadDirectory, "sentinel.txt");
			DirectoryReference.CreateDirectory(currentDirectory);
			DirectoryReference.CreateDirectory(pendingDirectory);
			DirectoryReference.CreateDirectory(obsoleteDirectory);
			DirectoryReference.CreateDirectory(deadDirectory);
			Directory.CreateDirectory(unknownDirectory);
			Directory.CreateDirectory(unknownDeadDirectory);
			File.WriteAllText(unknownSentinel, "do not delete");
			File.WriteAllText(unknownDeadSentinel, "do not delete");
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(currentDeploymentId, "1.0", currentDirectory, new ToolConfig());

			await using ToolCatalog catalog = CreateCatalog();
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Unknown Cleanup Children", current: current, source: source));
			SetWorkerPendingWithoutUpdatingMainThread(catalog, toolId, new PendingToolDeploymentInfo(false, "Installing", new ToolDeploymentInfo(pendingDeploymentId, "2.0")));

			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(currentDirectory.FullName));
			Assert.True(Directory.Exists(pendingDirectory.FullName));
			Assert.True(Directory.Exists(obsoleteDirectory.FullName));
			Assert.True(Directory.Exists(deadDirectory.FullName));
			Assert.Equal("do not delete", File.ReadAllText(unknownSentinel));
			Assert.Equal("do not delete", File.ReadAllText(unknownDeadSentinel));
		}

		[Fact]
		public async Task UgsUpdateNeverRunsPreviousUninstallCommand()
		{
			ToolId toolId = new ToolId("ugs-update-with-uninstall-command");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000124"));
			ToolDeploymentId updatedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000125"));
			DirectoryReference previousDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), previousDeploymentId.ToString());
			DirectoryReference.CreateDirectory(previousDirectory);
			CurrentToolDeploymentInfo previous = new CurrentToolDeploymentInfo(
				previousDeploymentId,
				"1.0",
				previousDirectory,
				new ToolConfig { UninstallCommand = new ToolCommand { FileName = $"missing-ugs-uninstall-{Guid.NewGuid():N}.exe" } });
			MarketplaceToolDeployment updated = MakeMarketplaceDeployment(updatedDeploymentId.ToString(), "2.0");

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Update Without Uninstall", current: previous, latest: updated, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(updatedDeploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.Null(item.Pending);
		}

		[Fact]
		public async Task ManualAndAutomaticUpdatesRejectUnwritableRootBeforeQueueing()
		{
			ToolId toolId = new ToolId("unwritable-root-update");
			ToolDeploymentId currentDeployment = new ToolDeploymentId(BinaryId.Parse("000000000000000000000101"));
			string root = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(root, toolId, out string? error), error);
			DirectoryReference currentDirectory = ManagedToolStorage.GetDeploymentDirectory(root, toolId, currentDeployment);
			DirectoryReference.CreateDirectory(currentDirectory);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, currentDeployment, ManagedToolsRoot: root));

			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				managedToolWritableProbe: (string _, out string? writableError) =>
				{
					writableError = "The test root is not writable.";
					return false;
				});
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000102", "2.0");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Unwritable Root", latest: latest, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));

			catalog.AutoUpdate = true;
			ApplyAndFlush(catalog, MakeTool(toolId, "Unwritable Root", latest: latest, source: source));
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal("The test root is not writable.", item.LifecycleError);
		}

		[Fact]
		public async Task UninstallRejectsUnwritableRootBeforeQueueing()
		{
			ToolId toolId = new ToolId("unwritable-root-uninstall");
			ToolDeploymentId currentDeployment = new ToolDeploymentId(BinaryId.Parse("000000000000000000000103"));
			string root = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(root, toolId, out string? error), error);
			DirectoryReference currentDirectory = ManagedToolStorage.GetDeploymentDirectory(root, toolId, currentDeployment);
			DirectoryReference.CreateDirectory(currentDirectory);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(toolId, currentDeployment, ManagedToolsRoot: root));

			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				managedToolWritableProbe: (string _, out string? writableError) =>
				{
					writableError = "The test root is not writable.";
					return false;
				});
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal("The test root is not writable.", item.LifecycleError);
		}

		[Fact]
		public async Task CachedMarketplaceDeploymentCannotInstallUntilLiveRefresh()
		{
			ToolId toolId = new ToolId("cached-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000020"));
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Cached Tool",
						description = "Cached metadata",
						latestMarketplace = new { id = deploymentId.ToString(), version = "2.0" },
					}
				}
			});
			FileReference.WriteAllText(_configFile, state);

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem cachedItem = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.NotNull(cachedItem.Latest);
			Assert.False(cachedItem.IsInstallReady);

			ApplyAndFlush(catalog, MakeTool(toolId, "Cached Tool", latest: MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0")));

			IToolCatalogItem refreshedItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(refreshedItem.IsInstallReady);
		}

		[Theory]
		[InlineData(ToolSourceKind.Horde)]
		[InlineData(ToolSourceKind.UnrealGameSync)]
		public async Task CachedInstallRequestsRefreshWithoutDeploymentOrLifecycleError(ToolSourceKind sourceKind)
		{
			ToolId toolId = new ToolId("cached-managed-install");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment() with { IsCached = true };
			ToolSourceInfo source = new ToolSourceInfo(sourceKind, sourceKind.ToString());
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Cached Managed Install", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Null(item.LifecycleError);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task DisabledUnrealGameSyncMarketplaceHidesInstalledToolsAndPrunesUnavailableCachedEntriesEvenWhenPinned()
		{
			// Disabled UGS tools must disappear from the UI while installed state remains available for future recovery.
			ToolId uninstalledId = new ToolId("cached-ugs-tool");
			ToolId pinnedId = new ToolId("pinned-ugs-tool");
			ToolId installedId = new ToolId("installed-ugs-tool");
			ToolDeploymentId uninstalledDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000021"));
			ToolDeploymentId pinnedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000022"));
			ToolDeploymentId installedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000023"));
			DirectoryReference installedDir = DirectoryReference.Combine(_toolsDir, installedId.ToString(), installedDeploymentId.ToString());
			DirectoryReference.CreateDirectory(installedDir);
			FileReference.WriteAllText(FileReference.Combine(installedDir, "Toolbox.json"), "{}");

			DirectoryReference.CreateDirectory(_tempRoot);
			object[] items =
			{
				new
				{
					id = uninstalledId.ToString(),
					name = "Cached UGS Tool",
					description = "Uninstalled UGS tool",
					current = (object?)null,
					latestMarketplace = new { id = uninstalledDeploymentId.ToString(), version = "1.0" },
					sourceKind = ToolSourceKind.UnrealGameSync,
					sourceDetail = "UnrealGameSync",
					isPinned = false,
				},
				new
				{
					id = pinnedId.ToString(),
					name = "Pinned UGS Tool",
					description = "Pinned UGS tool",
					current = (object?)null,
					latestMarketplace = new { id = pinnedDeploymentId.ToString(), version = "1.0" },
					sourceKind = ToolSourceKind.UnrealGameSync,
					sourceDetail = "UnrealGameSync",
					isPinned = true,
				},
				new
				{
					id = installedId.ToString(),
					name = "Installed UGS Tool",
					description = "Installed UGS tool",
					current = (object)new { id = installedDeploymentId.ToString(), version = "1.0" },
					latestMarketplace = new { id = installedDeploymentId.ToString(), version = "1.0" },
					sourceKind = ToolSourceKind.UnrealGameSync,
					sourceDetail = "UnrealGameSync",
					isPinned = false,
				},
			};
			string state = JsonSerializer.Serialize(new { autoUpdate = false, items });
			FileReference.WriteAllText(_configFile, state);

			await using ToolCatalog catalog = CreateCatalog();
			IReadOnlyList<IToolCatalogItem> catalogItems = ((IToolCatalog)catalog).Items;

			Assert.DoesNotContain(catalogItems, item => item.Id == uninstalledId);
			Assert.DoesNotContain(catalogItems, item => item.Id == pinnedId);
			Assert.DoesNotContain(catalogItems, item => item.Id == installedId);

			// The startup reconciliation must survive shutdown before the asynchronous refresh saves state.
			byte[]? persistedData = FileTransaction.ReadAllBytes(_configFile);
			Assert.NotNull(persistedData);
			using JsonDocument persistedState = JsonDocument.Parse(persistedData);
			JsonElement[] persistedItems = persistedState.RootElement.GetProperty("items").EnumerateArray().ToArray();
			Assert.DoesNotContain(persistedItems, item => item.GetProperty("id").GetString() == uninstalledId.ToString());
			Assert.DoesNotContain(persistedItems, item => item.GetProperty("id").GetString() == pinnedId.ToString());
			JsonElement persistedInstalledItem = Assert.Single(persistedItems, item => item.GetProperty("id").GetString() == installedId.ToString());
			Assert.NotEqual(JsonValueKind.Null, persistedInstalledItem.GetProperty("current").ValueKind);
			Assert.Equal(JsonValueKind.Null, persistedInstalledItem.GetProperty("latestMarketplace").ValueKind);
		}

		[Fact]
		public async Task SuccessfulUninstallRemovesPinnedItemWithoutAvailableDeployment()
		{
			// A pin controls ordering only. It must not leave a dead card after the last usable deployment is removed.
			ToolId toolId = new ToolId("pinned-unavailable-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			TaskCompletionSource commandStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<int> commandExitCode = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingProcessRunner processRunner = new RecordingProcessRunner(new ControlledProcessHandle(commandStarted, commandExitCode));
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "uninstall.exe" } };

			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();
			await using ToolCatalog catalog = CreateCatalog(processRunner, marketplace);
			ApplyAndFlush(catalog, MakeTool(toolId, "Pinned Unavailable Tool", current: MakeCurrent("11111111-1111-1111-1111-111111111111", config), source: source));
			catalog.SetPinned(toolId, true);
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.IsPinned);
			Assert.Null(item.Latest);
			item.Uninstall();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				await commandStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				// UGS can stop reporting the tool before its uninstall process finishes.
				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
				catalog.UpdateMainThread();
				Assert.Same(item, Assert.Single(((IToolCatalog)catalog).Items));
			}
			finally
			{
				commandExitCode.TrySetResult(0);
				await WaitForDeploymentTaskAsync(deploymentTask);
			}
			catalog.UpdateMainThread();

			Assert.Empty(((IToolCatalog)catalog).Items);
			byte[]? persistedData = FileTransaction.ReadAllBytes(_configFile);
			Assert.NotNull(persistedData);
			using JsonDocument persistedState = JsonDocument.Parse(persistedData);
			Assert.Empty(persistedState.RootElement.GetProperty("items").EnumerateArray().ToArray());
		}

		[Fact]
		public async Task FailedUgsUninstallRemainsVisibleWhileDiscoveryStillReportsInstalled()
		{
			// A failed removal must retain the installation while UGS still reports it as installed.
			ToolId toolId = new ToolId("failed-uninstall-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ToolConfig config = new ToolConfig
			{
				UninstallCommand = new ToolCommand { FileName = $"missing-uninstall-{Guid.NewGuid():N}.exe" }
			};

			// A verifier lets the removal get past its preconditions, so it fails at the missing executable this test is about
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(new ProcessRunner(), (_, _) => Task.CompletedTask);
			MarketplaceTool installedTool = MakeTool(toolId, "Failed Uninstall Tool", current: MakeCurrent("11111111-1111-1111-1111-111111111111", config), source: source);
			catalog.SetMarketplaceTools(new[] { installedTool }, new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			catalog.SetMarketplaceTools(new[] { installedTool }, new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();

			IToolCatalogItem retainedItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(toolId, retainedItem.Id);
			Assert.NotNull(retainedItem.Current);
			Assert.True(retainedItem.Pending?.Failed);
		}

		[Fact]
		public async Task ShutdownWaitsForSuccessfulUninstallStateWrite()
		{
			ToolId toolId = new ToolId("uninstall-shutdown-race-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			TaskCompletionSource commandStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<int> commandExitCode = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingProcessRunner processRunner = new RecordingProcessRunner(new ControlledProcessHandle(commandStarted, commandExitCode));
			ToolConfig config = new ToolConfig { UninstallCommand = new ToolCommand { FileName = "uninstall.exe" } };
			TaskCompletionSource stateWriteStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseStateWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			CatalogStateWriter stateWriter = async (file, data, cancellationToken) =>
			{
				using JsonDocument state = JsonDocument.Parse(data);
				if (state.RootElement.GetProperty("items").GetArrayLength() == 0)
				{
					stateWriteStarted.TrySetResult();
					await releaseStateWrite.Task.WaitAsync(cancellationToken);
				}
				FileReference.WriteAllBytes(file, data);
			};

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter, processRunner: processRunner);
			ApplyAndFlush(catalog, MakeTool(toolId, "Uninstall Shutdown Race", current: MakeCurrent("11111111-1111-1111-1111-111111111111", config), source: source));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			try
			{
				await commandStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
				commandExitCode.TrySetResult(0);
				await stateWriteStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));

				Task stopTask = catalog.StopAsync(CancellationToken.None);
				Assert.False(stopTask.IsCompleted);
				releaseStateWrite.TrySetResult();
				await stopTask.WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				commandExitCode.TrySetResult(0);
				releaseStateWrite.TrySetResult();
			}
		}

		[Fact]
		public async Task StopCancelsAndAwaitsDeploymentQueuedByInFlightMarketplacePoll()
		{
			ToolId toolId = new ToolId("late-shutdown-deployment");
			TaskCompletionSource extractionStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtraction = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment current = MakeMarketplaceDeployment("000000000000000000000001", "1.0");
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = async (directory, cancellationToken) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					extractionStarted.TrySetResult();
					using CancellationTokenRegistration registration = cancellationToken.Register(cancellationObserved.SetResult);
					await releaseExtraction.Task;
				},
			};
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { }, ignoreCancellation: true);
			ToolCatalog catalog = CreateCatalog(marketplace);

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Late Shutdown Deployment", current: MakeCurrent(), latest: current));
				catalog.Start();
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(30));

				Task stop = catalog.StopAsync(CancellationToken.None);
				marketplace.Complete(MakeTool(toolId, "Late Shutdown Deployment", latest: latest));
				await extractionStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				object deploymentTask = GetDeploymentTask(catalog, toolId);
				await cancellationObserved.Task.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.False(stop.IsCompleted);
				releaseExtraction.TrySetResult();
				await stop.WaitAsync(TimeSpan.FromSeconds(30));
				await WaitForDeploymentTaskAsync(deploymentTask);
			}
			finally
			{
				releaseExtraction.TrySetResult();
				marketplace.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task DisabledUnrealGameSyncMarketplacePrunesStaleCacheWhenStartupPersistenceFails()
		{
			// A failed cache rewrite must not prevent startup after stale UGS state has been removed in memory.
			ToolId toolId = new ToolId("cached-ugs-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000024"));
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Cached UGS Tool",
						description = "Uninstalled UGS tool",
						current = (object?)null,
						latestMarketplace = new { id = deploymentId.ToString(), version = "1.0" },
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
						isPinned = false,
					},
				}
			});
			FileReference.WriteAllText(_configFile, state);
			Directory.CreateDirectory(_configFile.FullName + ".incoming");

			await using ToolCatalog catalog = CreateCatalog();

			Assert.Empty(((IToolCatalog)catalog).Items);
		}

		[Fact]
		public async Task RetainedRootSerializesWhenCurrentIsNull()
		{
			string managedRoot = Path.Combine(_tempRoot.FullName, "RetainedRoot");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = "retained-root-tool",
						name = "Retained Root Tool",
						description = "Retains a managed root after uninstall.",
						managedToolsRoot = managedRoot,
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
					}
				}
			}));

			await using ToolCatalog catalog = CreateCatalog();
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement item = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(managedRoot, item.GetProperty("managedToolsRoot").GetString());
		}

		[Fact]
		public async Task PerToolRootRoundTripsAndReconstructsTheSameDeploymentDirectory()
		{
			ToolId toolId = new ToolId("per-tool-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000101"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedTools");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), "{ \"runCommand\": { \"fileName\": \"SampleTool.exe\" } }");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Per Tool Root",
						description = "Uses a recorded managed root.",
						current = new { id = deploymentId.ToString(), version = "1.0" },
						managedToolsRoot = managedRoot,
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
					}
				}
			}));

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentDirectory, current.Dir);
			Assert.Equal("SampleTool.exe", current.Config.RunCommand?.FileName);

			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(managedRoot, savedItem.GetProperty("managedToolsRoot").GetString());
		}

		[Fact]
		public async Task GlobalDefaultChangeDoesNotRedirectAnExistingDeployment()
		{
			ToolId toolId = new ToolId("stable-per-tool-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000102"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "OriginalRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), "{ \"runCommand\": { \"fileName\": \"SampleTool.exe\" } }");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));
			DirectoryReference changedDefault = DirectoryReference.Combine(_tempRoot, "ChangedDefault");

			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(ManagedToolStorage.ProbeRoot, ManagedToolStorage.ProbePath, changedDefault);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(deploymentDirectory, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir);
		}

		[Fact]
		public async Task LegacyCurrentWithoutManagedRootStaysUnderBuiltInRoot()
		{
			ToolId toolId = new ToolId("legacy-built-in-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000103"));
			DirectoryReference.CreateDirectory(_toolsDir);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), "{ \"runCommand\": { \"fileName\": \"SampleTool.exe\" } }");
			WriteState(new PersistedToolState(toolId, deploymentId));

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(deploymentDirectory, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir);
			Assert.Equal(_toolsDir.FullName, item.ManagedToolsRoot);

			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(_toolsDir.FullName, savedItem.GetProperty("managedToolsRoot").GetString());
		}

		[Theory]
		[InlineData(ToolSourceKind.GitHub)]
		[InlineData(ToolSourceKind.Horde)]
		[InlineData(ToolSourceKind.External)]
		public async Task RetainedRootSurvivesMarketplaceRemovalWithoutLeavingAnEmptyCard(ToolSourceKind sourceKind)
		{
			// Remember the reinstall location without displaying a pinned card that has no available actions.
			ToolId toolId = new ToolId("retained-root-pruning");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000104"));
			ToolSourceInfo source = new ToolSourceInfo(sourceKind, "Test marketplace");
			string managedRoot = Path.Combine(_tempRoot.FullName, "RetainedRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, IncludeCurrent: false, IsPinned: true,
				ManagedToolsRoot: managedRoot, SourceKind: source.Kind, SourceDetail: source.Detail));

			await using (ToolCatalog catalog = CreateCatalog())
			{
				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { source });
				catalog.UpdateMainThread();
				Assert.Empty(((IToolCatalog)catalog).Items);
				await SaveStateAsync(catalog);
			}

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(managedRoot, savedItem.GetProperty("managedToolsRoot").GetString());

			await using ToolCatalog restartedCatalog = CreateCatalog();
			restartedCatalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { source });
			restartedCatalog.UpdateMainThread();
			Assert.Empty(((IToolCatalog)restartedCatalog).Items);

			ApplyAndFlush(restartedCatalog, MakeTool(toolId, "Relisted Tool", latest: MakeMarketplaceDeployment(), source: source));
			IToolCatalogItem relistedItem = Assert.Single(((IToolCatalog)restartedCatalog).Items);
			Assert.Equal(managedRoot, relistedItem.ManagedToolsRoot);
			Assert.True(relistedItem.IsPinned);
			Assert.True(relistedItem.IsInstallReady);
		}

		[Fact]
		public async Task UninstallCommandUsesPersistedDeploymentDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to verify the uninstall working directory.");

			ToolId toolId = new ToolId("persisted-root-uninstall-command");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			File.WriteAllText(Path.Combine(deploymentDirectory.FullName, "Toolbox.json"), """
				{
				  "uninstallCommand": {
				    "fileName": "cmd.exe",
				    "arguments": ["/c", "cd > uninstalled.txt"]
				  }
				}
				""");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(File.Exists(Path.Combine(deploymentDirectory.FullName, "uninstalled.txt")));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task InvalidRuntimeManifestPreservesCurrentAndSetsLifecycleError()
		{
			ToolId toolId = new ToolId("invalid-runtime-manifest-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000146"));
			DirectoryReference deploymentDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			File.WriteAllBytes(Path.Combine(deploymentDirectory.FullName, "Tool.msi"), Array.Empty<byte>());
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), """
				{
				  "installer": {
				    "type": "msi",
				    "path": "Tool.msi",
				    "productCode": "11111111-2222-4333-8444-555555555555"
				  },
				  "runCommand": { "fileName": "must-not-launch.exe" },
				  "toolExtensions": [
				    { "host": "test-host", "kind": "test-kind", "id": "must-not-load" }
				  ],
				  "installedVersion": {
				    "windowsFileVersionPath": "Tool.exe",
				    "windowsArpDisplayVersion": {
				      "hive": "currentUser",
				      "view": "registry64",
				      "key": "Sample"
				    }
				  }
				}
				""");
			WriteState(new PersistedToolState(toolId, deploymentId));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.NotNull(item.LifecycleError);
			Assert.Null(current.Config.Installer);
			Assert.Null(current.Config.RunCommand);
			Assert.Null(current.Config.ToolExtensions);
			Assert.Null(current.Config.InstalledVersion);
			Assert.Empty(item.ToolExtensions);
		}

		[Fact]
		public async Task RuntimeValidationPrecedesMsiManifestRead()
		{
			ToolId toolId = new ToolId("runtime-validation-before-msi-read-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000149"));
			DirectoryReference deploymentDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), """
				{
				  "installer": {
				    "type": "msi",
				    "path": "Missing.msi",
				    "productCode": "11111111-2222-4333-8444-555555555555"
				  },
				  "runCommand": { "fileName": "must-not-launch.exe" },
				  "installedVersion": {
				    "windowsFileVersionPath": "Tool.exe",
				    "windowsArpDisplayVersion": {
				      "hive": "currentUser",
				      "view": "registry64",
				      "key": "Sample"
				    }
				  }
				}
				""");
			WriteState(new PersistedToolState(toolId, deploymentId));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal("Toolbox.json is invalid: installedVersion: Exactly one installed-version authority is required.", item.LifecycleError);
		}

		[Fact]
		public async Task StrictMsiRuntimeManifestErrorIsConciseAndDoesNotExposePath()
		{
			ToolId toolId = new ToolId("strict-msi-runtime-manifest-error-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000150"));
			DirectoryReference deploymentDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), """
				{
				  "installer": {
				    "type": "msi",
				    "path": "Missing.msi",
				    "productCode": "11111111-2222-4333-8444-555555555555"
				  },
				  "runCommand": { "fileName": "must-not-launch.exe" }
				}
				""");
			WriteState(new PersistedToolState(toolId, deploymentId));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.Equal("MSI installer manifest has invalid field 'installer.path': must be an existing contained relative .msi file", item.LifecycleError);
			Assert.DoesNotContain(deploymentDirectory.FullName, item.LifecycleError);
		}

		[Fact]
		public async Task MalformedRuntimeManifestPreservesCurrentAndSetsLifecycleError()
		{
			ToolId toolId = new ToolId("malformed-runtime-manifest-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000147"));
			DirectoryReference deploymentDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), """
				{
				  "installer": { "type": "msi", "path": "Tool.msi", "productCode": "11111111-2222-4333-8444-555555555555" },
				  "runCommand": { "fileName": "must-not-launch.exe" },
				  "toolExtensions": [ { "host": "test-host", "kind": "test-kind", "id": "must-not-load" } ],
				  "installedVersion": { "windowsFileVersionPath": "Tool.exe" }
				""");
			WriteState(new PersistedToolState(toolId, deploymentId));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.Equal("Toolbox.json is malformed.", item.LifecycleError);
			Assert.Null(current.Config.Installer);
			Assert.Null(current.Config.RunCommand);
			Assert.Null(current.Config.ToolExtensions);
			Assert.Null(current.Config.InstalledVersion);
			Assert.Empty(item.ToolExtensions);
		}

		[Theory]
		[InlineData(ToolSourceKind.Horde)]
		[InlineData(ToolSourceKind.GitHub)]
		[InlineData(ToolSourceKind.External)]
		public async Task ForgetInstallationPersistsRecoveryAndAllowsNewInstallLocation(ToolSourceKind sourceKind)
		{
			ToolId toolId = new ToolId("missing-installation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			string missingRoot = Path.Combine(_tempRoot.FullName, "MissingRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: missingRoot, SourceKind: sourceKind, IsPinned: true));
			int cleanupRequests = 0;
			await using (ToolCatalog catalog = CreateCatalog(() => cleanupRequests++))
			{
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.True(item.CanForgetInstallation);
				await item.ForgetInstallationAsync(Assert.IsType<CurrentToolDeploymentInfo>(item.Current));
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				Assert.Null(item.Current);
				Assert.Null(item.ManagedToolsRoot);
				Assert.Null(item.LifecycleError);
				Assert.Null(item.Pending);
				Assert.True(item.IsPinned);
				Assert.Equal(1, cleanupRequests);
				Assert.False(Directory.Exists(missingRoot));
			}

			await using ToolCatalog reloaded = CreateCatalog(() => { });
			IToolCatalogItem recovered = Assert.Single(((IToolCatalog)reloaded).Items);
			Assert.Null(recovered.Current);
			Assert.Null(recovered.ManagedToolsRoot);
			ToolSourceInfo source = new ToolSourceInfo(sourceKind, "Test marketplace");
			ApplyAndFlush(reloaded, MakeTool(toolId, "Recovered tool", latest: MakeMarketplaceDeployment(), source: source));
			string newRoot = Path.Combine(_tempRoot.FullName, "NewRoot");
			await recovered.InstallAsync(new ManagedToolInstallRequest(newRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(reloaded, toolId));
			Assert.NotNull(recovered.Current);
			Assert.Equal(newRoot, recovered.ManagedToolsRoot);
		}

		[Fact]
		public async Task ForgetInstallationRechecksMissingDeploymentAfterConfirmation()
		{
			ToolId toolId = new ToolId("restored-installation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			string root = Path.Combine(_tempRoot.FullName, "RestoredRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: root));
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo expected = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.True(item.CanForgetInstallation);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(root, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			File.WriteAllText(Path.Combine(deploymentDirectory.FullName, "keep.txt"), "Keep the restored installation");

			await Assert.ThrowsAsync<InvalidOperationException>(() => item.ForgetInstallationAsync(expected));
			Assert.Same(expected, item.Current);
			Assert.True(File.Exists(Path.Combine(deploymentDirectory.FullName, "keep.txt")));

			// The root still exists but the deployment was removed while Toolbox was running.
			Directory.Delete(deploymentDirectory.FullName, recursive: true);
			Assert.True(item.CanForgetInstallation);
			await item.ForgetInstallationAsync(expected);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Null(item.Current);
			Assert.True(Directory.Exists(root));
		}

		[Theory]
		[InlineData((int)ManagedToolRootAvailability.Inaccessible)]
		[InlineData((int)ManagedToolRootAvailability.Invalid)]
		public async Task ForgetInstallationPreservesUnreachableStorage(int availability)
		{
			ToolId toolId = new ToolId("unreachable-installation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			string root = Path.Combine(_tempRoot.FullName, "UnreachableRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: root));
			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(
				path => new ManagedToolRootStatus(path, (ManagedToolRootAvailability)availability, "Storage is unavailable."),
				_ => throw new InvalidOperationException("Do not inspect an unreachable deployment."));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo expected = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.False(item.CanForgetInstallation);
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.ForgetInstallationAsync(expected));
			Assert.Same(expected, item.Current);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ForgetInstallationPreservesMsiRegistrationEvidence(bool manifestMsi)
		{
			ToolId toolId = new ToolId("missing-msi-installation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			WriteState(new PersistedToolState(toolId, deploymentId,
				ManagedToolsRoot: Path.Combine(_tempRoot.FullName, "MissingMsiRoot"),
				MsiProductId: manifestMsi ? null : LegacyMsiProductCode,
				CurrentMsiProductCode: manifestMsi ? ManifestProductCode : null,
				CurrentMsiManualInstall: manifestMsi ? false : null,
				CurrentMsiRequiresElevation: manifestMsi ? false : null));
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo expected = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.False(item.CanForgetInstallation);
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.ForgetInstallationAsync(expected));
			Assert.Same(expected, item.Current);
		}

		[Fact]
		public async Task ForgetInstallationRejectsStaleConfirmationAndActiveWork()
		{
			ToolId toolId = new ToolId("busy-missing-installation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: Path.Combine(_tempRoot.FullName, "MissingRoot")));
			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo expected = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.ForgetInstallationAsync(expected with { }));
			SetWorkerPendingWithoutUpdatingMainThread(catalog, toolId, new PendingToolDeploymentInfo(false, "Updating", expected));
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.ForgetInstallationAsync(expected));
			Assert.Same(expected, item.Current);
		}

		[Fact]
		public async Task ForgetInstallationPreservesRecordsRequiredByInstalledTools()
		{
			ToolId toolId = new ToolId("required-missing-installation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: Path.Combine(_tempRoot.FullName, "MissingRoot")));
			await using ToolCatalog catalog = CreateCatalog();
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			CurrentToolDeploymentInfo dependent = new CurrentToolDeploymentInfo(deploymentId, "1.0", _tempRoot, new ToolConfig());
			ApplyAndFlush(catalog,
				MakeTool(toolId, "Required tool", source: source),
				MakeTool(new ToolId("dependent"), "Dependent tool", current: dependent, deps: new[] { toolId }, source: source));
			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(candidate => candidate.Id == toolId);
			CurrentToolDeploymentInfo expected = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.False(item.CanForgetInstallation);
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.ForgetInstallationAsync(expected));
			Assert.Same(expected, item.Current);
		}
		[Fact]
		public async Task ForgetInstallationWriteFailureRetainsRecordAndAllowsRetry()
		{
			ToolId toolId = new ToolId("forget-write-failure");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			string root = Path.Combine(_tempRoot.FullName, "MissingRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: root));
			int writes = 0;
			await using ToolCatalog catalog = CreateCatalogWithStateWriter((file, data, _) =>
			{
				if (++writes == 1)
				{
					throw new IOException("Cannot save recovery.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			});
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo expected = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			await Assert.ThrowsAsync<IOException>(() => item.ForgetInstallationAsync(expected));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Same(expected, item.Current);
			Assert.Equal(root, item.ManagedToolsRoot);
			Assert.NotNull(item.LifecycleError);
			Assert.True(item.CanForgetInstallation);
			using (JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.Equal(deploymentId.ToString(), document.RootElement.GetProperty("items")[0].GetProperty("current").GetProperty("id").GetString());
			}
			await item.ForgetInstallationAsync(expected);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task InvalidPersistedRootPreservesCurrentAndExposesLifecycleError()
		{
			ToolId toolId = new ToolId("invalid-persisted-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000105"));
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: "relative-root"));

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Equal("1.0.1", current.Version);
			Assert.Null(current.Dir);
			Assert.NotNull(item.LifecycleError);
			Assert.Equal("relative-root", item.ManagedToolsRoot);
		}

		[Fact]
		public async Task CurrentWithoutDeploymentDirectoryCannotProduceProfiles()
		{
			ToolId toolId = new ToolId("unusable-current-profiles");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000113"));
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(
				deploymentId,
				"1.0",
				null,
				new ToolConfig { RunCommand = new ToolCommand { FileName = "SampleTool.exe" } });
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Unusable Current", current: current));

			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			Assert.Empty(item.GetProfiles());
			Assert.False(item.CanRun);
		}

		[Fact]
		public async Task InaccessiblePersistedRootPreservesArchiveAndMsiStateWithoutManifestRead()
		{
			ToolId toolId = new ToolId("inaccessible-persisted-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000106"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "InaccessibleRoot");
			DirectoryReference expectedDeploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(expectedDeploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(expectedDeploymentDirectory, "Toolbox.json"), "{ invalid json");
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: ManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: false,
				ManagedToolsRoot: managedRoot,
				MsiProductId: LegacyMsiProductCode));

			ManagedToolRootProbe rootProbe = root => new ManagedToolRootStatus(root, ManagedToolRootAvailability.Inaccessible, "Root is inaccessible.");
			ManagedToolPathProbe pathProbe = _ => throw new InvalidOperationException("The deployment path probe must not run for an inaccessible root.");
			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(rootProbe, pathProbe);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Equal("1.0.1", current.Version);
			Assert.Null(current.Dir);
			Assert.Equal("Root is inaccessible.", item.LifecycleError);
			Assert.Equal(managedRoot, item.ManagedToolsRoot);
			Assert.False(DirectoryReference.Exists(_toolsDir));

			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(managedRoot, savedItem.GetProperty("managedToolsRoot").GetString());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.True(savedItem.GetProperty("currentMsiManualInstall").GetBoolean());
			Assert.False(savedItem.GetProperty("currentMsiRequiresElevation").GetBoolean());
			Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("msiProductId").GetString());
		}

		[Fact]
		public async Task AvailableOwnedRootWithMissingArchiveDeploymentClearsOnlyCurrent()
		{
			ToolId archiveToolId = new ToolId("missing-archive-deployment");
			ToolDeploymentId archiveDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000107"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "AvailableRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, archiveToolId, out string? error), error);
			WriteState(new PersistedToolState(archiveToolId, archiveDeploymentId, ManagedToolsRoot: managedRoot));
			string archiveDeploymentPath = ManagedToolStorage.GetDeploymentDirectory(managedRoot, archiveToolId, archiveDeploymentId).FullName;
			ManagedToolPathProbe missingRecordedDeployment = path => ManagedToolStorage.IsSamePath(path, archiveDeploymentPath)
				? ManagedToolRootAvailability.Missing
				: ManagedToolStorage.ProbePath(path);

			await using (ToolCatalog catalog = CreateCatalogWithManagedToolProbes(ManagedToolStorage.ProbeRoot, missingRecordedDeployment))
			{
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Null(item.Current);
				Assert.Null(item.LifecycleError);
			}

			ToolId msiToolId = new ToolId("missing-msi-archive");
			ToolDeploymentId msiDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000108"));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, msiToolId, out error), error);
			WriteState(new PersistedToolState(
				msiToolId,
				msiDeploymentId,
				CurrentMsiProductCode: ManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: false,
				ManagedToolsRoot: managedRoot));
			string msiDeploymentPath = ManagedToolStorage.GetDeploymentDirectory(managedRoot, msiToolId, msiDeploymentId).FullName;
			ManagedToolPathProbe missingMsiDeployment = path => ManagedToolStorage.IsSamePath(path, msiDeploymentPath)
				? ManagedToolRootAvailability.Missing
				: ManagedToolStorage.ProbePath(path);

			await using ToolCatalog msiCatalog = CreateCatalogWithManagedToolProbes(ManagedToolStorage.ProbeRoot, missingMsiDeployment);
			IToolCatalogItem msiItem = Assert.Single(((IToolCatalog)msiCatalog).Items);
			CurrentToolDeploymentInfo msiCurrent = Assert.IsType<CurrentToolDeploymentInfo>(msiItem.Current);
			Assert.Null(msiCurrent.Dir);
			await SaveStateAsync(msiCatalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
		}

		[Fact]
		public async Task UnownedToolDirectoryWithMissingDeploymentPreservesCurrent()
		{
			ToolId toolId = new ToolId("unowned-missing-deployment");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000114"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "AvailableRoot");
			string toolDirectory = ManagedToolStorage.GetToolDirectory(managedRoot, toolId).FullName;
			Directory.CreateDirectory(toolDirectory);
			File.WriteAllText(Path.Combine(toolDirectory, "foreign.txt"), "not owned by Toolbox");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Null(current.Dir);
			Assert.NotNull(item.LifecycleError);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MissingOrMismatchedMarkerBlocksManifestExtensionsLaunchUpdateAndUninstall(bool mismatchedMarker)
		{
			ToolId toolId = new ToolId(mismatchedMarker ? "mismatched-managed-marker" : "missing-managed-marker");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000118"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000119"));
			string managedRoot = Path.Combine(_tempRoot.FullName, mismatchedMarker ? "MismatchedMarkerRoot" : "MissingMarkerRoot");
			DirectoryReference toolDirectory = ManagedToolStorage.GetToolDirectory(managedRoot, toolId);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, currentDeploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), """
				{
				  "runCommand": { "fileName": "SampleTool.exe" },
				  "toolExtensions": [
				    { "host": "test-host", "kind": "test-kind", "id": "must-not-load" }
				  ]
				}
				""");
			if (mismatchedMarker)
			{
				File.WriteAllText(Path.Combine(toolDirectory.FullName, ManagedToolStorage.MarkerFileName), "another-tool");
			}
			else
			{
				File.WriteAllText(Path.Combine(toolDirectory.FullName, "foreign.txt"), "This folder must not be adopted.");
			}
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: managedRoot));

			int extractCalls = 0;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.ToString(), "2.0", _ => Interlocked.Increment(ref extractCalls));
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Unsafe Marker", latest: latest, source: source));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(currentDeploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.NotNull(item.LifecycleError);
			Assert.Empty(item.ToolExtensions);
			Assert.False(((IToolProfileCatalogItem)item).CanRun);
			Assert.Equal(mismatchedMarker, File.Exists(Path.Combine(toolDirectory.FullName, ManagedToolStorage.MarkerFileName)));

			item.Run();
			item.OpenDirectory();
			item.Install();
			item.Uninstall();

			Assert.Equal(0, Volatile.Read(ref extractCalls));
			Assert.Null(item.Pending);
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(currentDeploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.Null(item.Current?.Dir);
		}

		[Fact]
		public async Task LegacyAdoptionRunsBeforeManifestReadAndRejectsUnknownChildren()
		{
			ToolId adoptedToolId = new ToolId("legacy-adoption-before-manifest");
			ToolDeploymentId adoptedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000120"));
			string adoptedRoot = Path.Combine(_tempRoot.FullName, "LegacyAdoptionRoot");
			DirectoryReference adoptedDeploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(adoptedRoot, adoptedToolId, adoptedDeploymentId);
			DirectoryReference.CreateDirectory(adoptedDeploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(adoptedDeploymentDirectory, "Toolbox.json"), """
				{
				  "toolExtensions": [
				    { "host": "test-host", "kind": "test-kind", "id": "adopted-extension" }
				  ]
				}
				""");
			WriteState(new PersistedToolState(adoptedToolId, adoptedDeploymentId, ManagedToolsRoot: adoptedRoot));

			await using (ToolCatalog adoptedCatalog = CreateCatalog())
			{
				IToolCatalogItem adoptedItem = Assert.Single(((IToolCatalog)adoptedCatalog).Items);
				Assert.Equal(adoptedDeploymentDirectory, Assert.IsType<CurrentToolDeploymentInfo>(adoptedItem.Current).Dir);
				Assert.Equal(adoptedToolId.ToString(), File.ReadAllText(Path.Combine(ManagedToolStorage.GetToolDirectory(adoptedRoot, adoptedToolId).FullName, ManagedToolStorage.MarkerFileName)));
				Assert.Single(adoptedItem.ToolExtensions);
			}

			ToolId rejectedToolId = new ToolId("legacy-adoption-unknown-child");
			ToolDeploymentId rejectedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000121"));
			string rejectedRoot = Path.Combine(_tempRoot.FullName, "RejectedLegacyAdoptionRoot");
			DirectoryReference rejectedToolDirectory = ManagedToolStorage.GetToolDirectory(rejectedRoot, rejectedToolId);
			DirectoryReference rejectedDeploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(rejectedRoot, rejectedToolId, rejectedDeploymentId);
			DirectoryReference.CreateDirectory(rejectedDeploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(rejectedDeploymentDirectory, "Toolbox.json"), """
				{
				  "toolExtensions": [
				    { "host": "test-host", "kind": "test-kind", "id": "must-not-load" }
				  ]
				}
				""");
			Directory.CreateDirectory(Path.Combine(rejectedToolDirectory.FullName, "unknown"));
			WriteState(new PersistedToolState(rejectedToolId, rejectedDeploymentId, ManagedToolsRoot: rejectedRoot));

			await using ToolCatalog rejectedCatalog = CreateCatalog();
			IToolCatalogItem rejectedItem = Assert.Single(((IToolCatalog)rejectedCatalog).Items);
			CurrentToolDeploymentInfo rejectedCurrent = Assert.IsType<CurrentToolDeploymentInfo>(rejectedItem.Current);
			Assert.Equal(rejectedDeploymentId, rejectedCurrent.Id);
			Assert.Null(rejectedCurrent.Dir);
			Assert.Contains("unknown child", rejectedItem.LifecycleError, StringComparison.OrdinalIgnoreCase);
			Assert.Empty(rejectedItem.ToolExtensions);
			Assert.False(File.Exists(Path.Combine(rejectedToolDirectory.FullName, ManagedToolStorage.MarkerFileName)));
		}

		[Fact]
		public async Task MissingOrInaccessibleRootDoesNotClearCurrent()
		{
			ToolId toolId = new ToolId("unavailable-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000109"));
			foreach (ManagedToolRootAvailability availability in new[] { ManagedToolRootAvailability.Missing, ManagedToolRootAvailability.Inaccessible })
			{
				string managedRoot = Path.Combine(_tempRoot.FullName, availability.ToString());
				WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));
				ManagedToolRootProbe rootProbe = root => new ManagedToolRootStatus(root, availability, $"Root is {availability}.");
				ManagedToolPathProbe pathProbe = _ => throw new InvalidOperationException("The deployment path probe must not run for an unavailable root.");

				await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(rootProbe, pathProbe);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(deploymentId, current.Id);
				Assert.Null(current.Dir);
				Assert.Equal($"Root is {availability}.", item.LifecycleError);
			}
		}

		[Fact]
		public async Task UnavailableRootBlocksOperationsAndRecoversWhenAvailable()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to verify live launch blocking.");

			ToolId toolId = new ToolId("unavailable-root-actions");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000109"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000110"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "UnavailableRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference currentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, currentDeploymentId);
			DirectoryReference.CreateDirectory(currentDirectory);
			string launchSentinel = Path.Combine(currentDirectory.FullName, "launch-ran.txt");
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "Toolbox.json"), """
				{
				  "runCommand": {
				    "fileName": "cmd.exe",
				    "arguments": ["/c", "echo launched > launch-ran.txt"]
				  }
				}
				""");
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: managedRoot));
			bool rootAvailable = true;
			ManagedToolRootProbe rootProbe = root => Volatile.Read(ref rootAvailable)
				? ManagedToolStorage.ProbeRoot(root)
				: new ManagedToolRootStatus(root, ManagedToolRootAvailability.Inaccessible, "Root is inaccessible.");
			int extractCalls = 0;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.ToString(), "2.0", directory =>
			{
				Interlocked.Increment(ref extractCalls);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(rootProbe, ManagedToolStorage.ProbePath);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Unavailable Root Actions", latest: latest, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo currentBefore = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(currentDirectory, currentBefore.Dir);
			IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
			ToolLaunchProfile profile = Assert.Single(profileItem.GetProfiles());
			Assert.True(profileItem.CanRun);

			Volatile.Write(ref rootAvailable, false);
			Assert.False(profileItem.RunProfile(profile.Id));
			Assert.False(profileItem.RunProfileInTerminal(profile.Id, null).Accepted);
			Assert.False(File.Exists(launchSentinel));
			item.OpenDirectory();
			item.Install();
			item.Uninstall();

			CurrentToolDeploymentInfo currentAfter = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(currentBefore.Id, currentAfter.Id);
			Assert.Equal(currentDirectory, currentAfter.Dir);
			Assert.Equal(managedRoot, item.ManagedToolsRoot);
			Assert.NotNull(item.LifecycleError);
			Assert.Null(item.Pending);
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, Volatile.Read(ref extractCalls));

			Volatile.Write(ref rootAvailable, true);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(latestDeploymentId, item.Current?.Id);
			Assert.Null(item.LifecycleError);
			Assert.Equal(1, Volatile.Read(ref extractCalls));
		}

		[AvaloniaFact]
		public async Task ActiveWorkerPendingBlocksOperationsWhileMainThreadSnapshotRemainsActionable()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to verify live operation blocking.");

			ToolId toolId = new ToolId("active-worker-pending-operations");
			ToolDeploymentId pendingDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000139"));
			const string popupLabel = "Unsafe popup command";
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand { FileName = "cmd.exe", Arguments = new List<string> { "/c", "echo launched > launch-ran.txt" } },
				PopupMenu = new ToolMenuItem
				{
					Label = popupLabel,
					Command = new ToolCommand { FileName = "cmd.exe", Arguments = new List<string> { "/c", "echo launched > popup-ran.txt" } },
				},
			};
			CurrentToolDeploymentInfo current = MakeCurrent(config: config);

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Worker Pending Operations", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
			ToolLaunchProfile profile = Assert.Single(profileItem.GetProfiles());
			int popupLaunchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance, (_, _) => Interlocked.Increment(ref popupLaunchCalls));
			NativeMenu menuBeforePending = new NativeMenu();
			plugin.PopulateContextMenu(menuBeforePending);
			// Profile shortcuts must not change which popup this operation-guard test exercises.
			NativeMenuItem popupItem = Assert.Single(menuBeforePending.Items.OfType<NativeMenuItem>(), candidate => candidate.Header == popupLabel);

			SetWorkerPendingWithoutUpdatingMainThread(catalog, toolId, new PendingToolDeploymentInfo(false, "Installing", new ToolDeploymentInfo(pendingDeploymentId, "2.0")));

			Assert.Same(current, item.Current);
			Assert.Null(item.Pending);
			Assert.False(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? operationDeployment));
			Assert.Null(operationDeployment);

			Assert.False(profileItem.RunProfile(profile.Id));
			Assert.False(profileItem.RunProfileInTerminal(profile.Id, null).Accepted);
			item.OpenDirectory();
			NativeMenu menuDuringPending = new NativeMenu();
			plugin.PopulateContextMenu(menuDuringPending);
			Assert.Single(menuDuringPending.Items.OfType<NativeMenuItem>(), candidate => candidate.Header == popupLabel);
			IAsyncRelayCommand popupCommand = Assert.IsAssignableFrom<IAsyncRelayCommand>(popupItem.Command);
			popupCommand.Execute(null);
			await Assert.IsAssignableFrom<Task>(popupCommand.ExecutionTask);

			Assert.Equal(0, Volatile.Read(ref popupLaunchCalls));
		}

		[Fact]
		public async Task InaccessibleRecordedDeploymentPathDoesNotClearCurrent()
		{
			ToolId toolId = new ToolId("inaccessible-deployment-path");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000110"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "AvailableRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), "{ invalid json");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));
			ManagedToolPathProbe pathProbe = path => ManagedToolStorage.IsSamePath(path, deploymentDirectory.FullName)
				? ManagedToolRootAvailability.Inaccessible
				: ManagedToolStorage.ProbePath(path);

			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(ManagedToolStorage.ProbeRoot, pathProbe);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.Equal("The managed tool deployment cannot be reached.", item.LifecycleError);
			Assert.False(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? operationDeployment));
			Assert.Null(operationDeployment);
		}

		[Fact]
		public async Task DanglingReparseDeploymentWithMissingPathPreservesCurrent()
		{
			ToolId toolId = new ToolId("dangling-reparse-deployment");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000115"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "AvailableRoot");
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			CreateDirectorySymbolicLinkOrSkip(deploymentDirectory.FullName, Path.Combine(_tempRoot.FullName, "MissingDeploymentTarget"));
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));

			ManagedToolPathProbe pathProbe = path => ManagedToolStorage.IsSamePath(path, deploymentDirectory.FullName)
				? ManagedToolRootAvailability.Missing
				: ManagedToolStorage.ProbePath(path);

			await using ToolCatalog catalog = CreateCatalogWithManagedToolProbes(ManagedToolStorage.ProbeRoot, pathProbe);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.Equal("The managed tool deployment is a link.", item.LifecycleError);
		}

		[Fact]
		public void MalformedToolsJsonFailsCatalogConstructionBeforeCleanup()
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, "{ invalid json");

			InvalidDataException exception = Assert.Throws<InvalidDataException>(() => CreateCatalog());
			Assert.Contains(_configFile.FullName, exception.Message, StringComparison.Ordinal);
			Assert.NotNull(exception.InnerException);
			Assert.Equal("{ invalid json", FileReference.ReadAllText(_configFile));
			Assert.False(DirectoryReference.Exists(_toolsDir));
		}

		[Fact]
		public void NullToolsJsonItemFailsCatalogConstructionBeforeCleanup()
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = "{ \"items\": [ null ] }";
			FileReference.WriteAllText(_configFile, state);

			InvalidDataException exception = Assert.Throws<InvalidDataException>(() => CreateCatalog());
			Assert.Contains(_configFile.FullName, exception.Message, StringComparison.Ordinal);
			Assert.Null(exception.InnerException);
			Assert.Equal(state, FileReference.ReadAllText(_configFile));
			Assert.False(DirectoryReference.Exists(_toolsDir));
		}

		[Fact]
		public void DuplicateToolsJsonIdsFailCatalogConstructionBeforeCleanup()
		{
			ToolId toolId = new ToolId("duplicate-tools-json-id");
			DirectoryReference.CreateDirectory(_tempRoot);
			string state = JsonSerializer.Serialize(new
			{
				items = new[]
				{
					new { id = toolId.ToString(), name = "First Tool", description = "First duplicate." },
					new { id = toolId.ToString(), name = "Second Tool", description = "Second duplicate." },
				}
			});
			FileReference.WriteAllText(_configFile, state);

			InvalidDataException exception = Assert.Throws<InvalidDataException>(() => CreateCatalog());
			Assert.Contains(_configFile.FullName, exception.Message, StringComparison.Ordinal);
			Assert.IsType<ArgumentException>(exception.InnerException);
			Assert.Equal(state, FileReference.ReadAllText(_configFile));
			Assert.False(DirectoryReference.Exists(_toolsDir));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PersistedUgsInstallationUsesPlatformUninstallCommand(bool hasLegacyDirectory)
		{
			ToolId toolId = new ToolId("ugs-external-persisted");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b1"));
			string toolGuid = "11111111-1111-1111-1111-111111111111";
			DirectoryReference.CreateDirectory(_tempRoot);
			DirectoryReference legacyDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString());
			if (hasLegacyDirectory)
			{
				DirectoryReference.CreateDirectory(legacyDirectory);
				FileReference.WriteAllText(FileReference.Combine(legacyDirectory, "Toolbox.json"), "{\"uninstallCommand\":{\"fileName\":\"ugs\"}}");
			}
			string state = JsonSerializer.Serialize(new
			{
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Externally Managed UGS Tool",
						description = "Managed by UnrealGameSync",
						current = new { id = deploymentId.ToString(), version = toolGuid },
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
					}
				}
			});
			FileReference.WriteAllText(_configFile, state);

			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);

			Assert.Equal(hasLegacyDirectory ? legacyDirectory : null, current.Dir);
			ToolCommand uninstallCommand = Assert.IsType<ToolCommand>(current.Config.UninstallCommand);
			Assert.Equal(UnrealGameSyncInterop.DefaultUgsExe, uninstallCommand.FileName);
			Assert.Contains($"-Uninstall={toolGuid}", uninstallCommand.Arguments!);
			Assert.Equal(hasLegacyDirectory, DirectoryReference.Exists(_toolsDir));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task AuthoritativeUgsOmissionPrunesPersistedInstallationsWithoutDeletingFiles(bool hasLegacyDirectory)
		{
			ToolId toolId = new ToolId("stale-installed-ugs-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b2"));
			DirectoryReference legacyDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString());
			FileReference legacyManifest = FileReference.Combine(legacyDirectory, "Toolbox.json");
			if (hasLegacyDirectory)
			{
				DirectoryReference.CreateDirectory(legacyDirectory);
				FileReference.WriteAllText(legacyManifest, "{}");
			}
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "11111111-1111-1111-1111-111111111111", hasLegacyDirectory ? legacyDirectory : null, new ToolConfig());
			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();
			await using (ToolCatalog original = CreateCatalog(marketplace))
			{
				original.AutoUpdate = false;
				ApplyAndFlush(original, MakeTool(toolId, "Stale Installed UGS Tool", current: current, source: source));
				original.SetPinned(toolId, true);
				await SaveStateAsync(original);
			}

			await using (ToolCatalog reloaded = CreateCatalog(marketplace))
			{
				Assert.True(Assert.Single(((IToolCatalog)reloaded).Items).IsPinned);
				reloaded.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
				reloaded.UpdateMainThread();

				Assert.Empty(((IToolCatalog)reloaded).Items);
				await SaveStateAsync(reloaded);
				Assert.True(reloaded.CleanupOnce());
			}
			await using ToolCatalog restarted = CreateCatalog(marketplace);
			Assert.Empty(((IToolCatalog)restarted).Items);
			using JsonDocument persisted = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Empty(persisted.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(hasLegacyDirectory, DirectoryReference.Exists(_toolsDir));
			if (hasLegacyDirectory)
			{
				Assert.Equal("{}", FileReference.ReadAllText(legacyManifest));
			}
		}

		[Fact]
		public async Task NonAuthoritativeUgsOmissionRetainsInstalledState()
		{
			ToolId toolId = new ToolId("cached-installed-ugs-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			ApplyAndFlush(catalog, MakeTool(toolId, "Cached Installed UGS Tool", current: MakeCurrent(), source: source));
			catalog.SetPinned(toolId, true);

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>());
			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.True(item.IsPinned);
		}

		[Fact]
		public async Task AuthoritativeUgsOmissionRetainsInFlightUpdateUntilCompletion()
		{
			ToolId toolId = new ToolId("in-flight-ugs-prune");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b3")), "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					started.TrySetResult();
					await release.Task.WaitAsync(cancellationToken);
				},
			};
			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "In-flight UGS Tool", current: MakeCurrent(), latest: latest, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
				catalog.UpdateMainThread();
				Assert.Same(item, Assert.Single(((IToolCatalog)catalog).Items));
				Assert.NotNull(item.Pending);
			}
			finally
			{
				release.TrySetResult();
				await WaitForDeploymentTaskAsync(deploymentTask);
			}
			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();
			Assert.Empty(((IToolCatalog)catalog).Items);
		}

		[Fact]
		public async Task AuthoritativeUgsSnapshotDoesNotPruneAmbiguousInstalledEntries()
		{
			ToolId toolId = new ToolId("ambiguous-installed-ugs-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			MarketplaceTool first = MakeTool(toolId, "First UGS Tool", current: MakeCurrent(), source: source);
			ApplyAndFlush(catalog, first);

			catalog.SetMarketplaceTools(new[] { first, MakeTool(toolId, "Second UGS Tool", current: MakeCurrent(), source: source) }, new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.False(item.IsInstallReady);
		}

		[Fact]
		public async Task HandEditedUgsManagedRootIsIgnoredAndNotReserialized()
		{
			ToolId toolId = new ToolId("ugs-root-ignored");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000111"));
			DirectoryReference builtInDeploymentDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString());
			DirectoryReference.CreateDirectory(builtInDeploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(builtInDeploymentDirectory, "Toolbox.json"), "{ \"runCommand\": { \"fileName\": \"SampleTool.exe\" } }");
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				ManagedToolsRoot: Path.Combine(_tempRoot.FullName, "HandEditedRoot"),
				SourceKind: ToolSourceKind.UnrealGameSync,
				SourceDetail: "UnrealGameSync"));

			await using UnrealGameSyncMarketplace marketplace = CreateUnrealGameSyncMarketplace();
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(builtInDeploymentDirectory, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir);
			Assert.Null(item.ManagedToolsRoot);

			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.False(savedItem.TryGetProperty("managedToolsRoot", out _));
		}

		[Fact]
		public async Task UgsRefreshClearsRetainedManagedRootBeforePublishingAndPruning()
		{
			ToolId toolId = new ToolId("ugs-refresh-clears-root");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000116"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "HordeRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, IncludeCurrent: false, ManagedToolsRoot: managedRoot));
			ToolSourceInfo ugsSource = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");

			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "UGS Tool", source: ugsSource) });

			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object workerItems = itemsField.GetValue(catalog)!;
			object workerEntry = ((System.Collections.IEnumerable)workerItems).Cast<object>().Single();
			object workerItem = workerEntry.GetType().GetProperty("Value")!.GetValue(workerEntry)!;
			object workerState = workerItem.GetType().GetField("_state", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!.GetValue(workerItem)!;
			Assert.Null(workerState.GetType().GetProperty("ManagedToolsRoot")!.GetValue(workerState));

			catalog.UpdateMainThread();
			IToolCatalogItem publishedItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(ugsSource, publishedItem.Source);
			Assert.Null(publishedItem.ManagedToolsRoot);

			await SaveStateAsync(catalog);
			using (JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.False(savedItem.TryGetProperty("managedToolsRoot", out _));
			}

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.UnrealGameSync });
			catalog.UpdateMainThread();
			Assert.Empty(((IToolCatalog)catalog).Items);
		}

		[Fact]
		public async Task LocalToolNeverSerializesManagedRoot()
		{
			ToolId toolId = new ToolId("local-sample");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000112"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				IncludeCurrent: false,
				ManagedToolsRoot: Path.Combine(_tempRoot.FullName, "LocalRoot")));

			await using ToolCatalog catalog = CreateCatalog();
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Empty(document.RootElement.GetProperty("items").EnumerateArray());
		}

		[Fact]
		public async Task MalformedLocalToolManifestDoesNotAbortOtherLocalToolInjection()
		{
			DirectoryReference malformedDirectory = DirectoryReference.Combine(_tempRoot, "MalformedLocalTool");
			DirectoryReference validDirectory = DirectoryReference.Combine(_tempRoot, "ValidLocalTool");
			DirectoryReference.CreateDirectory(malformedDirectory);
			DirectoryReference.CreateDirectory(validDirectory);
			FileReference.WriteAllText(FileReference.Combine(malformedDirectory, "Toolbox.json"), "{ invalid json");
			FileReference.WriteAllText(FileReference.Combine(validDirectory, "Toolbox.json"), "{}");
			await using ToolCatalog catalog = CreateCatalog();
			catalog.InjectLocalTools(new[] { malformedDirectory, validDirectory });
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.Equal(new ToolId("local-VALIDLOCALTOOL"), item.Id);
			Assert.Equal(validDirectory, item.Current?.Dir);
		}

		[Fact]
		public async Task InvalidLocalToolNameDoesNotAbortOtherLocalToolInjection()
		{
			DirectoryReference invalidDirectory = DirectoryReference.Combine(_tempRoot, "Invalid Local Tool");
			DirectoryReference validDirectory = DirectoryReference.Combine(_tempRoot, "ValidLocalTool");
			DirectoryReference.CreateDirectory(invalidDirectory);
			DirectoryReference.CreateDirectory(validDirectory);
			FileReference.WriteAllText(FileReference.Combine(invalidDirectory, "Toolbox.json"), "{}");
			FileReference.WriteAllText(FileReference.Combine(validDirectory, "Toolbox.json"), "{}");
			await using ToolCatalog catalog = CreateCatalog();

			catalog.InjectLocalTools(new[] { invalidDirectory, validDirectory });
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.Equal(new ToolId("local-VALIDLOCALTOOL"), item.Id);
			Assert.Equal(validDirectory, item.Current?.Dir);
		}

		[Fact]
		public async Task LocalToolRefreshPreservesInMemoryPin()
		{
			DirectoryReference localDirectory = DirectoryReference.Combine(_tempRoot, "PinnedLocalTool");
			DirectoryReference.CreateDirectory(localDirectory);
			FileReference.WriteAllText(FileReference.Combine(localDirectory, "Toolbox.json"), "{}");
			await using ToolCatalog catalog = CreateCatalog();
			catalog.InjectLocalTools(new[] { localDirectory });
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			catalog.SetPinned(item.Id, true);
			catalog.UpdateMainThread();

			catalog.InjectLocalTools(new[] { localDirectory });
			catalog.UpdateMainThread();

			Assert.True(item.IsPinned);
			Assert.Equal(1, item.PinOrder);
		}

		[Fact]
		public async Task MarketplaceOmissionRetainsInstalledLegacyMsiProductCode()
		{
			ToolId toolId = new ToolId("legacy-msi-marketplace-omission");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001ab"));
			CreateManagedStagingDirectory(toolId, deploymentId);
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: LegacyMsiProductCode,
				ManagedToolsRoot: _toolsDir.FullName,
				MsiProductId: LegacyMsiProductCode));

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("The test must not start msiexec."),
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("The test must not inspect an MSI package.");
				},
				_ => throw new InvalidOperationException("The explicit resolver must be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiProductResolver: (productCode, _, _, _) => new MsiProductResolution(
					MsiProductResolutionStatus.Installed,
					new MsiProductInstance(productCode, MsiInstallContext.Machine, null)));
			ApplyAndFlush(catalog, MakeTool(toolId, "Legacy MSI marketplace omission", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("msiProductId").GetString());
		}

		[Fact]
		public async Task MissingNonMsiDeploymentIsReconciledAsUninstalled()
		{
			// Persisted state must not show an extracted tool as installed after its deployment directory disappears.
			ToolId toolId = new ToolId("sample-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000010"));
			WriteInstalledState(toolId, deploymentId);
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, toolId, out string? error), error);

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ExistingDeploymentLoadsManifest()
		{
			// A deployment with its payload intact remains installed and keeps its declared run action.
			ToolId toolId = new ToolId("sample-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000011"));
			DirectoryReference toolDir = WriteInstalledState(toolId, deploymentId);
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), "{ \"runCommand\": { \"fileName\": \"SampleTool.exe\" } }");

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.Equal("SampleTool.exe", item.Current.Config.RunCommand?.FileName);
		}

		[Fact]
		public async Task MissingMsiDeploymentRetainsInstalledState()
		{
			// MSI payloads are installed outside the catalog directory, so a missing cache directory is not proof of removal.
			ToolId toolId = new ToolId("msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000012"));
			WriteInstalledState(toolId, deploymentId, "00000000-0000-0000-0000-000000000001");

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
		}

		[Fact]
		public async Task ManifestMsiStateRetainsCurrentAndAppliesPersistedLifecyclePolicyWithoutDeploymentDirectory()
		{
			ToolId toolId = new ToolId("manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000014"));
			WriteState(
				new PersistedToolState(
					toolId,
					deploymentId,
					CurrentMsiProductCode: "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF",
					CurrentMsiManualInstall: true,
					CurrentMsiRequiresElevation: false));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, toolId, out string? error), error);

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.True(item.Current.Config.ManualInstall);
			Assert.False(item.Current.Config.RequiresElevation);
		}

		[Fact]
		public async Task RefreshReconcilesMissingManifestMsiUsingPersistedProductCode()
		{
			ToolId toolId = new ToolId("missing-manifest-msi-refresh-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000059"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: true,
				IsPinned: true));

			List<string> registrationQueries = new List<string>();
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Refresh reconciliation must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries.Add(productCode);
					return false;
				},
				() => true,
				() => TestSystemMsiExecPath);

			ApplyAndFlush(catalog, MakeTool(toolId, "Missing Manifest MSI Refresh"));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(new[] { PreviousManifestProductCode }, registrationQueries);
			Assert.Null(item.Current);
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Fact]
		public async Task RefreshDefersManifestMsiReconciliationWhileDeploymentTaskIsIncomplete()
		{
			ToolId toolId = new ToolId("in-flight-manifest-msi-refresh-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000060"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000061"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: true));
			CreateManagedStagingDirectory(toolId, previousDeploymentId);

			bool productIsRegistered = true;
			int registrationQueries = 0;
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("The blocked deployment does not run an MSI.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ =>
				{
					registrationQueries++;
					return productIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};
			ApplyAndFlush(catalog, MakeTool(toolId, "In-Flight Manifest MSI Refresh", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				int queriesBeforeRefresh = registrationQueries;
				productIsRegistered = false;

				ApplyAndFlush(catalog, MakeTool(toolId, "In-Flight Manifest MSI Refresh", latest: deployment));

				Assert.Equal(queriesBeforeRefresh, registrationQueries);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(previousDeploymentId, current.Id);
				Assert.False(current.Config.ManualInstall);
				Assert.True(current.Config.RequiresElevation);
			}
			finally
			{
				releaseExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(deploymentTask);
			}
		}

		[Fact]
		public async Task RefreshDefersManifestMsiReconciliationAfterTerminalGatePoisoning()
		{
			ToolId toolId = new ToolId("poisoned-manifest-msi-refresh-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000062"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000063"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, previousDeploymentId);

			bool previousProductIsRegistered = true;
			int registrationQueries = 0;
			MsiCommandRunner runner = (_, _, _) =>
				Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode && previousProductIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Poisoned Manifest MSI Refresh", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			CurrentToolDeploymentInfo currentBeforeRefresh = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, currentBeforeRefresh.Id);

			registrationQueries = 0;
			previousProductIsRegistered = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Poisoned Manifest MSI Refresh", latest: deployment));

			Assert.Equal(0, registrationQueries);
			CurrentToolDeploymentInfo currentAfterRefresh = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, currentAfterRefresh.Id);
			Assert.False(currentAfterRefresh.Config.ManualInstall);
			Assert.False(currentAfterRefresh.Config.RequiresElevation);
		}

		[Fact]
		public async Task AutomaticManifestMsiUpdateIsSuppressedOffWindowsWithoutExtraction()
		{
			ToolId toolId = new ToolId("off-windows-manifest-msi-auto-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000064"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000065"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));

			int registrationQueries = 0;
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Off-Windows automatic updates must not start MSI.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Off-Windows automatic updates must not read MSI identity.");
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ =>
				{
					registrationQueries++;
					return false;
				},
				() => false,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = true;

			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (directory, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode);
				},
			};

			object? deploymentTask = null;
			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Off-Windows Manifest MSI Auto Update", latest: deployment));

				deploymentTask = GetDeploymentTaskOrNull(catalog, toolId);
				Assert.Null(deploymentTask);
				Assert.False(extractStarted.Task.IsCompleted);
				Assert.Equal(0, registrationQueries);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(Assert.Single(((IToolCatalog)catalog).Items).Current);
				Assert.Equal(previousDeploymentId, current.Id);
			}
			finally
			{
				releaseExtract.TrySetResult();
				if (deploymentTask != null)
				{
					await WaitForDeploymentTaskAsync(deploymentTask);
				}
			}
		}

		[Theory]
		[InlineData(ToolSourceKind.Horde)]
		[InlineData(ToolSourceKind.UnrealGameSync)]
		public async Task UpdatePublishesPreparingBeforeProcessChecksComplete(ToolSourceKind sourceKind)
		{
			ToolId toolId = new ToolId("update-pending-before-process-check");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName, SourceKind: sourceKind, SourceDetail: "Test"));
			CreateManagedStagingDirectory(toolId, currentDeploymentId);
			TaskCompletionSource processCheckEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim releaseProcessCheck = new ManualResetEventSlim();
			int extractionCount = 0;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(version: "2.0", extract: _ => Interlocked.Increment(ref extractionCount));
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, builder,
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				isWindows: () => true,
				toolProcessIdProbe: _ =>
				{
					processCheckEntered.TrySetResult();
					if (!releaseProcessCheck.Wait(TimeSpan.FromSeconds(30)))
					{
						throw new TimeoutException("The test did not release the process check.");
					}
					return null;
				});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Pending Before Process Check", latest: deployment, source: new ToolSourceInfo(sourceKind, "Test")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				await processCheckEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
				Assert.False(pending.Failed);
				Assert.Equal("Preparing 2.0", pending.Message);
				Assert.Equal(deployment.Id, pending.Deployment?.Id);
				Assert.Equal(currentDeploymentId, item.Current?.Id);
				Assert.Equal(0, Volatile.Read(ref extractionCount));

				item.Install();
				Assert.Same(deploymentTask, GetDeploymentTask(catalog, toolId));
			}
			finally
			{
				releaseProcessCheck.Set();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}

			catalog.UpdateMainThread();
			Assert.Null(item.Pending);
			Assert.Equal(deployment.Id, item.Current?.Id);
			Assert.Equal(1, Volatile.Read(ref extractionCount));
		}

		[Theory]
		[InlineData(5, "denied", "permissions")]
		[InlineData(32, "Another process", "Close LaunchIt")]
		[InlineData(33, "Another process", "Close LaunchIt")]
		[InlineData(39, "disk is full", "Free space")]
		[InlineData(112, "disk is full", "Free space")]
		[InlineData(2, "missing or unavailable", "Check the path in Show Log")]
		[InlineData(3, "missing or unavailable", "Check the path in Show Log")]
		public void DeploymentFileFailureExplainsRecoveryWithoutInventingTheLockOwner(int errorCode, string reason, string recovery)
		{
			Exception exception = new InvalidOperationException("private outer diagnostic",
				new IOException("private inner diagnostic", unchecked((int)(0x80070000u | (uint)errorCode))));

			string message = ToolCatalog.GetDeploymentFailureMessage("LaunchIt", exception);

			Assert.Contains(reason, message, StringComparison.Ordinal);
			Assert.Contains(recovery, message, StringComparison.Ordinal);
			Assert.Contains("retry", message, StringComparison.OrdinalIgnoreCase);
			Assert.Contains("Show Log", message, StringComparison.Ordinal);
			Assert.DoesNotContain("process is still running", message, StringComparison.Ordinal);
			Assert.DoesNotContain("private", message, StringComparison.Ordinal);
		}

		[Fact]
		public void DeploymentAccessDenialExplainsPermissionsWithoutExposingRawDiagnostics()
		{
			string message = ToolCatalog.GetDeploymentFailureMessage("LaunchIt", new UnauthorizedAccessException("private diagnostic"));

			Assert.Contains("permissions", message, StringComparison.Ordinal);
			Assert.Contains("retry", message, StringComparison.OrdinalIgnoreCase);
			Assert.DoesNotContain("private", message, StringComparison.Ordinal);
		}

		[Fact]
		public void UnknownDeploymentFailureDirectsUsersToEvidenceBeforeRetrying()
		{
			string message = ToolCatalog.GetDeploymentFailureMessage("LaunchIt", new InvalidOperationException("private diagnostic"));

			Assert.Contains("Show Log", message, StringComparison.Ordinal);
			Assert.Contains("before retrying", message, StringComparison.Ordinal);
			Assert.DoesNotContain("private", message, StringComparison.Ordinal);
		}

		[Theory]
		[InlineData("released")]
		[InlineData("persistent")]
		[InlineData("cancelled")]
		public async Task StagingFileLockRecoveryPreservesInstallation(string outcome)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows denies directory promotion while an extracted file is open.");
			ToolId toolId = new ToolId("staging-file-lock");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			FileReference currentPayload = FileReference.Combine(currentDirectory, "payload.txt");
			FileReference.WriteAllText(currentPayload, "previous installation");
			FileStream? heldPayload = null;
			int extractionCount = 0;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(version: "2.0", extract: directory =>
			{
				Interlocked.Increment(ref extractionCount);
				string payload = Path.Combine(directory.FullName, "payload.txt");
				File.WriteAllText(payload, "updated installation");
				if (extractionCount == 1)
				{
					heldPayload = File.OpenRead(payload);
				}
			});
			CapturingLogger<ToolCatalog> logger = new CapturingLogger<ToolCatalog>();
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), logger, telemetry, builder,
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, toolProcessIdProbe: _ => null);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Staging Lock", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "Test")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			Task completion = WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			try
			{
				await Task.WhenAny(logger.WarningLogged.Task, completion).WaitAsync(TimeSpan.FromSeconds(30));
				Assert.True(logger.WarningLogged.Task.IsCompleted, "A temporary lock must trigger promotion recovery rather than fail the update.");
				(Exception exception, string message) = await logger.WarningLogged.Task;
				Assert.Equal(5, exception.HResult & 0xffff);
				Assert.Contains("Retrying staging promotion", message, StringComparison.Ordinal);
				catalog.UpdateMainThread();
				Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.Equal("Retrying file access...", item.Pending?.Message);
				Assert.Equal(currentDeploymentId, item.Current?.Id);
				if (outcome == "cancelled")
				{
					item.Cancel();
				}
				if (outcome != "persistent")
				{
					heldPayload?.Dispose();
				}
				await completion;
			}
			finally
			{
				heldPayload?.Dispose();
				await completion;
			}

			catalog.UpdateMainThread();
			Assert.Equal(1, extractionCount);
			Assert.Equal("previous installation", FileReference.ReadAllText(currentPayload));
			if (outcome == "released")
			{
				Assert.Null(item.Pending);
				Assert.Equal(deployment.Id, item.Current?.Id);
				Assert.Equal("updated installation", FileReference.ReadAllText(FileReference.Combine(Assert.IsType<DirectoryReference>(item.Current?.Dir), "payload.txt")));
			}
			else
			{
				Assert.True(item.Pending?.Failed);
				Assert.Equal(currentDeploymentId, item.Current?.Id);
				Assert.False(DirectoryReference.Exists(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deployment.Id)));
				if (outcome == "cancelled")
				{
					Assert.Equal("Cancelled.", item.Pending?.Message);
				}
				else
				{
					Assert.Contains("Couldn't finish preparing Staging Lock", item.Pending?.Message, StringComparison.Ordinal);
					Assert.Contains("permissions", item.Pending?.Message, StringComparison.Ordinal);
					Assert.Contains(DirectoryReference.Combine(_toolsDir, toolId.ToString()).FullName, item.Pending?.Message, StringComparison.Ordinal);
					Assert.DoesNotContain("process is still running", item.Pending?.Message, StringComparison.Ordinal);
					Assert.True(item.Pending?.ShowLogLink);
				}
			}
			using JsonDocument persistedState = JsonDocument.Parse(FileReference.ReadAllText(_configFile));
			Assert.Equal(item.Current?.Id.ToString(), persistedState.RootElement.GetProperty("items")[0].GetProperty("current").GetProperty("id").GetString());
			if (outcome == "persistent")
			{
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.Null(item.Pending);
				Assert.Equal(deployment.Id, item.Current?.Id);
				Assert.Equal(2, extractionCount);
			}
		}

		[Theory]
		[InlineData(ToolSourceKind.Horde)]
		[InlineData(ToolSourceKind.UnrealGameSync)]
		public async Task RepeatedManualUpdateDoesNotCancelOrRepeatActiveExtraction(ToolSourceKind sourceKind)
		{
			ToolId toolId = new ToolId("duplicate-manual-update");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000002"));
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName, SourceKind: sourceKind, SourceDetail: "Test"));
			CreateManagedStagingDirectory(toolId, currentDeploymentId);
			TaskCompletionSource<CancellationToken> extractStarted = new TaskCompletionSource<CancellationToken>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int extractionCount = 0;
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					Interlocked.Increment(ref extractionCount);
					extractStarted.TrySetResult(cancellationToken);
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Duplicate Manual Update", latest: deployment, source: new ToolSourceInfo(sourceKind, "Test")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				CancellationToken originalCancellationToken = await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));

				item.Install();
				item.Install();

				Assert.Same(deploymentTask, GetDeploymentTask(catalog, toolId));
				Assert.False(originalCancellationToken.IsCancellationRequested);
				Assert.Equal(1, Volatile.Read(ref extractionCount));
			}
			finally
			{
				releaseExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}

			catalog.UpdateMainThread();
			Assert.Null(item.Pending);
			Assert.Equal(deploymentId, item.Current?.Id);
			Assert.Equal(1, Volatile.Read(ref extractionCount));
		}

		[Theory]
		[InlineData(ToolSourceKind.Horde, false)]
		[InlineData(ToolSourceKind.Horde, true)]
		[InlineData(ToolSourceKind.UnrealGameSync, false)]
		[InlineData(ToolSourceKind.UnrealGameSync, true)]
		public async Task FailedOrCancelledUpdateCanRetryBeforeTerminalPersistenceCompletes(ToolSourceKind sourceKind, bool cancelled)
		{
			ToolId toolId = new ToolId("retry-terminal-update");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000002"));
			WriteState(new PersistedToolState(toolId, currentDeploymentId, ManagedToolsRoot: _toolsDir.FullName, SourceKind: sourceKind, SourceDetail: "Test"));
			CreateManagedStagingDirectory(toolId, currentDeploymentId);
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource terminalWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseTerminalWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int extractionCount = 0;
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					if (Interlocked.Increment(ref extractionCount) == 1)
					{
						extractStarted.TrySetResult();
						await releaseExtract.Task.WaitAsync(cancellationToken);
						throw new IOException("The first update extraction failed.");
					}
				},
			};
			int stateWriteCount = 0;
			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				if (Interlocked.Increment(ref stateWriteCount) == 1)
				{
					terminalWriteEntered.TrySetResult();
					await releaseTerminalWrite.Task.WaitAsync(TimeSpan.FromSeconds(30));
				}
				FileReference.WriteAllBytes(file, data);
			}
			await using ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Retry Terminal Update", latest: deployment, source: new ToolSourceInfo(sourceKind, "Test")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			object firstTask = GetDeploymentTask(catalog, toolId);
			try
			{
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				if (cancelled)
				{
					item.Cancel();
				}
				else
				{
					releaseExtract.TrySetResult();
				}
				await terminalWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();
				Assert.True(item.Pending?.Failed);
				if (cancelled)
				{
					Assert.Equal("Cancelled.", item.Pending?.Message);
				}
				Assert.Equal(currentDeploymentId, item.Current?.Id);
				Assert.False(GetDeploymentTaskIsCompleted(firstTask));

				item.Install();

				object retryTask = GetDeploymentTask(catalog, toolId);
				Assert.NotSame(firstTask, retryTask);
				catalog.UpdateMainThread();
				Assert.False(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.Equal(1, Volatile.Read(ref extractionCount));
				item.Install();
				Assert.Same(retryTask, GetDeploymentTask(catalog, toolId));
			}
			finally
			{
				releaseExtract.TrySetResult();
				releaseTerminalWrite.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}

			catalog.UpdateMainThread();
			Assert.Null(item.Pending);
			Assert.Equal(deploymentId, item.Current?.Id);
			Assert.Equal(2, Volatile.Read(ref extractionCount));
		}

		[Fact]
		public async Task AutomaticRefreshDoesNotSupersedeAnActiveUserInstall()
		{
			ToolId toolId = new ToolId("active-user-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000066"));
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo current = MakeCurrent();
			ApplyAndFlush(catalog, MakeTool(toolId, "Active User Install", current: current, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			ToolCatalog.DeploymentTask userTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			try
			{
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.AutoUpdate = true;

				ApplyAndFlush(catalog, MakeTool(toolId, "Active User Install", current: current, latest: deployment));

				Assert.Same(userTask, GetDeploymentTask(catalog, toolId));
				Assert.False(userTask.IsAutomaticUpdate);
			}
			finally
			{
				releaseExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticRefreshDoesNotSupersedeAnActiveUserRemoval()
		{
			ToolId toolId = new ToolId("active-user-removal-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000067"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000068"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, previousDeploymentId);

			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = async (_, startInfo, _) =>
			{
				Assert.Equal("/x", startInfo.ArgumentList[0]);
				runnerStarted.TrySetResult();
				await releaseRunner.Task.WaitAsync(TimeSpan.FromSeconds(30));
				return new MsiProcessResult(true, true, false, 1603, null);
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0");
			ApplyAndFlush(catalog, MakeTool(toolId, "Active User Removal", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			ToolCatalog.DeploymentTask userTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			try
			{
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.AutoUpdate = true;

				ApplyAndFlush(catalog, MakeTool(toolId, "Active User Removal", latest: deployment));

				Assert.Same(userTask, GetDeploymentTask(catalog, toolId));
				Assert.False(userTask.IsAutomaticUpdate);
			}
			finally
			{
				releaseRunner.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticRefreshDoesNotDuplicateAnActiveTarget()
		{
			ToolId toolId = new ToolId("automatic-refresh-deduplication-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000069"));
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			CurrentToolDeploymentInfo current = MakeCurrent();
			ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Deduplication", current: current, latest: deployment));

			ToolCatalog.DeploymentTask automaticTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			try
			{
				await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Deduplication", current: current, latest: deployment));

				Assert.Same(automaticTask, GetDeploymentTask(catalog, toolId));
				Assert.True(automaticTask.IsAutomaticUpdate);
			}
			finally
			{
				releaseExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticRefreshSupersedesAnOlderAutomaticTarget()
		{
			ToolId toolId = new ToolId("automatic-refresh-supersession-tool");
			ToolDeploymentId firstDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000070"));
			ToolDeploymentId secondDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000071"));
			TaskCompletionSource firstExtractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondExtractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment firstDeployment = new MarketplaceToolDeployment(firstDeploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					firstExtractStarted.TrySetResult();
					await releaseFirstExtract.Task.WaitAsync(cancellationToken);
				},
			};
			MarketplaceToolDeployment secondDeployment = new MarketplaceToolDeployment(secondDeploymentId, "3.0")
			{
				ExtractAsync = (directory, _) =>
				{
					secondExtractStarted.TrySetResult();
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					return Task.CompletedTask;
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			CurrentToolDeploymentInfo current = MakeCurrent();
			ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Supersession", current: current, latest: firstDeployment));

			ToolCatalog.DeploymentTask firstTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			try
			{
				await firstExtractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				ApplyAndFlush(catalog, MakeTool(toolId, "Automatic Refresh Supersession", current: current, latest: secondDeployment));

				ToolCatalog.DeploymentTask secondTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
				Assert.NotSame(firstTask, secondTask);
				Assert.True(firstTask.IsAutomaticUpdate);
				Assert.True(secondTask.IsAutomaticUpdate);
				await secondExtractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				await WaitForDeploymentTaskAsync(secondTask);
			}
			finally
			{
				releaseFirstExtract.TrySetResult();
				item.Cancel();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}
		}

		[Fact]
		public async Task AutomaticManifestMsiUpdateCanIgnoreLegacyMarketplaceMsiMetadata()
		{
			ToolId toolId = new ToolId("manifest-msi-auto-update-with-legacy-metadata-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000072"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000073"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, previousDeploymentId);

			bool targetProductIsRegistered = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref targetProductIsRegistered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && Volatile.Read(ref targetProductIsRegistered)),
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = true;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Auto Update With Legacy Metadata", latest: deployment, msiProductId: LegacyMsiProductCode));

			ToolCatalog.DeploymentTask automaticTask = Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(catalog, toolId));
			await WaitForDeploymentTaskAsync(automaticTask);
			catalog.UpdateMainThread();

			Assert.True(automaticTask.IsAutomaticUpdate);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(Assert.Single(((IToolCatalog)catalog).Items).Current);
			Assert.Equal(deploymentId, current.Id);
		}

		[Fact]
		public async Task PersistedManualManifestMsiPolicySuppressesAutomaticUpdate()
		{
			ToolId toolId = new ToolId("manual-manifest-msi-auto-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000074"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000075"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: false));

			int extractionCount = 0;
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Manual manifest MSI policy must suppress automatic installer execution.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Manual manifest MSI policy must suppress automatic package inspection.");
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = true;

			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = (_, _) =>
				{
					extractionCount++;
					return Task.CompletedTask;
				},
			};
			ApplyAndFlush(catalog, MakeTool(toolId, "Manual Manifest MSI Auto Update", latest: deployment, msiProductId: LegacyMsiProductCode));

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, extractionCount);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(Assert.Single(((IToolCatalog)catalog).Items).Current);
			Assert.Equal(previousDeploymentId, current.Id);
		}

		[Fact]
		public async Task InvalidManifestMsiProductCodeClearsCurrentAndManifestState()
		{
			ToolId toolId = new ToolId("invalid-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000015"));
			DirectoryReference toolDir = WriteState(
				new PersistedToolState(
					toolId,
					deploymentId,
					CurrentMsiProductCode: "not-a-product-code",
					CurrentMsiManualInstall: true,
					CurrentMsiRequiresElevation: true,
					IsPinned: true));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, toolId, out string? error), error);
			DirectoryReference.CreateDirectory(toolDir);

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement jsonItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.False(jsonItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(jsonItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(jsonItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Fact]
		public async Task MissingManifestMsiLifecyclePolicyClearsCurrentAndManifestState()
		{
			ToolId toolId = new ToolId("missing-manifest-msi-policy-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000016"));
			DirectoryReference toolDir = WriteState(new PersistedToolState(toolId, deploymentId, CurrentMsiProductCode: "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF"));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, toolId, out string? error), error);
			DirectoryReference.CreateDirectory(toolDir);

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiPolicyWithoutProductCodePreservesOrdinaryCurrentState()
		{
			ToolId toolId = new ToolId("ordinary-policy-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000017"));
			DirectoryReference toolDir = WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: true));
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), "{ \"manualInstall\": false, \"requiresElevation\": false }");

			await using ToolCatalog catalog = CreateCatalog();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			Assert.False(item.Current.Config.ManualInstall);
			Assert.False(item.Current.Config.RequiresElevation);
		}

		[Fact]
		public async Task ManifestMsiStateRoundTripWritesIdentityAndPoliciesOnlyForCurrentDeployment()
		{
			ToolId currentToolId = new ToolId("round-trip-manifest-msi-tool");
			ToolId orphanToolId = new ToolId("orphan-manifest-msi-tool");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000018"));
			ToolDeploymentId orphanDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000019"));
			WriteState(
				new PersistedToolState(
					currentToolId,
					currentDeploymentId,
					CurrentMsiProductCode: "ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF",
					CurrentMsiManualInstall: false,
					CurrentMsiRequiresElevation: true),
				new PersistedToolState(
					orphanToolId,
					orphanDeploymentId,
					CurrentMsiProductCode: "11111111-2222-4333-8444-555555555555",
					CurrentMsiManualInstall: true,
					CurrentMsiRequiresElevation: false,
					IsPinned: true,
					IncludeCurrent: false));

			await using ToolCatalog catalog = CreateCatalog();
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Dictionary<string, JsonElement> items = document.RootElement.GetProperty("items")
				.EnumerateArray()
				.ToDictionary(item => item.GetProperty("id").GetString()!, StringComparer.Ordinal);

			JsonElement currentItem = items[currentToolId.ToString()];
			Assert.Equal("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF", currentItem.GetProperty("currentMsiProductCode").GetString());
			Assert.False(currentItem.GetProperty("currentMsiManualInstall").GetBoolean());
			Assert.True(currentItem.GetProperty("currentMsiRequiresElevation").GetBoolean());

			JsonElement orphanItem = items[orphanToolId.ToString()];
			Assert.False(orphanItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(orphanItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(orphanItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Fact]
		public async Task CatalogStateWritesAreSerialized()
		{
			int activeWrites = 0;
			int maximumActiveWrites = 0;
			int writeCount = 0;
			TaskCompletionSource firstWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				int currentWrites = Interlocked.Increment(ref activeWrites);
				InterlockedMax(ref maximumActiveWrites, currentWrites);
				int currentWrite = Interlocked.Increment(ref writeCount);
				if (currentWrite == 1)
				{
					firstWriteEntered.TrySetResult();
					await releaseFirstWrite.Task;
				}
				else
				{
					secondWriteEntered.TrySetResult();
				}
				Interlocked.Decrement(ref activeWrites);
			}

			ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			try
			{
				Task firstSave = SaveStateAsync(catalog);
				await firstWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				Task secondSave = SaveStateAsync(catalog);
				await Task.Yield();
				Assert.False(secondWriteEntered.Task.IsCompleted);

				releaseFirstWrite.TrySetResult();
				await secondWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				await Task.WhenAll(firstSave, secondSave);
				Assert.Equal(1, maximumActiveWrites);
			}
			finally
			{
				releaseFirstWrite.TrySetResult();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task TerminalManifestMsiPersistenceCannotBeOverwrittenByAnOlderSnapshot()
		{
			ToolId toolId = new ToolId("terminal-manifest-msi-state-ordering-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000077"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000078"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, previousDeploymentId);

			int writeCount = 0;
			bool intentWasDurablyWritten = false;
			bool runnerSawDurableIntent = false;
			TaskCompletionSource firstWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				int currentWrite = Interlocked.Increment(ref writeCount);
				if (currentWrite == 1)
				{
					firstWriteEntered.TrySetResult();
					await releaseFirstWrite.Task.WaitAsync(cancellationToken);
				}
				else if (currentWrite == 2)
				{
					using JsonDocument document = JsonDocument.Parse(data);
					JsonElement[] savedItems = document.RootElement.GetProperty("items").EnumerateArray().ToArray();
					if (savedItems.Length == 1
						&& savedItems[0].TryGetProperty("msiLifecycleIntent", out JsonElement intent)
						&& intent.TryGetProperty("operation", out JsonElement operation)
						&& intent.TryGetProperty("deploymentId", out JsonElement intentDeploymentId)
						&& intent.TryGetProperty("expectedProductCode", out JsonElement expectedProductCode))
					{
						Volatile.Write(ref intentWasDurablyWritten, operation.GetInt32() == (int)MsiLifecycleOperation.Update
							&& intentDeploymentId.GetString() == deploymentId.Id.ToString()
							&& expectedProductCode.GetString() == ManifestProductCode);
					}
					secondWriteEntered.TrySetResult();
				}

				FileReference.WriteAllBytes(file, data);
			}

			bool targetProductIsRegistered = false;
			TaskCompletionSource runnerCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref runnerSawDurableIntent, Volatile.Read(ref intentWasDurablyWritten));
				Volatile.Write(ref targetProductIsRegistered, true);
				runnerCompleted.TrySetResult();
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && Volatile.Read(ref targetProductIsRegistered)),
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: ControlledStateWriter);

			try
			{
				catalog.SetPinned(toolId, true);
				await firstWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));

				MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
				ApplyAndFlush(catalog, MakeTool(toolId, "Terminal Manifest MSI State Ordering", latest: deployment));

				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				object deploymentTask = GetDeploymentTask(catalog, toolId);

				// An older background snapshot must not let an MSI process run before its intent is durable.
				await Task.Yield();
				Assert.False(runnerCompleted.Task.IsCompleted);

				releaseFirstWrite.TrySetResult();
				await secondWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				await WaitForDeploymentTaskAsync(deploymentTask);
				catalog.UpdateMainThread();
				Assert.True(runnerCompleted.Task.IsCompleted, item.Pending?.Message ?? "MSI execution must start after its durable lifecycle intent.");
				Assert.True(Volatile.Read(ref intentWasDurablyWritten), "The lifecycle intent must be written before MSI execution.");
				Assert.True(Volatile.Read(ref runnerSawDurableIntent), "MSI execution must wait for its durable lifecycle intent.");

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
				Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
				Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
			}
			finally
			{
				releaseFirstWrite.TrySetResult();
			}
		}

		[Fact]
		public async Task DisposeWaitsForInFlightStateWriteBeforeReleasingStateWriterGate()
		{
			TaskCompletionSource writeEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				writeEntered.TrySetResult();
				await releaseWrite.Task;
			}

			ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			try
			{
				Task saveTask = SaveStateAsync(catalog);
				await writeEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				Task disposeTask = catalog.DisposeAsync().AsTask();
				await Task.Yield();
				Assert.False(disposeTask.IsCompleted);

				releaseWrite.TrySetResult();
				await disposeTask;
				await saveTask;
			}
			finally
			{
				releaseWrite.TrySetResult();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task DisposeWaitsForFireAndForgetStateWriteAndPersistsFinalState()
		{
			int writeCount = 0;
			TaskCompletionSource firstWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				int currentWrite = Interlocked.Increment(ref writeCount);
				if (currentWrite == 1)
				{
					firstWriteEntered.TrySetResult();
					await releaseFirstWrite.Task;
				}

				FileReference.WriteAllBytes(file, data);
			}

			ToolCatalog catalog = CreateCatalogWithStateWriter(ControlledStateWriter);
			try
			{
				catalog.AutoUpdate = false;
				await firstWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));

				Task disposeTask = catalog.DisposeAsync().AsTask();
				await Task.Yield();
				Assert.False(disposeTask.IsCompleted);

				releaseFirstWrite.TrySetResult();
				await disposeTask;

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.False(document.RootElement.GetProperty("autoUpdate").GetBoolean());
			}
			finally
			{
				releaseFirstWrite.TrySetResult();
				await catalog.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DeploymentTaskPublishesStateBeforeSynchronousExecutorRunsWork(bool isAutomaticUpdate)
		{
			ToolDeploymentInfo deployment = new ToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000020")),
				"1.0");
			TaskCompletionSource executorEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool workStarted = false;

			// Invoke the delegate during construction so the start gate must protect the task's published state.
			Task RunSynchronously(Func<Task> task)
			{
				executorEntered.TrySetResult();
				Task result = task();
				Assert.False(workStarted);
				return result;
			}

			ToolCatalog.DeploymentTask deploymentTask = new ToolCatalog.DeploymentTask(
				deployment,
				_ =>
				{
					workStarted = true;
					return Task.CompletedTask;
				},
				null,
				false,
				isAutomaticUpdate,
				RunSynchronously);

			Assert.True(executorEntered.Task.IsCompleted);
			await deploymentTask.WaitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));
			Assert.True(workStarted);
			Assert.Equal(isAutomaticUpdate, deploymentTask.IsAutomaticUpdate);
			Assert.True(deploymentTask.IsCompleted);
			Assert.Null(GetDeploymentTaskCancellationSource(deploymentTask));
		}

		[Fact]
		public async Task ImmediateDeploymentCompletionPublishesTaskBeforeExecutionAndAllowsReplacement()
		{
			ToolId toolId = new ToolId("immediate-deployment-tool");
			MarketplaceToolDeployment firstDeployment = MakeMarketplaceDeployment("000000000000000000000020", "1.0");
			MarketplaceToolDeployment secondDeployment = MakeMarketplaceDeployment("000000000000000000000021", "2.0");
			ToolCatalog catalog = CreateCatalog();
			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Immediate Deployment Tool", latest: firstDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();

				object firstTask = GetDeploymentTask(catalog, toolId);
				await WaitForDeploymentTaskAsync(firstTask);
				Assert.True(GetDeploymentTaskIsCompleted(firstTask));
				Assert.Null(GetDeploymentTaskCancellationSource(firstTask));

				ApplyAndFlush(catalog, MakeTool(toolId, "Immediate Deployment Tool", latest: secondDeployment));
				item.Install();
				object secondTask = GetDeploymentTask(catalog, toolId);
				Assert.NotSame(firstTask, secondTask);
				await WaitForDeploymentTaskAsync(secondTask);
				Assert.True(GetDeploymentTaskIsCompleted(secondTask));
				Assert.Null(GetDeploymentTaskCancellationSource(secondTask));

				ToolDeploymentId cancellationDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000022"));
				MarketplaceToolDeployment cancellationDeployment = new MarketplaceToolDeployment(cancellationDeploymentId, "3.0")
				{
					ExtractAsync = (_, cancellationToken) => Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken),
				};
				TaskCompletionSource pendingReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				Action onItemChanged = () =>
				{
					if (item.Pending?.Deployment?.Id == cancellationDeploymentId)
					{
						pendingReady.TrySetResult();
					}
				};
				item.OnItemChanged += onItemChanged;
				try
				{
					ApplyAndFlush(catalog, MakeTool(toolId, "Immediate Deployment Tool", latest: cancellationDeployment));
					item.Install();
					await pendingReady.Task.WaitAsync(TimeSpan.FromSeconds(30));
					item.Cancel();

					object cancellationTask = GetDeploymentTask(catalog, toolId);
					await WaitForDeploymentTaskAsync(cancellationTask);
					Assert.True(GetDeploymentTaskIsCompleted(cancellationTask));
					Assert.Null(GetDeploymentTaskCancellationSource(cancellationTask));
				}
				finally
				{
					item.OnItemChanged -= onItemChanged;
				}
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task UninstallPersistsClearedStateBeforeCleanupCanBeInterrupted()
		{
			// Simulate exit at the cleanup boundary. The catalog must already be durable and the payload can remain for a later cleanup pass.
			ToolId toolId = new ToolId("sample-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000013"));
			DirectoryReference toolDir = WriteInstalledState(toolId, deploymentId);
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), "{}");

			TaskCompletionSource<bool> cleanupBoundary = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			await using ToolCatalog catalog = CreateCatalog(() =>
			{
				try
				{
					byte[] state = FileReference.ReadAllBytes(_configFile);
					using JsonDocument document = JsonDocument.Parse(state);
					JsonElement current = document.RootElement.GetProperty("items")[0].GetProperty("current");
					cleanupBoundary.TrySetResult(current.ValueKind == JsonValueKind.Null);
				}
				catch (Exception ex)
				{
					cleanupBoundary.TrySetException(ex);
				}
				throw new OperationCanceledException();
			});

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();

			Assert.True(await cleanupBoundary.Task.WaitAsync(TimeSpan.FromSeconds(30)));
			Assert.True(DirectoryReference.Exists(toolDir));
		}

		[Fact]
		public async Task MsiRunnerTreatsOutputReadSetupFailureAsStartedTerminalProcess()
		{
			await using ToolCatalog catalog = CreateCatalog();
			string dotnetHostPath = Environment.GetEnvironmentVariable("DOTNET_HOST_PATH") ?? String.Empty;
			Assert.SkipUnless(File.Exists(dotnetHostPath), "DOTNET_HOST_PATH must point to the .NET host.");
			ProcessStartInfo startInfo = new ProcessStartInfo
			{
				FileName = dotnetHostPath,
				UseShellExecute = false,
				RedirectStandardOutput = false,
				RedirectStandardError = false,
				CreateNoWindow = true,
			};
			startInfo.ArgumentList.Add("--version");

			MsiProcessResult result = await InvokeMsiCommandRunnerAsync(catalog, startInfo);

			Assert.True(result.ProcessStarted);
			Assert.True(result.TerminalExitObserved);
			Assert.Equal(0, result.ExitCode);
		}

		[Fact]
		public async Task RootManifestMsiUsesDeclaredNestedPackageAndIgnoresIncoming()
		{
			ToolId toolId = new ToolId("root-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000030"));
			List<string> packageReads = new List<string>();
			string? runnerPath = null;
			List<string>? runnerArguments = null;
			bool registered = false;

			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				runnerPath = startInfo.FileName;
				runnerArguments = startInfo.ArgumentList.ToList();
				Volatile.Write(ref registered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				packageReads.Add(packageFile.FullName);
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode);
				File.WriteAllBytes(Path.Combine(directory.FullName, "decoy.msi"), Array.Empty<byte>());
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json.incoming"), "{ \"installer\": { \"type\": \"msi\" } }");
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Root Manifest MSI", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			DirectoryReference currentDirectory = Assert.IsType<DirectoryReference>(current.Dir);
			string expectedPackage = Path.Combine(currentDirectory.FullName, "nested", "declared.msi");
			Assert.Equal(new[] { expectedPackage }, packageReads);
			Assert.Equal(TestSystemMsiExecPath, runnerPath);
			Assert.Equal(new[] { "/I", expectedPackage, "/norestart" }, runnerArguments);
			Assert.Equal(deploymentId, current.Id);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task ManifestMsiTransitionRequiresSeparateRemoval(bool targetIsManifestMsi)
		{
			ToolId toolId = new ToolId($"manifest-msi-transition-{targetIsManifestMsi}");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000046"));
			ToolDeploymentId targetDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000047"));
			if (targetIsManifestMsi)
			{
				DirectoryReference previousToolDirectory = WriteInstalledState(toolId, previousDeploymentId, LegacyMsiProductCode);
				DirectoryReference.CreateDirectory(previousToolDirectory);
				FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");
			}
			else
			{
				DirectoryReference previousToolDirectory = WriteState(new PersistedToolState(
					toolId,
					previousDeploymentId,
					CurrentMsiProductCode: PreviousManifestProductCode,
					CurrentMsiManualInstall: false,
					CurrentMsiRequiresElevation: false));
				DirectoryReference.CreateDirectory(previousToolDirectory);
				FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");
			}

			int runnerCalls = 0;
			int packageReads = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				Interlocked.Increment(ref packageReads);
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(targetDeploymentId.Id.ToString(), "2.0", directory =>
			{
				if (targetIsManifestMsi)
				{
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode);
				}
				else
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				}
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Transition", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(0, Volatile.Read(ref packageReads));
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task IncomingManifestMsiCannotActivateOrFallBackToMarketplaceMsi(bool invalidIncomingManifest)
		{
			ToolId toolId = new ToolId("incoming-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000031"));
			int runnerCalls = 0;
			int packageReads = 0;

			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				Interlocked.Increment(ref packageReads);
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
				if (invalidIncomingManifest)
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json.incoming"), "{ \"installer\": { \"type\": \"msi\" } }");
				}
				else
				{
					WriteManifestMsi(directory, "Toolbox.json.incoming", "nested/incoming.msi", ManifestProductCode);
				}
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Incoming Manifest MSI", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(0, Volatile.Read(ref packageReads));
			Assert.Null(item.Current);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.True(pending.ShowLogLink);
		}

		[Fact]
		public async Task MalformedMsiManifestNeverFallsBackToArchiveInstall()
		{
			ToolId toolId = new ToolId("malformed-root-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000148"));
			int runnerCalls = 0;
			int packageReads = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				Interlocked.Increment(ref packageReads);
				productCode = LegacyMsiProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => true,
				() => TestSystemMsiExecPath);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{ \"installer\": { \"type\": \"msi\" } }");
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Malformed MSI Manifest", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(0, Volatile.Read(ref packageReads));
			Assert.Null(item.Current);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
		}

		[Fact]
		public async Task ManifestMsiPackageProductCodeMismatchNeverStartsMsiexec()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("manifest-msi-mismatch-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000032"));
			int runnerCalls = 0;
			int packageReads = 0;

			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				Interlocked.Increment(ref packageReads);
				productCode = PreviousManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Mismatch", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref packageReads));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiOffWindowsDoesNotReadPackageOrStartRunner()
		{
			ToolId toolId = new ToolId("manifest-msi-off-windows-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000033"));
			int runnerCalls = 0;
			int packageReads = 0;

			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				Interlocked.Increment(ref packageReads);
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => true,
				() => false,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Off Windows", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref packageReads));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiUpdateUsesInstallAndPersistsCurrentLifecycleState()
		{
			ToolId toolId = new ToolId("manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000034"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000035"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{ \"uninstallCommand\": { \"fileName\": \"missing-uninstaller.exe\" } }");

			List<string>? runnerArguments = null;
			bool registered = false;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				runnerArguments = startInfo.ArgumentList.ToList();
				Volatile.Write(ref registered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, manualInstall: true, requiresElevation: true));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Update", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.NotNull(runnerArguments);
			Assert.Equal("/I", runnerArguments[0]);
			Assert.Equal("/norestart", runnerArguments[2]);
			Assert.DoesNotContain("/x", runnerArguments);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.True(current.Config.ManualInstall);
			Assert.True(current.Config.RequiresElevation);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.True(savedItem.GetProperty("currentMsiManualInstall").GetBoolean());
			Assert.True(savedItem.GetProperty("currentMsiRequiresElevation").GetBoolean());
		}

		[Fact]
		public async Task ManifestMsiTerminalVerificationRejectsRelatedPreviousProduct()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("manifest-msi-terminal-exact-product");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000195"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000196"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiUpgradeCode: UpgradeCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			bool installerCompleted = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref installerCompleted, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "2.0.0");
				return true;
			};
			MsiProductResolver resolver = (productCode, upgradeCode, _, _) =>
			{
				if (String.Equals(productCode, PreviousManifestProductCode, StringComparison.Ordinal))
				{
					return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(PreviousManifestProductCode, MsiInstallContext.Machine, null));
				}

				Assert.True(Volatile.Read(ref installerCompleted));
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(PreviousManifestProductCode, MsiInstallContext.Machine, null));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("The identity seam must be used.");
				},
				_ => throw new InvalidOperationException("The explicit resolver must be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader,
				msiProductResolver: resolver);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "2.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/installer.msi", ManifestProductCode, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI terminal exact product", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(previousDeploymentId, item.Current?.Id);
			Assert.True(item.Pending?.Failed);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("msiLifecycleIntent").GetProperty("expectedProductCode").GetString());
		}

		[Fact]
		public async Task SuccessfulManifestMsiUpdateRequestsCleanupAfterStateSave()
		{
			ToolId toolId = new ToolId("manifest-msi-update-cleanup-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000048"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000049"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource stateWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseStateWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int cleanupCalls = 0;
			bool targetRegistered = false;
			async Task ControlledStateWriter(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				stateWriteEntered.TrySetResult();
				await releaseStateWrite.Task;
				FileReference.WriteAllBytes(file, data);
			}
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref targetRegistered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && Volatile.Read(ref targetRegistered)),
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls),
				ControlledStateWriter);

			try
			{
				MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
				ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Update Cleanup", latest: deployment));

				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				await stateWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.Equal(0, Volatile.Read(ref cleanupCalls));

				releaseStateWrite.TrySetResult();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

				Assert.Equal(1, Volatile.Read(ref cleanupCalls));
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(deploymentId, current.Id);
			}
			finally
			{
				releaseStateWrite.TrySetResult();
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task FailedManifestMsiUpdateRetainsCurrentOnlyWhenPersistedProductRemainsRegistered(bool previousProductIsRegistered)
		{
			ToolId toolId = new ToolId("failed-manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000036"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000037"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 1, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && previousProductIsRegistered,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Failed Manifest MSI Update", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			if (previousProductIsRegistered)
			{
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(previousDeploymentId, current.Id);
				Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
				Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			else
			{
				Assert.Null(item.Current);
				Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
				Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			}
		}

		[Fact]
		public async Task UnobservedManifestMsiUpdateRetainsPriorIdentityUntilTerminalOutcomeIsKnown()
		{
			ToolId toolId = new ToolId("unobserved-manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000079"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000080"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int registrationQueries = 0;
			bool previousProductIsRegistered = true;
			MsiCommandRunner runner = (_, _, _) =>
				Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode && previousProductIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Unobserved Manifest MSI Update", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int queriesBeforeInstall = registrationQueries;
			previousProductIsRegistered = false;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(queriesBeforeInstall, registrationQueries);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
		}

		[Fact]
		public async Task UnobservedManifestMsiUpdateAfterCancellationPreservesTerminalFailure()
		{
			ToolId toolId = new ToolId("cancelled-unobserved-manifest-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000082"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000083"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool stateWriterCalled = false;
			bool stateWriterCanBeCancelled = true;
			MsiCommandRunner runner = async (_, _, _) =>
			{
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				return new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed"));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				stateWriterCalled = true;
				stateWriterCanBeCancelled = cancellationToken.CanBeCanceled;
				cancellationToken.ThrowIfCancellationRequested();
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: stateWriter);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled Unobserved Manifest MSI Update", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			object deploymentTask;
			try
			{
				item.Install();
				deploymentTask = GetDeploymentTask(catalog, toolId);
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(GetDeploymentTaskCancellationSource(deploymentTask));
				cancellationSource.Cancel();
			}
			finally
			{
				releaseRunner.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();

			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("terminal result", pending.Message, StringComparison.OrdinalIgnoreCase);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			Assert.True(stateWriterCalled);
			Assert.False(stateWriterCanBeCancelled);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
		}

		[Fact]
		public async Task UnobservedLegacyMsiRemovalDuringUpdateAfterCancellationPreservesTerminalFailure()
		{
			ToolId toolId = new ToolId("cancelled-unobserved-legacy-msi-update-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000084"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000085"));
			DirectoryReference previousToolDirectory = WriteInstalledState(toolId, previousDeploymentId, LegacyMsiProductCode);
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool stateWriterCalled = false;
			bool stateWriterCanBeCancelled = true;
			MsiCommandRunner runner = async (_, _, _) =>
			{
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				return new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed"));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = LegacyMsiProductCode;
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				stateWriterCalled = true;
				stateWriterCanBeCancelled = cancellationToken.CanBeCanceled;
				cancellationToken.ThrowIfCancellationRequested();
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == LegacyMsiProductCode,
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: stateWriter);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled Unobserved Legacy MSI Update", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			object deploymentTask;
			try
			{
				item.Install();
				deploymentTask = GetDeploymentTask(catalog, toolId);
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(GetDeploymentTaskCancellationSource(deploymentTask));
				cancellationSource.Cancel();
			}
			finally
			{
				releaseRunner.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();

			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("terminal result", pending.Message, StringComparison.OrdinalIgnoreCase);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			Assert.True(stateWriterCalled);
			Assert.False(stateWriterCanBeCancelled);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("msiProductId").GetString());
		}

		[Fact]
		public async Task InvalidIncomingLegacyMsiDoesNotUninstallCurrentDeployment()
		{
			ToolId toolId = new ToolId("cancelled-legacy-msi-pre-start-install-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000086"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000087"));
			DirectoryReference previousToolDirectory = WriteInstalledState(toolId, previousDeploymentId, LegacyMsiProductCode);
			DirectoryReference.CreateDirectory(previousToolDirectory);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int runnerCalls = 0;
			bool stateWriterCalled = false;
			bool stateWriterCanBeCancelled = true;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				stateWriterCalled = true;
				stateWriterCanBeCancelled = cancellationToken.CanBeCanceled;
				cancellationToken.ThrowIfCancellationRequested();
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == LegacyMsiProductCode,
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: stateWriter);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled Legacy MSI Pre-Start Install", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("Show Log", pending.Message, StringComparison.Ordinal);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.True(stateWriterCalled);
			Assert.False(stateWriterCanBeCancelled);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("msiProductId").GetString());
		}

		[Fact]
		public async Task MarketplaceCannotAdoptManifestMsiWithoutPersistedIdentity()
		{
			ToolId toolId = new ToolId("external-manifest-msi-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000081"));
			ToolConfig config = new ToolConfig
			{
				Installer = new ToolInstallerConfig
				{
					Type = "msi",
					Path = "tool.msi",
					ProductCode = ManifestProductCode,
				},
			};
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "1.0", DirectoryReference.Combine(_tempRoot, "external-manifest-msi"), config);

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "External Manifest MSI", current: current));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task ManifestMsiStartFailureReconcilesPreviousStateFromRegistration(bool previousProductIsRegistered)
		{
			ToolId toolId = new ToolId("manifest-msi-start-failure-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000050"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000051"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(false, false, false, null, new InvalidOperationException("start failed")));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && previousProductIsRegistered,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Start Failure", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			if (previousProductIsRegistered)
			{
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(previousDeploymentId, current.Id);
				Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			else
			{
				Assert.Null(item.Current);
				Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
				Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			}
		}

		[Fact]
		public async Task ManifestMsiUacDismissalDoesNotReconcilePreviousState()
		{
			ToolId toolId = new ToolId("manifest-msi-uac-dismissal-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000052"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000053"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int registrationQueries = 0;
			bool previousProductIsRegistered = true;
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(false, false, true, null, new System.ComponentModel.Win32Exception(1223)));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode && previousProductIsRegistered;
				},
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI UAC Dismissal", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int queriesBeforeInstall = registrationQueries;
			previousProductIsRegistered = false;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(queriesBeforeInstall, registrationQueries);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
			using (JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
			}

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Equal(2, Volatile.Read(ref runnerCalls));
		}

		[Fact]
		public async Task ManifestMsiGateCancellationClearsIntentAndAllowsRetry()
		{
			using SentryTestScope sentry = new SentryTestScope();
			ToolId blockerId = new ToolId("manifest-msi-gate-blocker");
			ToolId targetId = new ToolId("manifest-msi-gate-cancelled");
			ToolDeploymentId blockerDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b8"));
			ToolDeploymentId targetDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b9"));
			TaskCompletionSource blockerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseBlocker = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource targetIntentPersisted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool blockerRegistered = false;
			bool targetRegistered = false;
			int targetRunnerCalls = 0;

			MsiCommandRunner runner = async (toolName, _, _) =>
			{
				if (toolName == blockerId.ToString())
				{
					blockerStarted.TrySetResult();
					await releaseBlocker.Task;
					Volatile.Write(ref blockerRegistered, true);
					return new MsiProcessResult(true, true, false, 0, null);
				}
				Assert.Equal(targetId.ToString(), toolName);
				Interlocked.Increment(ref targetRunnerCalls);
				Volatile.Write(ref targetRegistered, true);
				return new MsiProcessResult(true, true, false, 0, null);
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = packageFile.FullName.Contains(blockerId.ToString(), StringComparison.Ordinal)
					? ManifestProductCode
					: PreviousManifestProductCode;
				return true;
			};
			CatalogStateWriter stateWriter = (file, data, cancellationToken) =>
			{
				cancellationToken.ThrowIfCancellationRequested();
				using JsonDocument document = JsonDocument.Parse(data);
				JsonElement target = document.RootElement.GetProperty("items").EnumerateArray()
					.FirstOrDefault(item => item.GetProperty("id").GetString() == targetId.ToString());
				if (target.ValueKind != JsonValueKind.Undefined && target.TryGetProperty("msiLifecycleIntent", out _))
				{
					targetIntentPersisted.TrySetResult();
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode ? Volatile.Read(ref blockerRegistered) : Volatile.Read(ref targetRegistered),
				() => true,
				() => TestSystemMsiExecPath,
				stateWriter: stateWriter, sentry: sentry.Sentry);
			MarketplaceToolDeployment blockerDeployment = MakeMarketplaceDeployment(blockerDeploymentId.ToString(), "1.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/blocker.msi", ManifestProductCode));
			MarketplaceToolDeployment targetDeployment = MakeMarketplaceDeployment(targetDeploymentId.ToString(), "1.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/target.msi", PreviousManifestProductCode));
			ApplyAndFlush(catalog,
				MakeTool(blockerId, "MSI gate blocker", latest: blockerDeployment),
				MakeTool(targetId, "Cancelled MSI gate waiter", latest: targetDeployment));
			IToolCatalogItem blocker = ((IToolCatalog)catalog).Items.Single(item => item.Id == blockerId);
			IToolCatalogItem target = ((IToolCatalog)catalog).Items.Single(item => item.Id == targetId);

			object blockerTask;
			try
			{
				blocker.Install();
				blockerTask = GetDeploymentTask(catalog, blockerId);
				await blockerStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				target.Install();
				object cancelledTask = GetDeploymentTask(catalog, targetId);
				await targetIntentPersisted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				target.Cancel();
				await WaitForDeploymentTaskAsync(cancelledTask);
				Assert.Equal(0, Volatile.Read(ref targetRunnerCalls));

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedTarget = document.RootElement.GetProperty("items").EnumerateArray()
					.Single(item => item.GetProperty("id").GetString() == targetId.ToString());
				Assert.False(savedTarget.TryGetProperty("msiLifecycleIntent", out _));
			}
			finally
			{
				releaseBlocker.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(blockerTask);

			target.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, targetId));
			Assert.Equal(1, Volatile.Read(ref targetRunnerCalls));
			Assert.Equal(targetDeploymentId, target.Current?.Id);
			await sentry.FlushAsync();
			JsonElement cancelledTrace = Assert.Single(sentry.Transport.Transactions.Where(transaction => transaction.GetProperty("contexts").GetProperty("trace").GetProperty("status").GetString() == "cancelled"));
			Assert.Contains(cancelledTrace.GetProperty("spans").EnumerateArray(), span => span.GetProperty("op").GetString() == "msi.wait" && span.GetProperty("status").GetString() == "cancelled");
			Assert.DoesNotContain(cancelledTrace.GetProperty("spans").EnumerateArray(), span => span.GetProperty("op").GetString() == "msi.execute");
			Assert.Empty(sentry.Transport.Events);

		}

		[Fact]
		public async Task ManifestMsiRemovalUsesPersistedIdentityAndElevationAfterCacheLoss()
		{
			ToolId toolId = new ToolId("manifest-msi-cacheless-removal-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000038"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: true));
			CreateManagedStagingDirectory(toolId, deploymentId);

			List<string>? runnerArguments = null;
			bool? runnerElevated = null;
			bool registered = true;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				runnerArguments = startInfo.ArgumentList.ToList();
				runnerElevated = startInfo.UseShellExecute && startInfo.Verb == "runas";
				Volatile.Write(ref registered, false);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.Current);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(new[] { "/x", $"{{{PreviousManifestProductCode}}}", "/norestart" }, runnerArguments);
			Assert.True(runnerElevated);
			Assert.Null(item.Current);
			Assert.Equal(1, Volatile.Read(ref cleanupCalls));

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		// Another user who can change the managed tools folder could swap the package that msiexec then runs as administrator.
		// A tool that runs as the user gains nothing from the check, so a shared folder must not lock it out.
		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task SharedManagedToolsFolderBlocksOnlyElevatedManifestMsiInstall(bool requiresElevation)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			ToolId toolId = new ToolId("shared-root-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000005a1"));
			DirectoryReference.CreateDirectory(_toolsDir);
			TestDirectories.SetPrivateAccess(_toolsDir.FullName, OtherAccountChangeEntry);
			int runnerCalls = 0;
			bool registered = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				Volatile.Write(ref registered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, manualInstall: true, requiresElevation: requiresElevation));
			ApplyAndFlush(catalog, MakeTool(toolId, "Shared Root Tool", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			if (requiresElevation)
			{
				Assert.Equal(0, Volatile.Read(ref runnerCalls));
				Assert.Null(item.Current);
				PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
				Assert.True(pending.Failed);
				Assert.Contains(ManagedToolStorage.SharedRootError, pending.Message, StringComparison.Ordinal);
				Assert.Contains(_toolsDir.FullName, pending.Message, StringComparison.OrdinalIgnoreCase);

				// Fixing the folder permissions must be enough to retry, so the refusal leaves no recovery state behind.
				TestDirectories.SetPrivateAccess(_toolsDir.FullName);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			}

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.Equal(deploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
		}

		// Removal by product code runs the package that Windows cached at install time, not a file from the managed tools folder.
		[Fact]
		public async Task ElevatedManifestMsiRemovalRunsFromSharedManagedToolsFolder()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			ToolId toolId = new ToolId("shared-root-removal-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000005a2"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: true,
				ManagedToolsRoot: _toolsDir.FullName));
			CreateManagedStagingDirectory(toolId, deploymentId);
			TestDirectories.SetPrivateAccess(_toolsDir.FullName, OtherAccountChangeEntry);

			List<string>? runnerArguments = null;
			bool registered = true;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				runnerArguments = startInfo.ArgumentList.ToList();
				Volatile.Write(ref registered, false);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(new[] { "/x", $"{{{PreviousManifestProductCode}}}", "/norestart" }, runnerArguments);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiRemovalWhenAlreadyUnregisteredClearsStateWithoutStartingProcess()
		{
			ToolId toolId = new ToolId("manifest-msi-already-absent-removal-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000044"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, deploymentId);

			int runnerCalls = 0;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => false,
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(1, Volatile.Read(ref cleanupCalls));
			Assert.Null(item.Current);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
		}

		[Fact]
		public async Task ManifestMsiNonzeroRemovalWithAbsentRegistrationClearsPersistedStateWithoutCleanup()
		{
			ToolId toolId = new ToolId("manifest-msi-nonzero-absent-removal-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000045"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: true,
				CurrentMsiRequiresElevation: true));
			CreateManagedStagingDirectory(toolId, deploymentId);

			int cleanupCalls = 0;
			bool registered = true;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref registered, false);
				return Task.FromResult(new MsiProcessResult(true, true, false, 1603, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(item.Current);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Equal(0, Volatile.Read(ref cleanupCalls));

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
		}

		[Theory]
		[InlineData("uac-cancelled")]
		[InlineData("start-failed")]
		[InlineData("terminal-unobserved")]
		[InlineData("registration-remains")]
		public async Task ManifestMsiFailedRemovalRetainsStateAndSkipsCleanup(string outcome)
		{
			ToolId toolId = new ToolId($"manifest-msi-removal-{outcome}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000039"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, deploymentId);

			int cleanupCalls = 0;
			MsiProcessResult runnerResult = outcome switch
			{
				"uac-cancelled" => new MsiProcessResult(false, false, true, null, new System.ComponentModel.Win32Exception(1223)),
				"start-failed" => new MsiProcessResult(false, false, false, null, new InvalidOperationException("start failed")),
				"terminal-unobserved" => new MsiProcessResult(true, false, false, null, new InvalidOperationException("wait failed")),
				"registration-remains" => new MsiProcessResult(true, true, false, 0, null),
				_ => throw new InvalidOperationException($"Unknown test outcome {outcome}"),
			};
			MsiCommandRunner runner = (_, _, _) => Task.FromResult(runnerResult);
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode,
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.NotNull(item.Current);
			Assert.Equal(0, Volatile.Read(ref cleanupCalls));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task ManifestMsiObservedCancellationReconcilesRegistration(bool productRemainsRegistered)
		{
			ToolId toolId = new ToolId($"manifest-msi-cancelled-removal-{productRemainsRegistered}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000054"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, deploymentId);

			int cleanupCalls = 0;
			bool registered = true;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref registered, productRemainsRegistered);
				return Task.FromResult(new MsiProcessResult(true, true, true, 1602, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath,
				() => Interlocked.Increment(ref cleanupCalls));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref cleanupCalls));
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			if (productRemainsRegistered)
			{
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
				Assert.Equal(deploymentId, current.Id);
				Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			else
			{
				Assert.Null(item.Current);
				PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
				Assert.True(pending.Failed);
				Assert.Contains("cancel", pending.Message!, StringComparison.OrdinalIgnoreCase);
				Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
				Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
				Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
				Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
			}
		}

		[Fact]
		public async Task ManifestMsiPersistsSuccessfulTerminalResultAfterDeploymentCancellation()
		{
			using SentryTestScope sentry = new SentryTestScope();
			ToolId toolId = new ToolId("manifest-msi-post-start-cancellation-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000040"));
			TaskCompletionSource runnerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseRunner = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool registered = false;
			MsiCommandRunner runner = async (_, _, _) =>
			{
				runnerStarted.TrySetResult();
				await releaseRunner.Task;
				Volatile.Write(ref registered, true);
				return new MsiProcessResult(true, true, false, 0, null);
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == ManifestProductCode && Volatile.Read(ref registered),
				() => true,
				() => TestSystemMsiExecPath, sentry: sentry.Sentry);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Post-Start Cancellation", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			try
			{
				item.Install();
				await runnerStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				item.Cancel();
			}
			finally
			{
				releaseRunner.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.NotNull(item.Current);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			await sentry.FlushAsync();
			JsonElement transaction = Assert.Single(sentry.Transport.Transactions);
			Assert.Equal("ok", transaction.GetProperty("contexts").GetProperty("trace").GetProperty("status").GetString());
			JsonElement execution = Assert.Single(transaction.GetProperty("spans").EnumerateArray().Where(span => span.GetProperty("op").GetString() == "msi.execute"));
			Assert.Equal("ok", execution.GetProperty("status").GetString());
			Assert.Empty(sentry.Transport.Events);

		}

		[Fact]
		public async Task UnobservedManifestMsiTerminalExitPoisonsLaterLegacyMsiStart()
		{
			ToolId toolId = new ToolId("manifest-msi-terminal-poison-tool");
			ToolDeploymentId manifestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000041"));
			ToolDeploymentId legacyDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000042"));
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				_ => false,
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment manifestDeployment = MakeMarketplaceDeployment(manifestDeploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Terminal Poison", latest: manifestDeployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			MarketplaceToolDeployment legacyDeployment = MakeMarketplaceDeployment(legacyDeploymentId.Id.ToString(), "3.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Terminal Poison", latest: legacyDeployment, msiProductId: LegacyMsiProductCode));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task PoisonedMsiGatePreventsManifestRemovalRegistrationQuery()
		{
			ToolId toolId = new ToolId("poisoned-manifest-msi-removal-tool");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000055"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000056"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			int runnerCalls = 0;
			int registrationQueries = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, false, false, null, new InvalidOperationException("terminal exit was not observed")));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode =>
				{
					registrationQueries++;
					return productCode == PreviousManifestProductCode;
				},
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Poisoned Manifest MSI Removal", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			registrationQueries = 0;
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.Equal(0, registrationQueries);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(previousDeploymentId, current.Id);
		}

		[Fact]
		public async Task ManifestMsiRemovalRechecksWorkerDependentsAfterWaitingForMsiGate()
		{
			ToolId providerId = new ToolId("manifest-msi-dependent-provider");
			ToolId blockerId = new ToolId("manifest-msi-gate-blocker");
			ToolId dependentId = new ToolId("manifest-msi-new-dependent");
			ToolDeploymentId providerDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000057"));
			ToolDeploymentId blockerDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000058"));
			WriteState(new PersistedToolState(
				providerId,
				providerDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference providerToolDirectory = CreateManagedStagingDirectory(providerId, providerDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(providerToolDirectory, "Toolbox.json"), "{}");

			TaskCompletionSource firstMsiStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstMsi = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int blockerRunnerCalls = 0;
			int providerRemovalRunnerCalls = 0;
			int providerRegistrationQueries = 0;
			bool blockerRegistered = false;
			MsiCommandRunner runner = async (toolName, _, _) =>
			{
				if (toolName == blockerId.ToString())
				{
					Interlocked.Increment(ref blockerRunnerCalls);
					firstMsiStarted.TrySetResult();
					await releaseFirstMsi.Task;
				Volatile.Write(ref blockerRegistered, true);
					return new MsiProcessResult(true, true, false, 0, null);
				}
				if (toolName == providerId.ToString())
				{
					Interlocked.Increment(ref providerRemovalRunnerCalls);
					return new MsiProcessResult(true, true, false, 0, null);
				}
				throw new InvalidOperationException($"Unexpected MSI runner invocation for {toolName}.");
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			SinglePostSynchronizationContext synchronizationContext = new SinglePostSynchronizationContext();
			SynchronizationContext? previousSynchronizationContext = SynchronizationContext.Current;
			ToolCatalog catalog;
			try
			{
				SynchronizationContext.SetSynchronizationContext(synchronizationContext);
				catalog = CreateCatalogWithMsiSeams(
					runner,
					packageReader,
					productCode =>
					{
						if (productCode == PreviousManifestProductCode)
						{
							Interlocked.Increment(ref providerRegistrationQueries);
							return true;
						}
						return productCode == ManifestProductCode && Volatile.Read(ref blockerRegistered);
					},
					() => true,
					() => TestSystemMsiExecPath);
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousSynchronizationContext);
			}

			await using (catalog)
			{
				MarketplaceToolDeployment blockerDeployment = MakeMarketplaceDeployment(blockerDeploymentId.Id.ToString(), "2.0", directory =>
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode));
				catalog.SetMarketplaceTools(new[]
				{
					MakeTool(providerId, "Provider"),
					MakeTool(blockerId, "Gate Blocker", latest: blockerDeployment),
				});
				catalog.UpdateMainThread();

				IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(item => item.Id == providerId);
				IToolCatalogItem blocker = ((IToolCatalog)catalog).Items.Single(item => item.Id == blockerId);
				Assert.Empty(provider.RequiredByNames);
				providerRegistrationQueries = 0;

				object providerRemovalTask;
				object blockerInstallTask;
				try
				{
					blocker.Install();
					await firstMsiStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
					synchronizationContext.Reset();
					// This pending state is published only after the provider has registered its blocking MSI-gate wait.
					TaskCompletionSource providerWaitingForMsi = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
					Action onProviderChanged = () =>
					{
						if (provider.Pending is PendingToolDeploymentInfo pending
							&& !pending.Failed
							&& pending.Message == "Waiting to run installer...")
						{
							providerWaitingForMsi.TrySetResult();
						}
					};
					provider.OnItemChanged += onProviderChanged;
					try
					{
						provider.Uninstall();
						providerRemovalTask = GetDeploymentTask(catalog, providerId);
						blockerInstallTask = GetDeploymentTask(catalog, blockerId);
						await synchronizationContext.RunPostAsync();
						await providerWaitingForMsi.Task.WaitAsync(TimeSpan.FromSeconds(30));
						PendingToolDeploymentInfo waiting = Assert.IsType<PendingToolDeploymentInfo>(provider.Pending);
						Assert.False(waiting.Failed);
						Assert.Equal("Waiting to run installer...", waiting.Message);

						catalog.SetMarketplaceTools(new[]
						{
							MakeTool(providerId, "Provider"),
							MakeTool(blockerId, "Gate Blocker", latest: blockerDeployment),
							MakeTool(dependentId, "New Dependent", current: MakeCurrent(), deps: new[] { providerId }),
						});
						Assert.Empty(provider.RequiredByNames);
					}
					finally
					{
						provider.OnItemChanged -= onProviderChanged;
					}
				}
				finally
				{
					releaseFirstMsi.TrySetResult();
				}
				await WaitForDeploymentTaskAsync(blockerInstallTask);
				await WaitForDeploymentTaskAsync(providerRemovalTask);
				catalog.UpdateMainThread();

				Assert.Equal(1, blockerRunnerCalls);
				Assert.Equal(0, providerRemovalRunnerCalls);
				Assert.Equal(0, providerRegistrationQueries);
				Assert.Null(provider.Pending);
				CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(provider.Current);
				Assert.Equal(providerDeploymentId, current.Id);

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedProvider = document.RootElement.GetProperty("items").EnumerateArray().Single(savedItem => savedItem.GetProperty("id").GetString() == providerId.ToString());
				Assert.NotEqual(JsonValueKind.Null, savedProvider.GetProperty("current").ValueKind);
				Assert.Equal(PreviousManifestProductCode, savedProvider.GetProperty("currentMsiProductCode").GetString());
			}
		}

		[Fact]
		public async Task LegacyMsiUsesSystemRunnerWithExistingInstallAndRemovalArguments()
		{
			ToolId toolId = new ToolId("legacy-msi-system-runner-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000043"));
			List<(string FileName, List<string> Arguments)> invocations = new List<(string FileName, List<string> Arguments)>();
			bool installed = false;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				invocations.Add((startInfo.FileName, startInfo.ArgumentList.ToList()));
				Volatile.Write(ref installed, invocations.Count == 1);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = LegacyMsiProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == LegacyMsiProductCode && Volatile.Read(ref installed),
				() => true,
				() => TestSystemMsiExecPath);

			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				string packagePath = Path.Combine(directory.FullName, "legacy.msi");
				File.WriteAllBytes(packagePath, Array.Empty<byte>());
				Directory.CreateDirectory(Path.Combine(directory.FullName, "nested"));
				File.WriteAllBytes(Path.Combine(directory.FullName, "nested", "ignored.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Legacy MSI System Runner", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			string expectedPackage = Path.Combine(_toolsDir.FullName, toolId.ToString(), deploymentId.ToString(), "legacy.msi");
			Assert.Equal(2, invocations.Count);
			Assert.Equal(TestSystemMsiExecPath, invocations[0].FileName);
			Assert.Equal(new[] { "/I", expectedPackage, "/norestart" }, invocations[0].Arguments);
			Assert.Equal(TestSystemMsiExecPath, invocations[1].FileName);
			Assert.Equal(new[] { "/x", $"{{{LegacyMsiProductCode}}}", "/norestart" }, invocations[1].Arguments);
		}

		[Fact]
		public async Task ProductVersionObservationRecognisesAnAppUpdateDuringRefresh()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Reads Windows product-version metadata.");
			Assembly assembly = typeof(ToolCatalogTests).Assembly;
			string releaseVersion = Assert.IsType<AssemblyInformationalVersionAttribute>(assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()).InformationalVersion.Split('+')[0];
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig { WindowsProductVersionPath = assembly.Location },
			};
			CurrentToolDeploymentInfo current = MakeCurrent("previous-release", config);
			ToolId toolId = new ToolId("self-updated-tool");
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir);

			ApplyAndFlush(catalog, MakeTool(toolId, "Self-updated tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000002", releaseVersion)));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(releaseVersion, item.ObservedVersion);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
		}

		[Fact]
		public async Task ExactObservedVersionSuppressesAutomaticUpdateAndMismatchDoesNot()
		{
			const string ExpectedVersion = "1.2.3-exact";
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = "ObservedTool.exe",
				},
			};
			CurrentToolDeploymentInfo current = MakeCurrent("toolbox-deployment", config);
			DirectoryReference currentDirectory = Assert.IsType<DirectoryReference>(current.Dir);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "ObservedTool.exe"), String.Empty);
			ToolId exactToolId = new ToolId("externally-updated-tool");
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");

			await using (ToolCatalog exactCatalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				isWindows: () => true,
				peFileVersionReader: _ => ExpectedVersion))
			{
				ApplyAndFlush(exactCatalog, MakeTool(exactToolId, "Externally Updated Tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000002", ExpectedVersion)));

				IToolCatalogItem item = Assert.Single(((IToolCatalog)exactCatalog).Items);
				Assert.Equal(ExpectedVersion, item.ObservedVersion);
				Assert.Equal(current.Id, item.Current?.Id);
				Assert.Equal("toolbox-deployment", item.Current?.Version);
				Assert.Null(GetDeploymentTaskOrNull(exactCatalog, exactToolId));
			}

			ToolId mismatchToolId = new ToolId("mismatched-observed-tool");
			await using ToolCatalog mismatchCatalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				isWindows: () => true,
				peFileVersionReader: _ => "1.2.3-mismatch");
			ApplyAndFlush(mismatchCatalog, MakeTool(mismatchToolId, "Mismatched Observed Tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000003", ExpectedVersion)));

			IToolCatalogItem mismatchItem = ((IToolCatalog)mismatchCatalog).Items.Single(item => item.Id == mismatchToolId);
			Assert.NotEqual(ExpectedVersion, mismatchItem.ObservedVersion);
			Assert.NotNull(GetDeploymentTaskOrNull(mismatchCatalog, mismatchToolId));
		}

		[Fact]
		public async Task MsiObservedVersionUsesResolvedProductIdentity()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string UserSid = "S-1-5-21-observed";
			const string ExpectedVersion = "2026.08-exact";
			ToolId toolId = new ToolId("observed-msi-persisted-identity");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000174"));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			WriteManifestMsi(new DirectoryInfo(stagingDirectory.FullName), "Toolbox.json", "nested/installer.msi", ManifestProductCode, upgradeCode: UpgradeCode, windowsMsiProductVersion: true);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Observed MSI persisted identity",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = UpgradeCode,
						currentMsiInstallContext = (int)MsiInstallContext.UserManaged,
						currentMsiUserSid = UserSid,
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
					},
				},
			}));

			MsiProductInstance? observedInstance = null;
			MsiProductResolver resolver = (_, _, _, _) => new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null));
			MsiProductVersionReader versionReader = instance =>
			{
				observedInstance = instance;
				return ExpectedVersion;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("Observation must not start an MSI process."),
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("Observation must not inspect the MSI package.");
				},
				_ => throw new InvalidOperationException("The explicit resolver must be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiProductResolver: resolver,
				msiProductVersionReader: versionReader);
			ApplyAndFlush(catalog, MakeTool(toolId, "Observed MSI persisted identity", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null), observedInstance);
			Assert.Equal(ExpectedVersion, item.ObservedVersion);
		}

		[Fact]
		public async Task UnrealGameSyncCurrentVersionIsNotObserved()
		{
			const string ExpectedVersion = "1.2.3-ugs";
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = "UgsObservedTool",
				},
			};
			CurrentToolDeploymentInfo current = MakeCurrent("ugs-deployment", config);
			DirectoryReference currentDirectory = Assert.IsType<DirectoryReference>(current.Dir);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "UgsObservedTool.exe"), String.Empty);
			ToolId toolId = new ToolId("ugs-observed-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			int readerCalls = 0;
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");

			await using ToolCatalog catalog = new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				isWindows: () => true,
				peFileVersionReader: _ =>
				{
					Interlocked.Increment(ref readerCalls);
					return ExpectedVersion;
				});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Observed Tool", current: current, source: source));

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(item => item.Id == toolId);
			Assert.Null(item.ObservedVersion);
			Assert.Equal(0, Volatile.Read(ref readerCalls));
		}

		static MarketplaceTool MakeTool(
			ToolId id,
			string name,
			CurrentToolDeploymentInfo? current = null,
			IReadOnlyList<ToolId>? deps = null,
			MarketplaceToolDeployment? latest = null,
			ToolSourceInfo? source = null,
			string? msiProductId = null)
		{
			return new MarketplaceTool(
				id,
				name,
				$"{name} desc",
				MsiProductId: msiProductId,
				LatestDeployment: latest,
				Source: source,
				CurrentDeployment: current,
				DependencyIds: deps);
		}

		// Like every production source, the extraction also reports each MSI's hash so the catalog can check it before msiexec runs.
		static MarketplaceToolDeployment MakeMarketplaceDeployment(string id = "000000000000000000000002", string version = "1.0", Action<DirectoryInfo>? extract = null)
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(id)), version)
			{
				ExtractAsync = (directory, _) =>
				{
					extract?.Invoke(directory);
					return Task.CompletedTask;
				},
				ExtractWithMsiHashesAsync = (directory, cancellationToken) =>
				{
					extract?.Invoke(directory);
					return MsiPackageHashes.ComputeAsync(directory, cancellationToken);
				},
			};

		static MarketplaceToolDeployment MakeWorkspaceMarketplaceDeployment(string deploymentId = "000000000000000000000003")
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(deploymentId)), "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
						{
						  "runCommand": {
						    "workspaceTool": true,
						    "name": "$(DisplayName)",
						    "fileName": "LauncherTool.exe",
						    "arguments": ["$(ProjectFile)"]
						  }
						}
						""");
					return Task.CompletedTask;
				},
			};

		static MarketplaceToolDeployment MakeWorkspaceMarketplaceDeploymentWithoutProfiles(string deploymentId)
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(deploymentId)), "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
						{
						  "runCommand": {
						    "workspaceTool": true,
						    "name": "$(DisplayName)",
						    "fileName": "LauncherTool.exe",
						    "arguments": ["$(ProjectFile)"],
						    "requiredProjectPaths": ["Missing/Required.txt"]
						  }
						}
						""");
					return Task.CompletedTask;
				},
			};

		sealed class BlockingMarketplace : IToolMarketplace
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<IReadOnlyList<MarketplaceTool>> _completion = new TaskCompletionSource<IReadOnlyList<MarketplaceTool>>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly Action _onStarted;
			readonly Action _onFinished;
			readonly bool _ignoreCancellation;
			readonly TaskCompletionSource _secondStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _callCount;

			public BlockingMarketplace(Action onStarted, Action onFinished, bool ignoreCancellation = false)
			{
				_onStarted = onStarted;
				_onFinished = onFinished;
				_ignoreCancellation = ignoreCancellation;
			}

			public Task Started => _started.Task;
			public Task SecondStarted => _secondStarted.Task;

#pragma warning disable CS0067 // Interface-required event; this fake is polled directly.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured => true;

			public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
			{
				int callCount = Interlocked.Increment(ref _callCount);
				_onStarted();
				_started.TrySetResult();
				if (callCount == 2)
				{
					_secondStarted.TrySetResult();
				}
			try
			{
					return _ignoreCancellation
						? await _completion.Task
						: await _completion.Task.WaitAsync(cancellationToken);
				}
				finally
				{
					_onFinished();
				}
			}

			public void Complete(params MarketplaceTool[] tools)
			{
				_completion.TrySetResult(tools);
			}
		}

		sealed class ImmediateMarketplace : IToolMarketplace
		{
			readonly IReadOnlyList<MarketplaceTool> _tools;

			public ImmediateMarketplace(params MarketplaceTool[] tools)
			{
				_tools = tools;
			}

#pragma warning disable CS0067 // Interface-required event; this fake is polled directly.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured => true;

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Task.FromResult(_tools);
		}

		sealed class SequenceProjectContextService : IProjectContextService
		{
			readonly Queue<ProjectContextSnapshot> _snapshots;
			readonly TaskCompletionSource _firstRefresh = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ProjectContextSnapshot _current = ProjectContextSnapshot.Empty;
			int _refreshCount;

			public int RefreshCount => Volatile.Read(ref _refreshCount);
			public Task FirstRefresh => _firstRefresh.Task;

			public SequenceProjectContextService(params ProjectContextSnapshot[] snapshots)
			{
				_snapshots = new Queue<ProjectContextSnapshot>(snapshots);
				_current = snapshots.FirstOrDefault() ?? ProjectContextSnapshot.Empty;
			}

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(_current);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _refreshCount);
				_firstRefresh.TrySetResult();
				if (_snapshots.Count > 0)
				{
					_current = _snapshots.Dequeue();
				}
				return Task.FromResult(_current);
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;
		}

		sealed class CancellingProjectContextService : IProjectContextService
		{
			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
				=> Task.FromException<ProjectContextSnapshot>(new OperationCanceledException(cancellationToken));

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;
		}

		sealed class FaultingProjectContextService : IProjectContextService
		{
			readonly ProjectContextSnapshot _snapshot;
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public FaultingProjectContextService(ProjectContextSnapshot snapshot)
			{
				_snapshot = snapshot;
			}

			public Task Started => _started.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(_snapshot);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				await _release.Task.WaitAsync(cancellationToken);
				throw new InvalidOperationException("Perforce refresh failed.");
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void Complete()
			{
				_release.TrySetResult();
			}
		}

		sealed class FaultingStopProjectContextService : IProjectContextService
		{
			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.FromException(new InvalidOperationException("Project context stop failed."));
		}

		sealed class FaultingStopBlockingProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public Task Started => _started.Task;
			public Task CancellationObserved => _cancellationObserved.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				try
				{
					await _release.Task.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					_cancellationObserved.TrySetResult();
					await _release.Task;
					throw;
				}
				return ProjectContextSnapshot.Empty;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.FromException(new InvalidOperationException("Project context stop failed."));

			public void Release()
				=> _release.TrySetResult();
		}

		sealed class BlockingProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public Task Started => _started.Task;
			public Task CancellationObserved => _cancellationObserved.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				try
				{
					await _release.Task.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					_cancellationObserved.TrySetResult();
					throw;
				}
				return ProjectContextSnapshot.Empty;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void Complete()
			{
				_release.TrySetResult();
			}
		}

		sealed class BlockingStartupProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _completeCancellation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _refreshCount;

			public Task Started => _started.Task;
			public Task CancellationObserved => _cancellationObserved.Task;
			public int RefreshCount => Volatile.Read(ref _refreshCount);

			public async Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				try
				{
					await _release.Task.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					_cancellationObserved.TrySetResult();
					await _completeCancellation.Task;
					throw;
				}
				return ProjectContextSnapshot.Empty;
			}

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _refreshCount);
				return Task.FromResult(ProjectContextSnapshot.Empty);
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void CompleteCancellation()
			{
				_completeCancellation.TrySetResult();
			}

			public void Release()
			{
				_release.TrySetResult();
				_completeCancellation.TrySetResult();
			}
		}

		sealed class BlockingProjectContextProvider : IProjectContextProvider
		{
			readonly TaskCompletionSource<ProjectContextDiscoveryResult> _release = new TaskCompletionSource<ProjectContextDiscoveryResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _discoveryCount;

			public string ProviderId => "blocking";
			public int DiscoveryCount => Volatile.Read(ref _discoveryCount);
			public Task Started => _started.Task;

			public async Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref _discoveryCount);
				_started.TrySetResult();
				return await _release.Task.WaitAsync(cancellationToken);
			}

			public void Complete()
			{
				_release.TrySetResult(new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), true));
			}
		}

		sealed class CachedBlockingProjectContextService : IProjectContextService
		{
			readonly ProjectContextSnapshot _cachedSnapshot;
			readonly ProjectContextSnapshot _refreshedSnapshot;
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public CachedBlockingProjectContextService(ProjectContextSnapshot cachedSnapshot, ProjectContextSnapshot refreshedSnapshot)
			{
				_cachedSnapshot = cachedSnapshot;
				_refreshedSnapshot = refreshedSnapshot;
			}

			public Task Started => _started.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(_cachedSnapshot);

			public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				_started.TrySetResult();
				await _release.Task.WaitAsync(cancellationToken);
				return _refreshedSnapshot;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
				=> Task.CompletedTask;

			public void Complete()
			{
				_release.TrySetResult();
			}
		}

		sealed class BlockingStopProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource _stopStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _refreshCount;

			public Task StopStarted => _stopStarted.Task;
			public int RefreshCount => Volatile.Read(ref _refreshCount);

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref _refreshCount);
				return Task.FromResult(ProjectContextSnapshot.Empty);
			}

			public async Task StopAsync(CancellationToken cancellationToken = default)
			{
				_stopStarted.TrySetResult();
				await _release.Task.WaitAsync(cancellationToken);
			}

			public void Release()
			{
				_release.TrySetResult();
			}
		}

		sealed class ReorderingProjectContextService : IProjectContextService
		{
			readonly TaskCompletionSource<ProjectContextSnapshot> _first = new TaskCompletionSource<ProjectContextSnapshot>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<ProjectContextSnapshot> _second = new TaskCompletionSource<ProjectContextSnapshot>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _firstStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _secondStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _refreshCount;

			public Task FirstStarted => _firstStarted.Task;
			public Task SecondStarted => _secondStarted.Task;

			public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
				=> Task.FromResult(ProjectContextSnapshot.Empty);

			public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
			{
				if (Interlocked.Increment(ref _refreshCount) == 1)
				{
					_firstStarted.TrySetResult();
					return _first.Task;
				}

				_secondStarted.TrySetResult();
				return _second.Task;
			}

			public Task StopAsync(CancellationToken cancellationToken = default)
			{
				Release();
				return Task.CompletedTask;
			}

			public void CompleteFirst(ProjectContextSnapshot snapshot)
			{
				_first.TrySetResult(snapshot);
			}

			public void CompleteSecond(ProjectContextSnapshot snapshot)
			{
				_second.TrySetResult(snapshot);
			}

			public void Release()
			{
				_first.TrySetResult(ProjectContextSnapshot.Empty);
				_second.TrySetResult(ProjectContextSnapshot.Empty);
			}
		}

		sealed class TrackingToolLaunchSettingsService : IToolLaunchSettingsService
		{
			readonly IToolLaunchSettingsService _inner;

			public TrackingToolLaunchSettingsService(IToolLaunchSettingsService? inner = null)
			{
				_inner = inner ?? NullToolLaunchSettingsService.Instance;
			}

			public int GetAdditionalArgumentsCount { get; private set; }
			public ToolLaunchProfileSelection? GetSelectedProfile(ToolId toolId) => _inner.GetSelectedProfile(toolId);
			public void SetSelectedProfile(ToolId toolId, ToolLaunchProfileSelection selection) => _inner.SetSelectedProfile(toolId, selection);

			public IReadOnlyList<string> GetAdditionalArguments(ToolId toolId)
			{
				GetAdditionalArgumentsCount++;
				return Array.Empty<string>();
			}

			public void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments)
			{
			}
		}

		[Fact]
		public async Task InitialRefreshPollsMarketplacesInParallelThenAppliesOnce()
		{
			int activePollCount = 0;
			BlockingMarketplace firstMarketplace = new BlockingMarketplace(
				() => Interlocked.Increment(ref activePollCount),
				() => Interlocked.Decrement(ref activePollCount));
			BlockingMarketplace secondMarketplace = new BlockingMarketplace(
				() => Interlocked.Increment(ref activePollCount),
				() => Interlocked.Decrement(ref activePollCount));

			ToolId firstId = new ToolId("parallel-first");
			ToolId secondId = new ToolId("parallel-second");
			ToolCatalog catalog = CreateCatalog(firstMarketplace, secondMarketplace);
			TaskCompletionSource catalogUpdated = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			catalog.OnItemsChanged += () =>
			{
				IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
				if (items.Any(item => item.Id == firstId) && items.Any(item => item.Id == secondId))
				{
					catalogUpdated.TrySetResult();
				}
			};

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(30));
				await firstMarketplace.Started.WaitAsync(timeoutSource.Token);
				await secondMarketplace.Started.WaitAsync(timeoutSource.Token);
				Assert.Equal(2, Volatile.Read(ref activePollCount));

				firstMarketplace.Complete(MakeTool(firstId, "Parallel First"));
				secondMarketplace.Complete(MakeTool(secondId, "Parallel Second"));

				await catalogUpdated.Task.WaitAsync(timeoutSource.Token);

				IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
				Assert.Contains(items, item => item.Id == firstId);
				Assert.Contains(items, item => item.Id == secondId);
			}
			finally
			{
				firstMarketplace.Complete();
				secondMarketplace.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CachedWorkspaceProfilesAreAvailableBeforeMarketplaceRefreshCompletes()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000030"));
			DirectoryReference toolDir = WriteInstalledState(toolId, deploymentId);
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), """
				{
				  "runCommand": {
					"workspaceTool": true,
					"name": "$(DisplayName)",
					"fileName": "LauncherTool.exe",
					"arguments": ["$(ProjectFile)"]
				  }
				}
				""");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);

			try
			{
				catalog.Start();
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.False(catalog.InitialRefreshCompletedTask.IsCompleted);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(cachedContext.Id, profile.Id.ProjectContextId);
				Assert.Equal("Cached Profile", profile.Name);
			}
			finally
			{
				marketplace.Complete();
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupProjectContextRefreshShowsLoadingUntilProfilesAreAvailable()
		{
			ToolId toolId = new ToolId("workspace-tool");
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.True(profileLoading.IsLoadingWorkspaceProfiles);
				contextService.Complete();
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task WorkspaceProfileLoadingNotificationFailureDoesNotFaultRefresh()
		{
			ToolId toolId = new ToolId("workspace-tool");
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			int throwingNotificationCount = 0;
			int successfulNotificationCount = 0;
			profileLoading.OnWorkspaceProfileLoadingChanged += () =>
			{
				Interlocked.Increment(ref throwingNotificationCount);
				throw new InvalidOperationException("Profile loading notification failed.");
			};
			profileLoading.OnWorkspaceProfileLoadingChanged += () => Interlocked.Increment(ref successfulNotificationCount);
			MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.Equal(2, throwingNotificationCount);
				Assert.Equal(2, successfulNotificationCount);
				Assert.False(profileLoading.IsLoadingWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CancelledFirstRefreshCompletesInitialRefreshGate()
		{
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalog(marketplace);

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(30));
				await marketplace.Started.WaitAsync(timeoutSource.Token);

				catalog.RequestUpdate();
				await marketplace.SecondStarted.WaitAsync(timeoutSource.Token);

				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);
				Assert.Equal(ToolboxTelemetryStartupCatalogState.Skipped, summary.StartupCatalogState);

				marketplace.Complete(MakeTool(new ToolId("fresh-tool"), "Fresh Tool"));
			}
			finally
			{
				marketplace.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task InitialRefreshCompletesBeforeOptionalProjectContextRefresh()
		{
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(new ToolId("workspace-tool"), "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(30));
				await contextService.Started.WaitAsync(timeoutSource.Token);

				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);
				Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
				Assert.Equal(1, summary.ToolCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogRefreshesProjectContextsOnceAndGeneratesOnlyRunnableProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(context.Id, profile.Id.ProjectContextId);
				Assert.Equal("Sample A", profile.Name);
				Assert.True(item.CanRun);
				Assert.Equal(1, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task FreshLocallyValidCachedProfilesStartBackgroundPerforceWarmup()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				TaskCompletionSource profilesReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				Action onItemChanged = () =>
				{
					if (item.GetProfiles().Count > 0)
					{
						profilesReady.TrySetResult();
					}
				};
				item.OnItemChanged += onItemChanged;
				try
				{
					onItemChanged();
					await profilesReady.Task.WaitAsync(TimeSpan.FromSeconds(30));
				}
				finally
				{
					item.OnItemChanged -= onItemChanged;
				}

				Assert.Equal(context.Id, Assert.Single(item.GetProfiles()).Id.ProjectContextId);
				Assert.Equal(1, contextService.RefreshCount);

				MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				await (Task)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;

				Assert.Equal(1, contextService.RefreshCount);
				Assert.Equal(context.Id, Assert.Single(item.GetProfiles()).Id.ProjectContextId);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MarketplacePublicationReplaysCachedProfilesWithoutStartingProjectContextPreparation()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeStaleSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(30));
				marketplace.Complete(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				catalog.UpdateMainThread();
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(cachedContext.Id, profile.Id.ProjectContextId);
				Assert.Equal("Cached Profile", profile.Name);
				Assert.Null(preparationTaskField.GetValue(catalog));
			}
			finally
			{
				marketplace.Complete();
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MarketplacePublicationReplaysCachedProfilesForMixedWorkspaceTool()
		{
			ToolId toolId = new ToolId("mixed-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeStaleSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(30));
				marketplace.Complete(MakeTool(toolId, "Mixed Tool", current: MakeMixedWorkspaceCurrent()));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				catalog.UpdateMainThread();
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Collection(
					item.GetProfiles(),
					profile => Assert.Equal("Default", profile.Name),
					profile => Assert.Equal(cachedContext.Id, profile.Id.ProjectContextId),
					profile => Assert.Equal("Safe Mode", profile.Name));
				Assert.Null(preparationTaskField.GetValue(catalog));
			}
			finally
			{
				marketplace.Complete();
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task FreshAuthoritativeEmptyCacheStillWarmsPerforceCache()
		{
			ToolId toolId = new ToolId("workspace-tool");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot());
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				await (Task)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingCachedProjectFileTriggersPerforceDiscoveryAndHidesProfile()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			File.Delete(context.ProjectFile);
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingCachedContextWorkingDirectoryTriggersPerforceDiscoveryAndHidesProfile()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" },
					WorkingDirectory = "$(BranchDir)/Missing"
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingReferencedCachedContextPropertyTriggersPerforceDiscoveryAndHidesProfile()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			Dictionary<string, string> properties = new Dictionary<string, string>(context.Properties, StringComparer.OrdinalIgnoreCase);
			Assert.True(properties.Remove("BranchDir"));
			context = context with { Properties = properties };
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" },
					WorkingDirectory = "$(BranchDir)"
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(null)]
		[InlineData("$(StillMissing)")]
		public async Task UnresolvedReferencedCachedProviderPropertyTriggersPerforceDiscoveryAndHidesProfile(string? propertyValue)
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			if (propertyValue != null)
			{
				Dictionary<string, string> properties = new Dictionary<string, string>(context.Properties, StringComparer.OrdinalIgnoreCase)
				{
					["SourceControlLine"] = propertyValue
				};
				context = context with { Properties = properties };
			}
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName) - $(SourceControlLine)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MissingRequiredProjectPathIsHandledLocallyAfterPerforceWarmup()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" },
					RequiredProjectPaths = new List<string> { "Config/ToolMarker.json" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(null, false)]
		[InlineData("$(Executable)", false)]
		[InlineData("LauncherTool.exe", true)]
		public async Task InvalidWorkspaceToolTemplateDoesNotRequestProjectContextRefresh(string? fileName, bool includeNullArgument)
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = fileName!,
					Arguments = includeNullArgument ? new List<string> { null! } : new List<string> { "$(ProjectFile)" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config)));

				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				Assert.Equal(0, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task DriveRelativeCachedExecutableIsNotPublishedDuringPerforceWarmup()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Drive-relative executable syntax is Windows-specific.");
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "C:missing.exe",
					Arguments = new List<string> { "$(ProjectFile)" }
				}
			};
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeCurrent(config: config))));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(1, contextService.RefreshCount);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Empty(item.GetProfiles());
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		sealed class CountingWorkspaceProfileGenerator : IWorkspaceProfileGenerator
		{
			public int GenerateCount { get; private set; }

			public IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(ToolCommand template, IReadOnlyList<ProjectContext> contexts)
			{
				GenerateCount++;
				return new WorkspaceProfileGenerator().GenerateProfiles(template, contexts);
			}
		}

		[Fact]
		public async Task WorkspaceProfilesAreGeneratedBeforeMainThreadAccess()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			CountingWorkspaceProfileGenerator profileGenerator = new CountingWorkspaceProfileGenerator();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				NullToolLaunchSettingsService.Instance,
				profileGenerator,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.True(profileGenerator.GenerateCount > 0);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				Assert.Single(item.GetProfiles());
				Assert.True(profileGenerator.GenerateCount > 0);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task ProjectContextRefreshPropagatesCancellation()
		{
			await using ToolCatalog catalog = CreateCatalogWithContexts(new CancellingProjectContextService());
			MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			await Assert.ThrowsAsync<OperationCanceledException>(async () =>
			{
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await refreshTask;
			});
		}

		[Fact]
		public async Task MarketplaceRefreshSummarySurvivesProjectContextCancellation()
		{
			// Marketplace state is durable catalog data. Optional project discovery must not discard its refresh summary.
			ToolId toolId = new ToolId("workspace-tool");
			await using ToolCatalog catalog = CreateCatalogWithContexts(
				new CancellingProjectContextService(),
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<(ToolCatalogRefreshSummary Summary, ToolCatalogRefreshResult Result)> pollTask = (Task<(ToolCatalogRefreshSummary, ToolCatalogRefreshResult)>)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
			ToolCatalogRefreshSummary summary = (await pollTask).Summary;
			Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
			Assert.Equal(1, summary.ToolCount);

			await using ToolCatalog reloadedCatalog = CreateCatalog();
			Assert.Equal(toolId, Assert.Single(((IToolCatalog)reloadedCatalog).Items).Id);
		}

		[Fact]
		public async Task WorkspaceToolWithoutApplicableProfilesOffersInstalledFolderFallback()
		{
			ToolId toolId = new ToolId("workspace-tool");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot());
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == toolId);
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);

				Assert.False(viewModel.ShowRun);
				Assert.False(viewModel.HasProfiles);
				Assert.True(viewModel.ShowOpenFolder);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupPreparesProjectContextsWithoutInstalledWorkspaceTool()
		{
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(MakeProjectContext("provider", "workspace-a", "Sample A")));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(new ToolId("regular-tool"), "Regular Tool", current: MakeCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;

			try
			{
				catalog.Start();
				await contextService.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(1, contextService.RefreshCount);
				Assert.False(profileLoading.IsLoadingWorkspaceProfiles);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task InstallingWorkspaceToolReusesFreshCachedProjectContexts()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", latest: MakeWorkspaceMarketplaceDeployment())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.Equal(1, contextService.RefreshCount);

				IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == toolId);
				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				TaskCompletionSource installed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				item.OnItemChanged += () =>
				{
					if (item.Current != null && item.Pending == null && profileItem.GetProfiles().Count == 1)
					{
						installed.TrySetResult();
					}
				};
				item.Install();
				await installed.Task.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.Equal(1, contextService.RefreshCount);
				Assert.Equal(context.Id, Assert.Single(profileItem.GetProfiles()).Id.ProjectContextId);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task WorkspaceProfilesRegenerateAfterToolDeploymentChanges()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			// This test invokes deployments directly, so automatic marketplace updates would duplicate the second deployment.
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment firstDeployment = MakeWorkspaceMarketplaceDeployment("000000000000000000000003");
			MarketplaceToolDeployment secondDeployment = MakeWorkspaceMarketplaceDeployment("000000000000000000000004");
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: firstDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

				Task firstUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					firstDeployment,
					new ToolDeploymentInfo(firstDeployment.Id, firstDeployment.Version),
					null!,
					false,
					null!,
					false,
					false,
					CancellationToken.None
				})!;
				await firstUpdate.WaitAsync(TimeSpan.FromSeconds(30));
				Task? firstPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (firstPreparation != null)
				{
					await firstPreparation.WaitAsync(TimeSpan.FromSeconds(30));
				}
				catalog.UpdateMainThread();

				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				Assert.Equal(firstDeployment.Id, Assert.Single(profileItem.GetProfiles()).Id.DeploymentId);

				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: secondDeployment));
				Task secondUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					secondDeployment,
					new ToolDeploymentInfo(secondDeployment.Id, secondDeployment.Version),
					null!,
					false,
					null!,
					false,
					false,
					CancellationToken.None
				})!;
				await secondUpdate.WaitAsync(TimeSpan.FromSeconds(30));
				Task? secondPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (secondPreparation != null)
				{
					await secondPreparation.WaitAsync(TimeSpan.FromSeconds(30));
				}
				catalog.UpdateMainThread();

				Assert.Equal(secondDeployment.Id, Assert.Single(profileItem.GetProfiles()).Id.DeploymentId);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task WorkspaceProfilesRegenerateWhenPreviousDeploymentProducedNoProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment firstDeployment = MakeWorkspaceMarketplaceDeploymentWithoutProfiles("000000000000000000000003");
			MarketplaceToolDeployment secondDeployment = MakeWorkspaceMarketplaceDeployment("000000000000000000000004");
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: firstDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

				Task firstUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					firstDeployment,
					new ToolDeploymentInfo(firstDeployment.Id, firstDeployment.Version),
					null!,
					false,
					null!,
					false,
					false,
					CancellationToken.None
				})!;
				await firstUpdate.WaitAsync(TimeSpan.FromSeconds(30));
				Task? firstPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (firstPreparation != null)
				{
					await firstPreparation.WaitAsync(TimeSpan.FromSeconds(30));
				}
				catalog.UpdateMainThread();

				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				Assert.Empty(profileItem.GetProfiles());

				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: secondDeployment));
				Task secondUpdate = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					secondDeployment,
					new ToolDeploymentInfo(secondDeployment.Id, secondDeployment.Version),
					null!,
					false,
					null!,
					false,
					false,
					CancellationToken.None
				})!;
				await secondUpdate.WaitAsync(TimeSpan.FromSeconds(30));
				Task? secondPreparation = preparationTaskField.GetValue(catalog) as Task;
				if (secondPreparation != null)
				{
					await secondPreparation.WaitAsync(TimeSpan.FromSeconds(30));
				}
				catalog.UpdateMainThread();

				Assert.Equal(secondDeployment.Id, Assert.Single(profileItem.GetProfiles()).Id.DeploymentId);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task SuccessfulWorkspaceInstallRemainsCompletedWhenContextRefreshIsCancelled()
		{
			// Project discovery is follow-up work. Its cancellation must not undo or misreport a completed installation.
			ToolId toolId = new ToolId("workspace-tool");
			MarketplaceToolDeployment deployment = MakeWorkspaceMarketplaceDeployment();
			await using ToolCatalog catalog = CreateCatalogWithContexts(new CancellingProjectContextService());
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task updateTask = (Task)updateMethod.Invoke(catalog, new object[]
			{
				item,
				deployment,
				new ToolDeploymentInfo(deployment.Id, deployment.Version),
				null!,
				false,
				null!,
				false,
				false,
				CancellationToken.None
			})!;
			await updateTask;

			Assert.NotNull(item.Current);
			Assert.Null(item.Pending);
			await using ToolCatalog reloadedCatalog = CreateCatalog();
			Assert.NotNull(Assert.Single(((IToolCatalog)reloadedCatalog).Items).Current);
		}

		[Fact]
		public async Task WorkspaceToolInstallDoesNotWaitForProjectContextPreparation()
		{
			ToolId toolId = new ToolId("workspace-tool");
			MarketplaceToolDeployment deployment = MakeWorkspaceMarketplaceDeployment();
			BlockingStartupProjectContextService contextService = new BlockingStartupProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				Task updateTask = (Task)updateMethod.Invoke(catalog, new object[]
				{
					item,
					deployment,
					new ToolDeploymentInfo(deployment.Id, deployment.Version),
					null!,
					false,
					null!,
					false,
					false,
					CancellationToken.None
				})!;

				await updateTask.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.NotNull(item.Current);
				Assert.Null(item.Pending);
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task RefreshEnabledPreparationRequestIsNotDroppedWhileCacheOnlyPreparationRuns()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			BlockingWorkspaceProfileGenerator profileGenerator = new BlockingWorkspaceProfileGenerator();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				NullToolLaunchSettingsService.Instance,
				profileGenerator);
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
			MethodInfo startPreparationMethod = typeof(ToolCatalog).GetMethod("StartProjectContextPreparation", BindingFlags.Instance | BindingFlags.NonPublic)!;
			FieldInfo preparationTaskField = typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!;

			try
			{
				startPreparationMethod.Invoke(catalog, new object[] { false });
				await profileGenerator.Started.WaitAsync(TimeSpan.FromSeconds(30));
				startPreparationMethod.Invoke(catalog, new object[] { true });
				Task preparationTask = Assert.IsAssignableFrom<Task>(preparationTaskField.GetValue(catalog));

				profileGenerator.Release();
				await preparationTask.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(4, profileGenerator.GenerateCount);
			}
			finally
			{
				profileGenerator.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task SavedWorkspaceSelectionNeverFallsBackToAnotherRemainingWorkspace()
		{
			ToolId toolId = new ToolId("selected-workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Workspace A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Workspace B");
			SequenceProjectContextService contexts = new SequenceProjectContextService(
				MakeSnapshot(firstContext, secondContext), MakeSnapshot(secondContext), MakeSnapshot(firstContext, secondContext));
			FileReference settingsFile = FileReference.Combine(_tempRoot, "SelectedProfiles.json");
			TrackingToolLaunchSettingsService settings = new TrackingToolLaunchSettingsService(new ToolLaunchSettingsService(settingsFile));
			await using ToolCatalog catalog = CreateCatalogWithContexts(contexts, settings,
				new ImmediateMarketplace(MakeTool(toolId, "Selected Workspace Tool", current: MakeWorkspaceCurrent())));
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await WaitForProfilesAsync(catalog, item, 2);
			ToolLaunchProfile firstProfile = item.GetProfiles().Single(profile => profile.Id.ProjectContextId == firstContext.Id);
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
			item.SelectProfile(firstProfile.Id);
			Assert.True(item.CanRun);
			Assert.True(viewModel.ShowRun);
			Assert.Equal(firstProfile.Id, item.SelectedProfile?.Id);
			Assert.Equal(0, settings.GetAdditionalArgumentsCount);

			MethodInfo refresh = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			await ((Task)refresh.Invoke(catalog, new object[] { CancellationToken.None })!).WaitAsync(TimeSpan.FromSeconds(30));
			await WaitForProfilesAsync(catalog, item, 1);
			Assert.True(item.HasSavedProfileSelection);
			Assert.Null(item.SelectedProfile);
			Assert.False(item.CanRun);
			Assert.False(viewModel.ShowRun);
			Assert.True(viewModel.ShowPlay);
			Assert.False(Assert.Single(viewModel.Profiles).IsSelected);
			item.Run();
			Assert.Equal(0, settings.GetAdditionalArgumentsCount);
			Assert.Equal(firstContext.Id, new ToolLaunchSettingsService(settingsFile).GetSelectedProfile(toolId)?.ProjectContextId);

			await ((Task)refresh.Invoke(catalog, new object[] { CancellationToken.None })!).WaitAsync(TimeSpan.FromSeconds(30));
			await WaitForProfilesAsync(catalog, item, 2);
			Assert.Equal(firstContext.Id, item.SelectedProfile?.Id.ProjectContextId);
			Assert.True(viewModel.ShowRun);
			Assert.Equal(firstProfile.Name, Assert.Single(viewModel.Profiles, profile => profile.IsSelected).Name);
		}

		[Fact]
		public async Task SavedToolProfileIsResolvedWithoutLaunchingAndRejectsStaleMenuChoices()
		{
			ToolId toolId = new ToolId("selected-command-tool");
			FileReference settingsFile = FileReference.Combine(_tempRoot, "SelectedProfiles.json");
			TrackingToolLaunchSettingsService settings = new TrackingToolLaunchSettingsService(new ToolLaunchSettingsService(settingsFile));
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "First", FileName = "First.exe" },
						new ToolCommand { Name = "Second", FileName = "Second.exe" }
					}
				}
			};
			await using ToolCatalog catalog = CreateCatalogWithContexts(new SequenceProjectContextService(ProjectContextSnapshot.Empty), settings);
			ApplyAndFlush(catalog, MakeTool(toolId, "Selected Command Tool", current: MakeCurrent(config: config)));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			ToolLaunchProfile secondProfile = item.GetProfiles()[1];
			item.SelectProfile(secondProfile.Id);
			Assert.True(item.CanRun);
			Assert.Equal(secondProfile.Id, item.SelectedProfile?.Id);
			ToolLaunchProfileSelection saved = Assert.IsType<ToolLaunchProfileSelection>(new ToolLaunchSettingsService(settingsFile).GetSelectedProfile(toolId));
			Assert.Equal(secondProfile.Id, saved.Resolve(item.GetProfiles())?.Id);
			Assert.Throws<InvalidOperationException>(() => item.SelectProfile(secondProfile.Id with
			{
				DeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000099"))
			}));
			Assert.Equal(saved, settings.GetSelectedProfile(toolId));
			Assert.Equal(0, settings.GetAdditionalArgumentsCount);
		}

		[Fact]
		public async Task MultipleWorkspaceProfilesRequireExplicitSelection()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(firstContext, secondContext));
			TrackingToolLaunchSettingsService launchSettingsService = new TrackingToolLaunchSettingsService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				launchSettingsService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 2);
				Assert.Equal(2, item.GetProfiles().Count);
				Assert.False(item.CanRun);
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
				Assert.True(viewModel.ShowAdditionalArguments);

				item.Run();

				Assert.Equal(0, launchSettingsService.GetAdditionalArgumentsCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task MultipleToolDefinedProfilesRequireExplicitSelection()
		{
			await using ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("profile-tool");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "First", FileName = "First.exe" },
						new ToolCommand { Name = "Second", FileName = "Second.exe" }
					}
				}
			};

			ApplyAndFlush(catalog, MakeTool(toolId, "Profile Tool", current: MakeCurrent(config: config)));

			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single());
			Assert.Equal(2, item.GetProfiles().Count);
			Assert.False(item.CanRun);
		}

		// The workspace template expands where it is declared, and plain launches keep their manifest position as identity
		[Fact]
		public async Task PlainProfilesKeepTheirPlaceAroundGeneratedWorkspaceProfiles()
		{
			ToolId toolId = new ToolId("mixed-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			await using ToolCatalog catalog = CreateCatalogWithContexts(
				new SequenceProjectContextService(MakeSnapshot(firstContext, secondContext)),
				new ImmediateMarketplace(MakeTool(toolId, "Mixed Tool", current: MakeMixedWorkspaceCurrent())));
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));

			await WaitForProfilesAsync(catalog, item, 4);

			IReadOnlyList<ToolLaunchProfile> profiles = item.GetProfiles();
			Assert.Equal("Default", profiles[0].Name);
			Assert.Equal(0, profiles[0].Id.ToolDefinedIndex);
			Assert.Null(profiles[0].Id.ProjectContextId);
			Assert.Equal(
				new[] { firstContext.Id, secondContext.Id }.OrderBy(id => id.WorkspaceId.WorkspaceKey),
				new[] { profiles[1].Id.ProjectContextId!, profiles[2].Id.ProjectContextId! }.OrderBy(id => id.WorkspaceId.WorkspaceKey));
			Assert.All(profiles.Skip(1).Take(2), profile => Assert.Null(profile.Id.ToolDefinedIndex));
			Assert.Equal(new[] { firstContext.ProjectFile }, profiles.Single(profile => profile.Id.ProjectContextId == firstContext.Id).Command.Arguments);
			Assert.Equal("Safe Mode", profiles[3].Name);
			Assert.Equal(2, profiles[3].Id.ToolDefinedIndex);
			Assert.Equal(new[] { "-safe" }, profiles[3].Command.Arguments);
			Assert.False(item.CanRun);
		}

		// Users without a detected workspace, such as QA who only download builds, still need a way to start the tool
		[Fact]
		public async Task PlainProfileStaysLaunchableWithoutAnyWorkspace()
		{
			ToolId toolId = new ToolId("mixed-tool");
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "Default", FileName = "Plain.exe" },
						new ToolCommand { WorkspaceTool = true, Name = "$(DisplayName)", FileName = "LauncherTool.exe", Arguments = new List<string> { "$(ProjectFile)" } }
					}
				}
			};
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contexts = new SequenceProjectContextService(MakeSnapshot(context), ProjectContextSnapshot.Empty);
			await using ToolCatalog catalog = CreateCatalogWithContexts(contexts,
				new ImmediateMarketplace(MakeTool(toolId, "Mixed Tool", current: MakeCurrent(config: config))));
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
			await contexts.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
			// Generation must first publish the workspace launch, so the drop back to one entry proves the empty snapshot was applied
			await WaitForProfilesAsync(catalog, item, 2);

			MethodInfo refresh = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			await ((Task)refresh.Invoke(catalog, new object[] { CancellationToken.None })!).WaitAsync(TimeSpan.FromSeconds(30));
			await WaitForProfilesAsync(catalog, item, 1);

			ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
			Assert.Equal("Default", profile.Name);
			Assert.Equal(0, profile.Id.ToolDefinedIndex);
			Assert.True(item.CanRun);
			using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
			Assert.True(viewModel.ShowRun);
		}

		[Fact]
		public async Task SavedPlainProfileSelectionSurvivesWorkspaceProfileChanges()
		{
			ToolId toolId = new ToolId("mixed-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contexts = new SequenceProjectContextService(MakeSnapshot(firstContext), MakeSnapshot(firstContext, secondContext));
			FileReference settingsFile = FileReference.Combine(_tempRoot, "SelectedProfiles.json");
			await using ToolCatalog catalog = CreateCatalogWithContexts(contexts, new ToolLaunchSettingsService(settingsFile),
				new ImmediateMarketplace(MakeTool(toolId, "Mixed Tool", current: MakeMixedWorkspaceCurrent())));
			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
			await contexts.FirstRefresh.WaitAsync(TimeSpan.FromSeconds(30));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
			await WaitForProfilesAsync(catalog, item, 3);
			ToolLaunchProfile safeMode = item.GetProfiles().Single(profile => profile.Name == "Safe Mode");
			item.SelectProfile(safeMode.Id);
			Assert.True(item.CanRun);

			MethodInfo refresh = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			await ((Task)refresh.Invoke(catalog, new object[] { CancellationToken.None })!).WaitAsync(TimeSpan.FromSeconds(30));
			await WaitForProfilesAsync(catalog, item, 4);

			Assert.Equal(safeMode.Id, item.SelectedProfile?.Id);
			Assert.True(item.CanRun);
			Assert.Equal(safeMode.Id, new ToolLaunchSettingsService(settingsFile).GetSelectedProfile(toolId)?.Resolve(item.GetProfiles())?.Id);
		}

		// Startup shows cached workspace launches before the marketplace refresh finishes, including for a mixed manifest read from disk
		[Fact]
		public async Task CachedWorkspaceProfilesAppearAlongsidePlainProfilesBeforeMarketplaceRefreshCompletes()
		{
			ToolId toolId = new ToolId("mixed-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000030"));
			DirectoryReference toolDir = WriteInstalledState(toolId, deploymentId);
			DirectoryReference.CreateDirectory(toolDir);
			FileReference.WriteAllText(FileReference.Combine(toolDir, "Toolbox.json"), MixedWorkspaceManifest);
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);

			try
			{
				catalog.Start();
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.False(catalog.InitialRefreshCompletedTask.IsCompleted);
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 2);
				Assert.Collection(
					item.GetProfiles(),
					profile => Assert.Equal("Default", profile.Name),
					profile => Assert.Equal(cachedContext.Id, profile.Id.ProjectContextId));
			}
			finally
			{
				marketplace.Complete();
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task InstallingMixedWorkspaceToolGeneratesWorkspaceProfilesFromFreshCachedContexts()
		{
			ToolId toolId = new ToolId("mixed-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			MarketplaceToolDeployment deployment = MakeMixedWorkspaceMarketplaceDeployment("000000000000000000000003");
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, new ImmediateMarketplace(MakeTool(toolId, "Mixed Tool", latest: deployment)));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.Equal(1, contextService.RefreshCount);

				IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == toolId);
				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				TaskCompletionSource installed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				item.OnItemChanged += () =>
				{
					if (item.Current != null && item.Pending == null && profileItem.GetProfiles().Count == 2)
					{
						installed.TrySetResult();
					}
				};
				item.Install();
				await installed.Task.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.Equal(1, contextService.RefreshCount);
				Assert.Collection(
					profileItem.GetProfiles(),
					profile => Assert.Equal("Default", profile.Name),
					profile => Assert.Equal(context.Id, profile.Id.ProjectContextId));
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		// Users who picked a workspace launch keep it when the tool's next version adds a plain launch
		[Fact]
		public async Task UpdatingWorkspaceToolToMixedManifestKeepsSavedWorkspaceChoice()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(firstContext, secondContext));
			FileReference settingsFile = FileReference.Combine(_tempRoot, "SelectedProfiles.json");
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, new ToolLaunchSettingsService(settingsFile));
			// This test invokes deployments directly, so automatic marketplace updates would duplicate them.
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment workspaceDeployment = MakeWorkspaceMarketplaceDeployment("000000000000000000000003");
			MarketplaceToolDeployment mixedDeployment = MakeMixedWorkspaceMarketplaceDeployment("000000000000000000000004");

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: workspaceDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				await RunMarketplaceUpdateAsync(catalog, item, workspaceDeployment);
				await WaitForProfilesAsync(catalog, profileItem, 2);
				ToolLaunchProfile chosen = profileItem.GetProfiles().Single(profile => profile.Id.ProjectContextId == secondContext.Id);
				profileItem.SelectProfile(chosen.Id);

				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", latest: mixedDeployment));
				await RunMarketplaceUpdateAsync(catalog, item, mixedDeployment);
				await WaitForProfilesAsync(catalog, profileItem, 3);

				Assert.All(profileItem.GetProfiles(), profile => Assert.Equal(mixedDeployment.Id, profile.Id.DeploymentId));
				Assert.Equal("Default", profileItem.GetProfiles()[0].Name);
				Assert.Equal(secondContext.Id, profileItem.SelectedProfile?.Id.ProjectContextId);
				Assert.Equal(mixedDeployment.Id, profileItem.SelectedProfile?.Id.DeploymentId);
				Assert.True(profileItem.CanRun);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		// Until workspace launches are generated for the installed version, the plain launch is the only entry and starts directly
		[Fact]
		public async Task MixedToolOffersItsPlainLaunchWhileWorkspaceLaunchesAreGenerated()
		{
			ToolId toolId = new ToolId("mixed-tool");
			ProjectContext context = MakeProjectContext("provider", "workspace-a", "Sample A");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeFreshSnapshot(context));
			BlockingWorkspaceProfileGenerator profileGenerator = new BlockingWorkspaceProfileGenerator();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, NullToolLaunchSettingsService.Instance, profileGenerator);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeMixedWorkspaceMarketplaceDeployment("000000000000000000000003");

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Mixed Tool", latest: deployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				IToolProfileCatalogItem profileItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(item);
				await RunMarketplaceUpdateAsync(catalog, item, deployment, waitForPreparation: false);
				await profileGenerator.Started.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				ToolLaunchProfile plain = Assert.Single(profileItem.GetProfiles());
				Assert.Equal("Default", plain.Name);
				Assert.True(profileItem.CanRun);

				profileGenerator.Release();
				await WaitForProfilesAsync(catalog, profileItem, 2);
				Assert.Equal(context.Id, profileItem.GetProfiles()[1].Id.ProjectContextId);
				Assert.False(profileItem.CanRun);
			}
			finally
			{
				profileGenerator.Release();
				await catalog.DisposeAsync();
			}
		}

		static async Task RunMarketplaceUpdateAsync(ToolCatalog catalog, IToolCatalogItem item, MarketplaceToolDeployment deployment, bool waitForPreparation = true)
		{
			MethodInfo updateMethod = typeof(ToolCatalog).GetMethod("UpdateMarketplaceDeploymentAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Task update = (Task)updateMethod.Invoke(catalog, new object[]
			{
				item,
				deployment,
				new ToolDeploymentInfo(deployment.Id, deployment.Version),
				null!,
				false,
				null!,
				false,
				false,
				CancellationToken.None
			})!;
			await update.WaitAsync(TimeSpan.FromSeconds(30));
			if (waitForPreparation && typeof(ToolCatalog).GetField("_projectContextPreparationTask", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(catalog) is Task preparation)
			{
				await preparation.WaitAsync(TimeSpan.FromSeconds(30));
			}
			catalog.UpdateMainThread();
		}

		static MarketplaceToolDeployment MakeMixedWorkspaceMarketplaceDeployment(string deploymentId)
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(deploymentId)), "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), MixedWorkspaceManifest);
					return Task.CompletedTask;
				},
			};

		const string MixedWorkspaceManifest = """
			{
			  "runCommand": [
			    {
			      "name": "Default",
			      "fileName": "Plain.exe"
			    },
			    {
			      "workspaceTool": true,
			      "name": "$(DisplayName)",
			      "fileName": "LauncherTool.exe",
			      "arguments": ["$(ProjectFile)"]
			    }
			  ]
			}
			""";

		[Fact]
		public async Task ContextRefreshReplacesProfilesAndRejectsStaleProfileIdentity()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contextService = new SequenceProjectContextService(MakeSnapshot(firstContext), MakeSnapshot(secondContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				ToolLaunchProfileId firstProfileId = Assert.Single(item.GetProfiles()).Id;
				TaskCompletionSource<ToolLaunchProfile> refreshedProfile = new TaskCompletionSource<ToolLaunchProfile>(TaskCreationOptions.RunContinuationsAsynchronously);
				item.OnItemChanged += () =>
				{
					ToolLaunchProfile? profile = item.GetProfiles().SingleOrDefault();
				if (profile?.Id.ProjectContextId == secondContext.Id)
				{
					refreshedProfile.TrySetResult(profile);
				}
			};

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				_ = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				ToolLaunchProfile secondProfile = await refreshedProfile.Task.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.Equal(secondContext.Id, secondProfile.Id.ProjectContextId);
				Assert.NotEqual(firstProfileId, secondProfile.Id);
				Assert.False(item.RunProfile(firstProfileId));
				Assert.Equal(2, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task ContextRefreshUpdatesProfileMenuWhenOnlyOneRemains()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext firstContext = MakeProjectContext("provider", "workspace-a", "Sample A");
			ProjectContext secondContext = MakeProjectContext("provider", "workspace-b", "Sample B");
			SequenceProjectContextService contextService = new SequenceProjectContextService(
				MakeSnapshot(firstContext, secondContext),
				MakeSnapshot(secondContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 2);
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
				Assert.True(viewModel.HasProfiles);
				Assert.Equal(2, viewModel.Profiles.Count);

				List<string?> changedProperties = new List<string?>();
				viewModel.PropertyChanged += (_, args) => changedProperties.Add(args.PropertyName);
				TaskCompletionSource refreshed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				item.OnItemChanged += () =>
				{
					if (item.GetProfiles().Count == 1)
					{
						refreshed.TrySetResult();
					}
				};

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				_ = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await refreshed.Task.WaitAsync(TimeSpan.FromSeconds(30));

				Assert.False(viewModel.HasProfiles);
				Assert.Empty(viewModel.Profiles);
				Assert.Contains(nameof(ToolsWindowItemViewModel.HasProfiles), changedProperties);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		CurrentToolDeploymentInfo MakeWorkspaceCurrent()
		{
			return MakeCurrent(config: new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" }
				}
			});
		}

		CurrentToolDeploymentInfo MakeMixedWorkspaceCurrent()
		{
			return MakeCurrent(config: new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					Children = new List<ToolCommand>
					{
						new ToolCommand { Name = "Default", FileName = "Plain.exe" },
						new ToolCommand { WorkspaceTool = true, Name = "$(DisplayName)", FileName = "LauncherTool.exe", Arguments = new List<string> { "$(ProjectFile)" } },
						new ToolCommand { Name = "Safe Mode", FileName = "Plain.exe", Arguments = new List<string> { "-safe" } }
					}
				}
			});
		}

		static ProjectContextSnapshot MakeSnapshot(params ProjectContext[] contexts)
		{
			return new ProjectContextSnapshot
			{
				Contexts = contexts
			};
		}

		static ProjectContextSnapshot MakeFreshSnapshot(params ProjectContext[] contexts)
		{
			return new ProjectContextSnapshot
			{
				Contexts = contexts,
				LastAuthoritativeRefreshTime = DateTimeOffset.UtcNow
			};
		}

		static ProjectContextSnapshot MakeStaleSnapshot(params ProjectContext[] contexts)
		{
			return new ProjectContextSnapshot
			{
				Contexts = contexts,
				LastAuthoritativeRefreshTime = DateTimeOffset.UtcNow - TimeSpan.FromDays(2.0)
			};
		}

		ProjectContext MakeProjectContext(string providerId, string workspaceKey, string displayName)
		{
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = providerId, WorkspaceKey = workspaceKey };
			string workspaceRoot = Path.Combine(_tempRoot.FullName, "ProjectContexts", providerId, workspaceKey);
			Directory.CreateDirectory(workspaceRoot);
			string projectFile = Path.Combine(workspaceRoot, $"{workspaceKey}.uproject");
			File.WriteAllText(projectFile, String.Empty);
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
			{
				["DisplayName"] = displayName,
				["ProjectFile"] = projectFile,
				["ProjectDir"] = workspaceRoot,
				["WorkspaceRoot"] = workspaceRoot,
				["BranchDir"] = workspaceRoot
			};
			return new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = Path.GetFileName(projectFile) },
				Workspace = new SourceWorkspace
				{
					Id = workspaceId,
					RootDirectory = workspaceRoot,
					DisplayName = displayName,
					Properties = properties
				},
				ProjectFile = projectFile,
				Availability = ProjectContextAvailability.Available,
				Properties = properties
			};
		}

		[Fact]
		public async Task ProfileLaunchIsRejectedWhileOperationIsPending()
		{
			ToolId toolId = new ToolId("pending-tool");
			TaskCompletionSource installExtractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseInstallExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000030")), "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					installExtractStarted.TrySetResult();
					await releaseInstallExtract.Task.WaitAsync(cancellationToken);
				},
			};
			ToolConfig config = new ToolConfig { RunCommand = new ToolCommand { FileName = "SampleTool.exe" } };
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Pending Tool", current: MakeCurrent(config: config), latest: deployment));

			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
			Assert.True(item.CanRun);

			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				await installExtractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				Assert.NotNull(item.Pending);
				Assert.False(item.RunProfile(profile.Id));
				Assert.False(item.RunProfileInTerminal(profile.Id, null).Accepted);
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
				Assert.False(viewModel.ShowRun);
			}
			finally
			{
				releaseInstallExtract.TrySetResult();
				await WaitForDeploymentTaskAsync(deploymentTask);
			}
		}

		[Fact]
		public async Task InstallUsesOneMarketplaceStateSnapshotAcrossAwait()
		{
			ToolId toolId = new ToolId("install-state-snapshot-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("00000000000000000000012e"));
			ToolConfig currentConfig = new ToolConfig
			{
				UninstallCommand = new ToolCommand { FileName = "uninstall.exe" },
			};
			CurrentToolDeploymentInfo current = MakeCurrent(config: currentConfig);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}"));
			TaskCompletionSource commandStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<int> commandExitCode = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingProcessRunner processRunner = new RecordingProcessRunner(new ControlledProcessHandle(commandStarted, commandExitCode));
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Install State Snapshot", current: current, latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			try
			{
				FieldInfo deploymentTaskField = deploymentTask.GetType().GetField("_task", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task deploymentCompletion = Assert.IsAssignableFrom<Task>(deploymentTaskField.GetValue(deploymentTask));
				Task firstCompletion = await Task.WhenAny(commandStarted.Task, deploymentCompletion).WaitAsync(TimeSpan.FromSeconds(30));
				if (firstCompletion == deploymentCompletion)
				{
					catalog.UpdateMainThread();
					Assert.Fail($"Deployment completed before the uninstall command started. Pending: {item.Pending?.Message}. Lifecycle: {item.LifecycleError}.");
				}
				ApplyAndFlush(catalog, MakeTool(toolId, "Install State Snapshot", current: current, latest: deployment, msiProductId: LegacyMsiProductCode));
			}
			finally
			{
				commandExitCode.TrySetResult(0);
				await WaitForDeploymentTaskAsync(deploymentTask);
			}

			catalog.UpdateMainThread();
			Assert.Equal(deploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.Null(item.Pending);
		}

		[Fact]
		public async Task UpdateCommandRunsWithoutUninstallingCurrentTool()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to exercise a Windows external installer update.");

			ToolId toolId = new ToolId("in-place-update-command-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000076"));
			ToolConfig currentConfig = new ToolConfig
			{
				UninstallCommand = new ToolCommand
				{
					FileName = "cmd.exe",
					Arguments = new List<string> { "/c", "echo removed > uninstalled.txt" },
				},
			};
			CurrentToolDeploymentInfo currentBeforeUpdate = MakeCurrent(config: currentConfig);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
					{
					  "installCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "echo installed > install-ran.txt"]
					  },
					  "updateCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "echo updated > updated.txt"]
					  }
					}
					"""));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "In-Place Update Command", current: currentBeforeUpdate, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			DirectoryReference currentBeforeUpdateDirectory = Assert.IsType<DirectoryReference>(currentBeforeUpdate.Dir);
			Assert.False(File.Exists(Path.Combine(currentBeforeUpdateDirectory.FullName, "uninstalled.txt")), "In-place updates must not invoke the current uninstall command.");
			CurrentToolDeploymentInfo currentAfterUpdate = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			DirectoryReference currentAfterUpdateDirectory = Assert.IsType<DirectoryReference>(currentAfterUpdate.Dir);
			Assert.Equal(deploymentId, currentAfterUpdate.Id);
			Assert.False(File.Exists(Path.Combine(currentAfterUpdateDirectory.FullName, "install-ran.txt")), "In-place updates must not invoke the incoming install command.");
			Assert.True(File.Exists(Path.Combine(currentAfterUpdateDirectory.FullName, "updated.txt")), "In-place updates must run the incoming update command.");
		}

		[Fact]
		public async Task FailedUpdateCommandRetainsCurrentTool()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to exercise a Windows external installer update.");

			ToolId toolId = new ToolId("failed-in-place-update-command-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000077"));
			ToolConfig currentConfig = new ToolConfig
			{
				UninstallCommand = new ToolCommand
				{
					FileName = "cmd.exe",
					Arguments = new List<string> { "/c", "echo removed > uninstalled.txt" },
				},
			};
			CurrentToolDeploymentInfo currentBeforeUpdate = MakeCurrent(config: currentConfig);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
					{
					  "updateCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "exit 7"]
					  }
					}
					"""));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Failed In-Place Update Command", current: currentBeforeUpdate, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			DirectoryReference currentBeforeUpdateDirectory = Assert.IsType<DirectoryReference>(currentBeforeUpdate.Dir);
			Assert.False(File.Exists(Path.Combine(currentBeforeUpdateDirectory.FullName, "uninstalled.txt")), "A failed in-place update must not invoke the current uninstall command.");
			CurrentToolDeploymentInfo currentAfterUpdate = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(currentBeforeUpdate.Id, currentAfterUpdate.Id);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			Assert.Contains("update failed (7)", pending.Message, StringComparison.OrdinalIgnoreCase);
		}

		// A failed in-place update keeps the current version, so every later refresh still offers the same release and would run the failing update command again.
		[Fact]
		public async Task AutomaticUpdatesDoNotRetryAFailedUpdateCommand()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to exercise a Windows external installer update.");

			ToolId toolId = new ToolId("automatic-failed-update-command-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000078"));
			int extractions = 0;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
			{
				extractions++;
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
					{
					  "updateCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "exit 7"]
					  }
					}
					""");
			});
			CurrentToolDeploymentInfo current = MakeCurrent();
			MarketplaceTool tool = MakeTool(toolId, "Automatic Failed Update Command", current: current, latest: deployment);

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, tool);
			object firstAttempt = GetDeploymentTask(catalog, toolId);
			await WaitForDeploymentTaskAsync(firstAttempt);
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(1, extractions);
			Assert.True(item.Pending?.Failed);
			Assert.Equal(current.Id, item.Current?.Id);

			ApplyAndFlush(catalog, tool);
			Assert.Same(firstAttempt, GetDeploymentTask(catalog, toolId));
			Assert.Equal(1, extractions);
		}

		// A declined prompt for an elevated update command, or for the current version's elevated uninstall command, keeps the current version.
		// Every later refresh would then offer the same release and show the same prompt again.
		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task AutomaticUpdatesDoNotRetryADeclinedElevationPrompt(bool inPlaceUpdate)
		{
			ToolId toolId = new ToolId("automatic-declined-elevation-tool");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment("000000000000000000000079", "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), inPlaceUpdate
					? """{"updateCommand":{"fileName":"update.exe"},"requiresElevation":true}"""
					: """{"installCommand":{"fileName":"install.exe"}}"""));
			ToolConfig currentConfig = inPlaceUpdate
				? new ToolConfig()
				: new ToolConfig { UninstallCommand = new ToolCommand { FileName = "uninstall.exe" }, RequiresElevation = true };
			CurrentToolDeploymentInfo current = MakeCurrent(config: currentConfig);
			MarketplaceTool tool = MakeTool(toolId, "Automatic Declined Elevation", current: current, latest: deployment);
			DecliningElevationProcessRunner processRunner = new DecliningElevationProcessRunner();

			await using ToolCatalog catalog = CreateCatalog(processRunner);
			ApplyAndFlush(catalog, tool);
			object firstAttempt = GetDeploymentTask(catalog, toolId);
			await WaitForDeploymentTaskAsync(firstAttempt);
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(1, processRunner.Prompts);
			Assert.Equal("Cancelled.", item.Pending?.Message);
			Assert.Equal(current.Id, item.Current?.Id);

			ApplyAndFlush(catalog, tool);
			Assert.Same(firstAttempt, GetDeploymentTask(catalog, toolId));
			Assert.Equal(1, processRunner.Prompts);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Equal(2, processRunner.Prompts);
		}

		// An HttpClient timeout during a download throws TaskCanceledException, a cancellation the user did not cause. It is transient, so the next refresh must try the same release again.
		[Fact]
		public async Task AutomaticUpdatesRetryAReleaseWhoseDownloadTimedOut()
		{
			ToolId toolId = new ToolId("automatic-download-timeout-tool");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment("00000000000000000000007a", "2.0", _ =>
				throw new TaskCanceledException("The download timed out.", new TimeoutException()));
			MarketplaceTool tool = MakeTool(toolId, "Automatic Download Timeout", current: MakeCurrent(), latest: deployment);

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, tool);
			object firstAttempt = GetDeploymentTask(catalog, toolId);
			await WaitForDeploymentTaskAsync(firstAttempt);
			catalog.UpdateMainThread();
			Assert.True(Assert.Single(((IToolCatalog)catalog).Items).Pending?.Failed);

			ApplyAndFlush(catalog, tool);
			Assert.NotSame(firstAttempt, GetDeploymentTask(catalog, toolId));
		}

		[Fact]
		public async Task CancellingStartedUpdateCommandWaitsForTerminalResult()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to exercise a Windows external installer update.");

			ToolId toolId = new ToolId("cancelling-in-place-update-command-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000078"));
			CurrentToolDeploymentInfo currentBeforeUpdate = MakeCurrent();
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """
					{
					  "updateCommand": {
					    "fileName": "cmd.exe",
					    "arguments": ["/c", "echo started > started.txt & timeout /t 1 /nobreak > nul & echo updated > updated.txt"]
					  }
					}
					"""));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelling In-Place Update Command", current: currentBeforeUpdate, latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			string deploymentDirectory = Path.Combine(_toolsDir.FullName, toolId.ToString(), deploymentId.ToString());
			string startedFile = Path.Combine(deploymentDirectory, "started.txt");
			for (int idx = 0; idx < 300 && !File.Exists(startedFile); idx++)
			{
				await Task.Delay(100);
			}
			Assert.True(File.Exists(startedFile), "The update command did not start in time.");

			catalog.UpdateMainThread();
			item.Cancel();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			CurrentToolDeploymentInfo currentAfterUpdate = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, currentAfterUpdate.Id);
			Assert.True(File.Exists(Path.Combine(deploymentDirectory, "updated.txt")), "A started update command must complete before Toolbox reports its result.");
			Assert.Null(item.Pending);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
		}

		[Fact]
		public async Task InstallCommandHonorsDeclaredWorkingDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses cmd.exe to report the process working directory.");

			DirectoryReference.CreateDirectory(_tempRoot);
			string packageDir = Path.Combine(_tempRoot.FullName, "Package");
			string subDir = Path.Combine(packageDir, "Sub");
			Directory.CreateDirectory(subDir);
			ToolCommand command = new ToolCommand
			{
				FileName = "cmd.exe",
				Arguments = new List<string> { "/c", "cd > result.txt" },
				WorkingDirectory = "Sub"
			};
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(new ToolId("install-test"), "Command test", latest: MakeMarketplaceDeployment()));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo runCommandMethod = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> runTask = (Task<int>)runCommandMethod.Invoke(catalog, new object[] { item, command, packageDir, false, true, null!, CancellationToken.None })!;
			int exitCode = await runTask.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.Equal(0, exitCode);
			string resultFile = Path.Combine(subDir, "result.txt");
			Assert.True(File.Exists(resultFile), $"Expected {resultFile} to be written in the declared working directory.");
			Assert.Equal(subDir, File.ReadAllText(resultFile).Trim(), ignoreCase: true);
		}

		[Theory]
		[InlineData(false, ProcessWindowStyle.Normal)]
		[InlineData(true, ProcessWindowStyle.Hidden)]
		public async Task NonElevatedCommandHonorsHiddenFlag(bool hidden, ProcessWindowStyle expectedWindowStyle)
		{
			ToolCommand command = new ToolCommand { FileName = "tool.exe" };
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			ApplyAndFlush(catalog, MakeTool(new ToolId("hidden-test"), "Command test", latest: MakeMarketplaceDeployment()));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo runCommandMethod = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> runTask = (Task<int>)runCommandMethod.Invoke(catalog, new object[] { item, command, _tempRoot.FullName, false, hidden, null!, CancellationToken.None })!;

			Assert.Equal(0, await runTask);
			CapturedLaunch launch = Assert.IsType<CapturedLaunch>(processRunner.AwaitableLaunch);
			Assert.Equal(expectedWindowStyle, launch.WindowStyle);
		}

		[Fact]
		public async Task InitialRefreshCompletesBeforeColdProjectContextDiscovery()
		{
			BlockingProjectContextProvider provider = new BlockingProjectContextProvider();
			await using ProjectContextService contextService = new ProjectContextService(
				new IProjectContextProvider[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromSeconds(1.0),
				null);
			ToolId toolId = new ToolId("workspace-tool");
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(1.0));
				await provider.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				provider.Complete();
				await catalog.DisposeAsync();
			}

			Assert.Equal(1, provider.DiscoveryCount);
		}

		[Fact]
		public async Task StartupProjectContextInitializationStartsOnlyOneRefresh()
		{
			ToolId toolId = new ToolId("workspace-tool");
			SequenceProjectContextService contextService = new SequenceProjectContextService(ProjectContextSnapshot.Empty);
			MarketplaceTool tool = MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent());
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, new ImmediateMarketplace(tool));

			try
			{
				ApplyAndFlush(catalog, tool);
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(1.0));

				Assert.Equal(1, contextService.RefreshCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupProjectContextPreparationDoesNotBlockMarketplaceRefresh()
		{
			BlockingStartupProjectContextService contextService = new BlockingStartupProjectContextService();
			ToolId toolId = new ToolId("workspace-tool");
			MarketplaceTool tool = MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent());
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(tool));
			ApplyAndFlush(catalog, tool);

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));

				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
				Assert.Equal(1, summary.ToolCount);
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task DisposeCancelsAndAwaitsStartupProjectContextInitialization()
		{
			BlockingStartupProjectContextService contextService = new BlockingStartupProjectContextService();
			BlockingMarketplace marketplace = new BlockingMarketplace(() => { }, () => { });
			ToolId toolId = new ToolId("workspace-tool");
			ToolCatalog catalog = CreateCatalogWithContexts(contextService, marketplace);
			Task? disposeTask = null;

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				await marketplace.Started.WaitAsync(TimeSpan.FromSeconds(1.0));

				disposeTask = catalog.DisposeAsync().AsTask();
				await contextService.CancellationObserved.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(disposeTask.IsCompleted);

				contextService.CompleteCancellation();
				await disposeTask.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Equal(0, contextService.RefreshCount);
			}
			finally
			{
				marketplace.Complete();
				contextService.Release();
				if (disposeTask != null)
				{
					await disposeTask;
				}
				else
				{
					await catalog.DisposeAsync();
				}
			}
		}

		[Fact]
		public async Task DisposeCancelsBackgroundProjectContextRefresh()
		{
			BlockingProjectContextService contextService = new BlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(new ToolId("workspace-tool"), "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				await catalog.DisposeAsync();
				await contextService.CancellationObserved.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				contextService.Complete();
			}
		}

		[Fact]
		public async Task CallerCancellationDoesNotCancelSharedStop()
		{
			BlockingStopProjectContextService contextService = new BlockingStopProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();

			try
			{
				Task cancelledWait = catalog.StopAsync(cancellationSource.Token);
				await contextService.StopStarted.WaitAsync(TimeSpan.FromSeconds(1.0));
				cancellationSource.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => cancelledWait);

				Task survivingWait = catalog.StopAsync(CancellationToken.None);
				Assert.False(survivingWait.IsCompleted);
				contextService.Release();
				await survivingWait.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StopContinuesAfterProjectContextCancellationCallbackFailure()
		{
			BlockingStopProjectContextService contextService = new BlockingStopProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			TaskCompletionSource callbackInvoked = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			FieldInfo? cancellationSourceField = typeof(ToolCatalog).GetField("_projectContextRefreshCancellationSource", BindingFlags.Instance | BindingFlags.NonPublic);
			Assert.NotNull(cancellationSourceField);
			CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(cancellationSourceField!.GetValue(catalog));

			try
			{
				using CancellationTokenRegistration registration = cancellationSource.Token.Register(() =>
				{
					callbackInvoked.TrySetResult();
					throw new InvalidOperationException("Cancellation callback failed.");
				});

				Task stop = catalog.StopAsync(CancellationToken.None);
				await callbackInvoked.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				await contextService.StopStarted.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(stop.IsCompleted);

				contextService.Release();
				await stop;
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StopAndDisposeAreIdempotent()
		{
			ToolCatalog catalog = CreateCatalog();

			await catalog.StopAsync(CancellationToken.None);
			await catalog.DisposeAsync();
			await catalog.StopAsync(CancellationToken.None);
			await catalog.DisposeAsync();
		}

		[Fact]
		public async Task DisposeCleansResourcesAfterProjectContextStopFailure()
		{
			ToolCatalog catalog = CreateCatalogWithContexts(new FaultingStopProjectContextService());
			FieldInfo? cancellationSourceField = typeof(ToolCatalog).GetField("_projectContextRefreshCancellationSource", BindingFlags.Instance | BindingFlags.NonPublic);
			FieldInfo? msiSemaphoreField = typeof(ToolCatalog).GetField("_msiSemaphore", BindingFlags.Instance | BindingFlags.NonPublic);
			Assert.NotNull(cancellationSourceField);
			Assert.NotNull(msiSemaphoreField);
			CancellationTokenSource cancellationSource = Assert.IsType<CancellationTokenSource>(cancellationSourceField!.GetValue(catalog));
			SemaphoreSlim msiSemaphore = Assert.IsType<SemaphoreSlim>(msiSemaphoreField!.GetValue(catalog));

			try
			{
				await Assert.ThrowsAsync<InvalidOperationException>(() => catalog.DisposeAsync().AsTask());
				Assert.Throws<ObjectDisposedException>(() => _ = cancellationSource.Token);
				Assert.Throws<ObjectDisposedException>(() => msiSemaphore.Wait(0));
				await Assert.ThrowsAsync<InvalidOperationException>(() => catalog.DisposeAsync().AsTask());
			}
			finally
			{
				_ = await Record.ExceptionAsync(() => catalog.DisposeAsync().AsTask());
			}
		}

		[Fact]
		public async Task StopAwaitsProjectContextTasksAfterServiceStopFailure()
		{
			FaultingStopBlockingProjectContextService contextService = new FaultingStopBlockingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);
			Task? disposeTask = null;

			try
			{
				catalog.Start();
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				disposeTask = catalog.DisposeAsync().AsTask();
				await contextService.CancellationObserved.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(disposeTask.IsCompleted);

				contextService.Release();
				await Assert.ThrowsAsync<InvalidOperationException>(() => disposeTask);
			}
			finally
			{
				contextService.Release();
				if (disposeTask != null)
				{
					_ = await Record.ExceptionAsync(() => disposeTask);
				}
				else
				{
					_ = await Record.ExceptionAsync(() => catalog.DisposeAsync().AsTask());
				}
			}
		}

		[Fact]
		public async Task DisposeContinuesAfterFaultedProjectContextRefresh()
		{
			ToolCatalog catalog = CreateCatalog();
			FieldInfo? refreshTaskField = typeof(ToolCatalog).GetField("_projectContextRefreshTask", BindingFlags.Instance | BindingFlags.NonPublic);
			Assert.NotNull(refreshTaskField);
			refreshTaskField!.SetValue(catalog, Task.FromException(new InvalidOperationException("Refresh failed.")));

			try
			{
				await catalog.DisposeAsync();
			}
			finally
			{
				refreshTaskField.SetValue(catalog, null);
				await catalog.DisposeAsync();
			}
		}

		sealed class BlockingWorkspaceProfileGenerator : IWorkspaceProfileGenerator
		{
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _generateCount;

			public Task Started => _started.Task;
			public int GenerateCount => Volatile.Read(ref _generateCount);

			public IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(ToolCommand template, IReadOnlyList<ProjectContext> contexts)
			{
				if (Interlocked.Increment(ref _generateCount) == 1)
				{
					_started.TrySetResult();
					_release.Task.GetAwaiter().GetResult();
				}

				return new WorkspaceProfileGenerator().GenerateProfiles(template, contexts);
			}

			public void Release()
			{
				_release.TrySetResult();
			}
		}

		[Fact]
		public async Task OlderProjectContextRefreshCannotOverwriteNewerProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext olderContext = MakeProjectContext("provider", "older", "Older Profile");
			ProjectContext newerContext = MakeProjectContext("provider", "newer", "Newer Profile");
			ReorderingProjectContextService contextService = new ReorderingProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task olderRefresh = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.FirstStarted.WaitAsync(TimeSpan.FromSeconds(1.0));
				Task newerRefresh = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.SecondStarted.WaitAsync(TimeSpan.FromSeconds(1.0));

				contextService.CompleteSecond(MakeSnapshot(newerContext));
				await newerRefresh;
				contextService.CompleteFirst(MakeSnapshot(olderContext));
				await olderRefresh;
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(newerContext.Id, profile.Id.ProjectContextId);
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogDoesNotStartProjectContextRefreshAfterShutdownBegins()
		{
			BlockingStopProjectContextService contextService = new BlockingStopProjectContextService();
			ToolCatalog catalog = CreateCatalogWithContexts(contextService);

			try
			{
				Task stop = catalog.StopAsync(CancellationToken.None);
				await contextService.StopStarted.WaitAsync(TimeSpan.FromSeconds(1.0));

				MethodInfo startMethod = typeof(ToolCatalog).GetMethod("StartProjectContextRefresh", BindingFlags.Instance | BindingFlags.NonPublic)!;
				startMethod.Invoke(catalog, new object[] { CancellationToken.None });

				Assert.Equal(0, contextService.RefreshCount);
				contextService.Release();
				await stop;
			}
			finally
			{
				contextService.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CompleteEmptyProjectContextRefreshRemovesCachedProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				ProjectContextSnapshot.Empty);
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);

				Task refreshTask = GetProjectContextRefreshTask(catalog);
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				Assert.Empty(item.GetProfiles());
				Assert.False(item.CanRun);
				Assert.False(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task IncompleteProjectContextRefreshKeepsCachedProfilesAndMarksThemStale()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				new ProjectContextSnapshot
				{
					Contexts = Array.Empty<ProjectContext>(),
					IsComplete = false
				});
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 1);
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.False(profileLoading.HasStaleWorkspaceProfiles);

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.True(item.CanRun);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StaleCachedSnapshotStartsAuthoritativeRefreshDuringCacheOnlyPreparation()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeStaleSnapshot(cachedContext),
				MakeSnapshot(cachedContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task IncompleteProjectContextRefreshMergesCachedAndRefreshedProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedFirst = MakeProjectContext("provider", "first", "Cached First");
			ProjectContext cachedSecond = MakeProjectContext("provider", "second", "Cached Second");
			ProjectContext refreshedFirst = MakeProjectContext("provider", "first", "Refreshed First");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedFirst, cachedSecond),
				new ProjectContextSnapshot
				{
					Contexts = new[] { refreshedFirst },
					IsComplete = false
				});
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				await WaitForProfilesAsync(catalog, item, 2);
				Assert.Equal(2, item.GetProfiles().Count);

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				IReadOnlyList<ToolLaunchProfile> profiles = item.GetProfiles();
				Assert.Equal(2, profiles.Count);
				Assert.Equal("Refreshed First", Assert.Single(profiles.Where(profile => profile.Id.ProjectContextId == refreshedFirst.Id)).Name);
				Assert.Equal("Cached Second", Assert.Single(profiles.Where(profile => profile.Id.ProjectContextId == cachedSecond.Id)).Name);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task IncompleteProjectContextRefreshUsesReturnedUnavailableContextWithEquivalentPath()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows project path identity.");
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedFirst = MakeProjectContext("provider", "first", "Cached First");
			ProjectContext cachedSecond = MakeProjectContext("provider", "second", "Cached Second");
			ProjectContext unavailableFirst = cachedFirst with
			{
				Id = cachedFirst.Id with
				{
					ProjectPath = cachedFirst.Id.ProjectPath
						.Replace(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
						.ToLowerInvariant()
				},
				Availability = ProjectContextAvailability.Unavailable,
				UnavailableReason = "Workspace is unavailable."
			};
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedFirst, cachedSecond),
				new ProjectContextSnapshot
				{
					Contexts = new[] { unavailableFirst },
					IsComplete = false
				});
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(cachedSecond.Id, profile.Id.ProjectContextId);
				Assert.True(item.CanRun);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task ExplicitProjectContextRefreshKeepsCachedProfilesAndMarksThemStale()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			FaultingProjectContextService contextService = new FaultingProjectContextService(MakeSnapshot(cachedContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task initializeTask = (Task)initializeMethod.Invoke(catalog, new object[] { false, CancellationToken.None })!;
				await initializeTask;

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.True(item.CanRun);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupDiscoveryFailureKeepsCachedProfilesButMarksThemStale()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			FaultingProjectContextService contextService = new FaultingProjectContextService(MakeSnapshot(cachedContext));
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));
			IWorkspaceProfileLoading profileLoading = catalog;
			ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));

			try
			{
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30));
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(30));
				Task refreshTask = GetProjectContextRefreshTask(catalog);
				contextService.Complete();
				await refreshTask.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Equal("Cached Profile", Assert.Single(item.GetProfiles()).Name);
				Assert.False(profileLoading.IsLoadingWorkspaceProfiles);
				Assert.True(profileLoading.HasStaleWorkspaceProfiles);
			}
			finally
			{
				contextService.Complete();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task StartupProjectContextLoadCannotOverwriteNewerProfiles()
		{
			ToolId toolId = new ToolId("workspace-tool");
			ProjectContext cachedContext = MakeProjectContext("provider", "cached", "Cached Profile");
			ProjectContext refreshedContext = MakeProjectContext("provider", "refreshed", "Refreshed Profile");
			CachedBlockingProjectContextService contextService = new CachedBlockingProjectContextService(
				MakeSnapshot(cachedContext),
				MakeSnapshot(refreshedContext));
			BlockingWorkspaceProfileGenerator profileGenerator = new BlockingWorkspaceProfileGenerator();
			ToolCatalog catalog = CreateCatalogWithContexts(
				contextService,
				NullToolLaunchSettingsService.Instance,
				profileGenerator,
				new ImmediateMarketplace(MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent())));

			try
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Workspace Tool", current: MakeWorkspaceCurrent()));
				MethodInfo initializeMethod = typeof(ToolCatalog).GetMethod("InitializeProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				using CancellationTokenSource initializationCancellationSource = new CancellationTokenSource();
				Task initializeTask = Task.Run(async () =>
				{
					Task task = (Task)initializeMethod.Invoke(catalog, new object[] { false, initializationCancellationSource.Token })!;
					await task;
				});
				await profileGenerator.Started.WaitAsync(TimeSpan.FromSeconds(1.0));

				MethodInfo refreshMethod = typeof(ToolCatalog).GetMethod("RefreshProjectContextsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task refreshTask = (Task)refreshMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
				await contextService.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				contextService.Complete();
				await refreshTask;
				catalog.UpdateMainThread();
				IToolProfileCatalogItem refreshedItem = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				Assert.Equal(refreshedContext.Id, Assert.Single(refreshedItem.GetProfiles()).Id.ProjectContextId);
				Assert.Equal(2, profileGenerator.GenerateCount);

				initializationCancellationSource.Cancel();
				profileGenerator.Release();
				await initializeTask;
				catalog.UpdateMainThread();

				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single(x => x.Id == toolId));
				ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
				Assert.Equal(refreshedContext.Id, profile.Id.ProjectContextId);
			}
			finally
			{
				profileGenerator.Release();
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task InstallCommandResolvesExecutableFromDeclaredWorkingDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses a copied cmd.exe to exercise Windows executable lookup.");

			DirectoryReference.CreateDirectory(_tempRoot);
			string packageDir = Path.Combine(_tempRoot.FullName, "Package");
			string subDir = Path.Combine(packageDir, "Sub");
			Directory.CreateDirectory(subDir);

			string commandShell = Environment.GetEnvironmentVariable("ComSpec")
				?? throw new InvalidOperationException("The ComSpec environment variable is required for this test.");
			File.Copy(commandShell, Path.Combine(subDir, "tool-cmd.exe"));

			ToolCommand command = new ToolCommand
			{
				FileName = "tool-cmd.exe",
				Arguments = new List<string> { "/c", "cd > result.txt" },
				WorkingDirectory = "Sub"
			};
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(new ToolId("install-test"), "Command test", latest: MakeMarketplaceDeployment()));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo runCommandMethod = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> runTask = (Task<int>)runCommandMethod.Invoke(catalog, new object[] { item, command, packageDir, false, true, null!, CancellationToken.None })!;
			int exitCode = await runTask.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.Equal(0, exitCode);
			string resultFile = Path.Combine(subDir, "result.txt");
			Assert.True(File.Exists(resultFile), $"Expected {resultFile} to be written by the executable in the declared working directory.");
			Assert.Equal(subDir, File.ReadAllText(resultFile).Trim(), ignoreCase: true);
		}

		[Fact]
		public async Task InstallCommandRejectsRootedButNotFullyQualifiedWorkingDirectory()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");

			ToolCommand command = new ToolCommand
			{
				FileName = "cmd.exe",
				WorkingDirectory = @"\Config"
			};
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(new ToolId("invalid-working-directory-test"), "Command test", latest: MakeMarketplaceDeployment()));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			MethodInfo runCommandMethod = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> runTask = (Task<int>)runCommandMethod.Invoke(catalog, new object[]
			{
				item,
				command,
				_tempRoot.FullName,
				false,
				true,
				null!,
				CancellationToken.None
			})!;

			await Assert.ThrowsAsync<ArgumentException>(async () => await runTask);
		}

		[Fact]
		public async Task MarketplaceExtractionPromotesACompletedSiblingStagingDirectory()
		{
			ToolId toolId = new ToolId("staged-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000082"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			string? extractionDirectory = null;
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					extractionDirectory = directory.FullName;
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					File.WriteAllText(Path.Combine(directory.FullName, "payload.txt"), "complete");
					return Task.CompletedTask;
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Staged Install Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(managedRoot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			string finalDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId).FullName;
			Assert.NotNull(extractionDirectory);
			Assert.NotEqual(finalDirectory, extractionDirectory);
			Assert.Equal(ManagedToolStorage.GetToolDirectory(managedRoot, toolId).FullName, Directory.GetParent(extractionDirectory)!.FullName);
			Assert.False(Directory.Exists(extractionDirectory));
			Assert.Equal("complete", File.ReadAllText(Path.Combine(finalDirectory, "payload.txt")));
			Assert.Equal(finalDirectory, item.Current?.Dir?.FullName);
		}

		[Fact]
		public async Task CleanupKeepsTheActiveMarketplaceStagingDirectory()
		{
			ToolId toolId = new ToolId("active-staged-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000088"));
			ToolCatalog? catalog = null;
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					Assert.False(catalog!.CleanupOnce());
					Assert.True(Directory.Exists(directory.FullName));
					return Task.CompletedTask;
				},
			};

			catalog = CreateCatalog();
			await using (catalog)
			{
				ApplyAndFlush(catalog, MakeTool(toolId, "Active Staged Install Tool", latest: deployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();

				Assert.Equal(deploymentId, item.Current?.Id);
			}
		}

		[Fact]
		public async Task FailedMarketplaceExtractionLeavesNoStableOrStagingDirectory()
		{
			ToolId toolId = new ToolId("failed-staged-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000083"));
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "partial.txt"), "partial");
					throw new InvalidDataException("Incomplete archive");
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Failed Staged Install Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			string toolDirectory = Path.Combine(_toolsDir.FullName, toolId.ToString());
			Assert.Empty(Directory.GetDirectories(toolDirectory));
		}

		[Fact]
		public async Task CancelledMarketplaceExtractionLeavesNoStableOrStagingDirectory()
		{
			ToolId toolId = new ToolId("cancelled-staged-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000084"));
			TaskCompletionSource extractionStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "1.0")
			{
				ExtractAsync = async (directory, cancellationToken) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "partial.txt"), "partial");
					extractionStarted.TrySetResult();
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Cancelled Staged Install Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, toolId);
			await extractionStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
			catalog.UpdateMainThread();
			item.Cancel();
			await WaitForDeploymentTaskAsync(deploymentTask);

			string toolDirectory = Path.Combine(_toolsDir.FullName, toolId.ToString());
			Assert.Empty(Directory.GetDirectories(toolDirectory));
		}

		[Fact]
		public async Task FailedMarketplaceInstallCanRetryTheSameDeployment()
		{
			ToolId toolId = new ToolId("retry-staged-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000085"));
			int extractionCount = 0;
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					extractionCount++;
					string manifest = extractionCount == 1
						? """
							{
							  "installCommand": {
							    "fileName": "missing-retry-installer.exe"
							  }
							}
							"""
						: "{}";
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), manifest);
					return Task.CompletedTask;
				},
			};

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Retry Staged Install Tool", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.True(item.Pending?.Failed);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(2, extractionCount);
			Assert.Equal(deploymentId, item.Current?.Id);
		}

		[Fact]
		public async Task StartupRemovesOrphanedMarketplaceStagingDirectories()
		{
			ToolId toolId = new ToolId("orphaned-staging-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000087"));
			string stagingDirectory = Path.Combine(
				_toolsDir.FullName,
				toolId.ToString(),
				$".{deploymentId}.staging-{Guid.NewGuid():N}");
			Directory.CreateDirectory(stagingDirectory);
			File.WriteAllText(Path.Combine(stagingDirectory, "partial.txt"), "partial");

			await using ToolCatalog catalog = CreateCatalog();

			Assert.False(Directory.Exists(stagingDirectory));
			Assert.Empty(Directory.GetDirectories(Path.GetDirectoryName(stagingDirectory)!));
		}

		[Fact]
		public async Task StartupRemovesOrphanedMarketplaceStagingDirectoriesFromRememberedManagedRoot()
		{
			ToolId toolId = new ToolId("orphaned-custom-root-staging-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000089"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, IncludeCurrent: false, ManagedToolsRoot: managedRoot));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			string stagingDirectory = Path.Combine(
				managedRoot,
				toolId.ToString(),
				$".{deploymentId}.staging-{Guid.NewGuid():N}");
			Directory.CreateDirectory(stagingDirectory);
			File.WriteAllText(Path.Combine(stagingDirectory, "partial.txt"), "partial");

			await using ToolCatalog catalog = CreateCatalog();

			Assert.False(Directory.Exists(stagingDirectory));
			Assert.Empty(Directory.GetDirectories(Path.GetDirectoryName(stagingDirectory)!));
		}

		[Fact]
		public async Task StartupPreservesForeignStagingDirectoriesFromRememberedManagedRoot()
		{
			ToolId toolId = new ToolId("known-custom-root-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000090"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, IncludeCurrent: false, ManagedToolsRoot: managedRoot));
			string stagingDirectory = Path.Combine(
				managedRoot,
				"foreign tool",
				$".{deploymentId}.staging-{Guid.NewGuid():N}");
			Directory.CreateDirectory(stagingDirectory);

			await using ToolCatalog catalog = CreateCatalog();

			Assert.True(Directory.Exists(stagingDirectory));
		}

		[Fact]
		public async Task StartupPreservesMalformedStagingDirectoriesFromRememberedManagedRoot()
		{
			ToolId toolId = new ToolId("malformed-custom-root-staging-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000091"));
			string managedRoot = Path.Combine(_tempRoot.FullName, "ManagedRoot");
			WriteState(new PersistedToolState(toolId, deploymentId, IncludeCurrent: false, ManagedToolsRoot: managedRoot));
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			string malformedDeploymentIdDirectory = Path.Combine(
				managedRoot,
				toolId.ToString(),
				$".01.staging-{Guid.NewGuid():N}");
			string malformedGuidDirectory = Path.Combine(
				managedRoot,
				toolId.ToString(),
				$".{deploymentId}.staging-user-data");
			Directory.CreateDirectory(malformedDeploymentIdDirectory);
			Directory.CreateDirectory(malformedGuidDirectory);

			await using ToolCatalog catalog = CreateCatalog();

			Assert.True(Directory.Exists(malformedDeploymentIdDirectory));
			Assert.True(Directory.Exists(malformedGuidDirectory));
		}

		[Fact]
		public async Task DisabledMarketplaceSourcePrunesItsCachedToolsAtStartup()
		{
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Test Marketplace");
			ToolId toolId = new ToolId("cached-disabled-source-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000086"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Cached Disabled Source Tool",
						description = "Cached tool",
						current = (object?)null,
						latestMarketplace = new { id = deploymentId.ToString(), version = "1.0" },
						sourceKind = source.Kind,
						sourceDetail = source.Detail,
						isPinned = false,
					},
				},
			}));

			await using ToolCatalog catalog = CreateCatalog(new FixedSourceMarketplace(source, isConfigured: false));

			Assert.Empty(((IToolCatalog)catalog).Items);
			using JsonDocument persistedState = JsonDocument.Parse(FileReference.ReadAllText(_configFile));
			Assert.Empty(persistedState.RootElement.GetProperty("items").EnumerateArray());
		}

		[Fact]
		public async Task AuthoritativeRefreshPrunesOnlyTheMatchingSourceIdentity()
		{
			ToolSourceInfo firstSource = new ToolSourceInfo(ToolSourceKind.GitHub, "first-marketplace");
			ToolSourceInfo secondSource = new ToolSourceInfo(ToolSourceKind.GitHub, "second-marketplace");
			ToolId firstToolId = new ToolId("first-tool");
			ToolId secondToolId = new ToolId("second-tool");

			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(
				new[]
				{
					MakeTool(firstToolId, "First Tool", latest: MakeMarketplaceDeployment("000000000000000000000080"), source: firstSource),
					MakeTool(secondToolId, "Second Tool", latest: MakeMarketplaceDeployment("000000000000000000000081"), source: secondSource),
				},
				new HashSet<ToolSourceInfo> { firstSource, secondSource });
			catalog.UpdateMainThread();

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { firstSource });
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(secondToolId, item.Id);
			Assert.Equal(secondSource, item.Source);
		}

		[Fact]
		public async Task DuplicateMarketplaceToolIdsPreserveInstalledOwnerAndItsOwnUpdate()
		{
			ToolId toolId = new ToolId("colliding-tool");
			ToolSourceInfo firstSource = new ToolSourceInfo(ToolSourceKind.GitHub, "first-marketplace");
			ToolSourceInfo secondSource = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "second-marketplace");
			CurrentToolDeploymentInfo current = MakeCurrent();

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(
				toolId,
				"Installed Tool",
				current: current,
				latest: MakeMarketplaceDeployment("000000000000000000000077", "2.0"),
				source: firstSource));

			ApplyAndFlush(
				catalog,
				MakeTool(toolId, "First Candidate", latest: MakeMarketplaceDeployment("000000000000000000000078", "3.0"), source: firstSource),
				MakeTool(toolId, "Second Candidate", latest: MakeMarketplaceDeployment("000000000000000000000079", "4.0"), source: secondSource));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Equal("First Candidate", item.Name);
			Assert.Equal(firstSource, item.Source);
			Assert.Equal("3.0", item.Latest?.Version);
			Assert.True(item.IsInstallReady);
		}

		[Fact]
		public async Task DuplicateMarketplaceToolIdsRecognizeUnrealGameSyncInstalledOnFirstRefresh()
		{
			ToolId toolId = new ToolId("existing-ugs-collision");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			ToolSourceInfo unrealGameSyncSource = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			CurrentToolDeploymentInfo current = MakeCurrent();

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(
				catalog,
				MakeTool(toolId, "Horde Candidate", latest: MakeMarketplaceDeployment("000000000000000000000082", "2.0"), source: hordeSource),
				MakeTool(toolId, "Existing UGS Tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000083", "3.0"), source: unrealGameSyncSource));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Equal("Existing UGS Tool", item.Name);
			Assert.Equal(unrealGameSyncSource, item.Source);
			Assert.Equal("3.0", item.Latest?.Version);
		}

		[Fact]
		public async Task DuplicateMarketplaceToolIdsWithoutAnInstalledOwnerRemainUnavailable()
		{
			ToolId toolId = new ToolId("unowned-tool-collision");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			ToolSourceInfo unrealGameSyncSource = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(
				catalog,
				MakeTool(toolId, "Horde Candidate", latest: MakeMarketplaceDeployment("000000000000000000000084"), source: hordeSource),
				MakeTool(toolId, "UGS Candidate", latest: MakeMarketplaceDeployment("000000000000000000000085"), source: unrealGameSyncSource));

			Assert.Empty(((IToolCatalog)catalog).Items);
		}

		[Fact]
		public async Task DuplicateMarketplaceToolIdsWithMultipleInstalledOwnersRemainUnavailable()
		{
			ToolId toolId = new ToolId("multiple-installed-tool-collision");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			ToolSourceInfo unrealGameSyncSource = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(
				catalog,
				MakeTool(toolId, "Installed Horde Candidate", current: MakeCurrent(), source: hordeSource),
				MakeTool(toolId, "Installed UGS Candidate", current: MakeCurrent(), source: unrealGameSyncSource));

			Assert.Empty(((IToolCatalog)catalog).Items);
		}

		[Fact]
		public void SetMarketplaceToolsKeepsCachedRowsForNonPrunableSource()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId cachedId = new ToolId("cached-horde-tool");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			catalog.SetMarketplaceTools(
				new[] { MakeTool(cachedId, "Cached Horde Tool", latest: MakeMarketplaceDeployment(), source: hordeSource) },
				new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind>());
			catalog.UpdateMainThread();

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == cachedId);
			Assert.Equal("Cached Horde Tool", item.Name);
			Assert.NotNull(item.Latest);
		}

		[Fact]
		public void SetMarketplaceToolsPrunesCachedRowsForPrunableSource()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId cachedId = new ToolId("cached-horde-tool");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");

			catalog.SetMarketplaceTools(
				new[] { MakeTool(cachedId, "Cached Horde Tool", latest: MakeMarketplaceDeployment(), source: hordeSource) },
				new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			Assert.DoesNotContain(((IToolCatalog)catalog).Items, x => x.Id == cachedId);
		}

		[Fact]
		public async Task AuthoritativePruneRetainsInFlightFreshInstallAndDurableRootAfterCompletion()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("in-flight-fresh-install-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000076"));
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			TaskCompletionSource extractStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExtract = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, "2.0")
			{
				ExtractAsync = async (_, cancellationToken) =>
				{
					extractStarted.TrySetResult();
					await releaseExtract.Task.WaitAsync(cancellationToken);
					throw new InvalidOperationException("The test install ends after the authoritative prune race.");
				},
			};

			await using (catalog)
			{
				catalog.AutoUpdate = false;
				catalog.SetMarketplaceTools(
					new[] { MakeTool(toolId, "In-Flight Fresh Install", latest: deployment, source: hordeSource) },
					new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();

				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				object deploymentTask = GetDeploymentTask(catalog, toolId);
				try
				{
					await extractStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
					catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
					catalog.UpdateMainThread();

					IToolCatalogItem retainedItem = Assert.Single(((IToolCatalog)catalog).Items);
					Assert.Equal(toolId, retainedItem.Id);
					Assert.Null(retainedItem.Latest);
					Assert.NotNull(retainedItem.Pending);
					Assert.Equal(hordeSource, retainedItem.Source);
				}
				finally
				{
					releaseExtract.TrySetResult();
					await WaitForDeploymentTaskAsync(deploymentTask);
				}

				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();

				IToolCatalogItem durableRootItem = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Equal(toolId, durableRootItem.Id);
				Assert.Null(durableRootItem.Current);
				Assert.Null(durableRootItem.Latest);
				Assert.True(durableRootItem.Pending?.Failed);
				Assert.Equal(_toolsDir.FullName, durableRootItem.ManagedToolsRoot);
			}
		}

		[Fact]
		public async Task PrunedCatalogItemDoesNotRemainInProfileCache()
		{
			// Capture a context that drops posted updates so the cache remains populated until the explicit flush below.
			SynchronizationContext.SetSynchronizationContext(new SuppressingSynchronizationContext());
			ToolCatalog catalog;
			try
			{
				catalog = CreateCatalog();
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(null);
			}
			await using (catalog)
			{
				ToolId toolId = new ToolId("pruned-tool");
				ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
				ToolConfig config = new ToolConfig
				{
					RunCommand = new ToolCommand { Name = "Profile", FileName = "Tool.exe" }
				};

				catalog.SetMarketplaceTools(
					new[] { MakeTool(toolId, "Pruned Tool", current: MakeCurrent(config: config), source: hordeSource) },
					new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(((IToolCatalog)catalog).Items.Single());
				Assert.Single(item.GetProfiles());
				Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> profileCache =
					(Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>)typeof(ToolCatalog)
						.GetField("_mainThreadProfileCache", BindingFlags.Instance | BindingFlags.NonPublic)!
						.GetValue(catalog)!;
				Assert.True(profileCache.ContainsKey(toolId));

				MethodInfo uninstallMethod = typeof(ToolCatalog).GetMethod("UninstallWithResultAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				object operationContext = Activator.CreateInstance(uninstallMethod.GetParameters()[1].ParameterType, nonPublic: true)!;
				Task uninstallTask = Assert.IsAssignableFrom<Task>(uninstallMethod.Invoke(catalog, new object[] { item, operationContext, CancellationToken.None }));
				await uninstallTask;
				object uninstallResult = uninstallTask.GetType().GetProperty("Result")!.GetValue(uninstallTask)!;
				Assert.True((bool)uninstallResult.GetType().GetProperty("Success")!.GetValue(uninstallResult)!);

				catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
				catalog.UpdateMainThread();

				Assert.False(profileCache.ContainsKey(toolId));
			}
		}

		[Fact]
		public void SetMarketplaceToolsRenameReordersMainThreadItemsByCurrentNames()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId firstId = new ToolId("first");
			ToolId secondId = new ToolId("second");

			ApplyAndFlush(catalog,
				MakeTool(firstId, "Alpha"),
				MakeTool(secondId, "Bravo"));
			ApplyAndFlush(catalog,
				MakeTool(firstId, "Zulu"),
				MakeTool(secondId, "Bravo"));

			Assert.Equal(new[] { "Bravo", "Zulu" }, ((IToolCatalog)catalog).Items.Select(item => item.Name));
		}

		[Fact]
		public void ThrowingChangeSubscribersDoNotBlockOtherSubscribers()
		{
			// One broken UI or extension subscriber must not suppress the same update for every other subscriber.
			ToolId toolId = new ToolId("subscriber-isolation");
			ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Original Name"));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int catalogNotifications = 0;
			int itemNotifications = 0;
			catalog.OnItemsChanged += () => throw new InvalidOperationException("Broken catalog subscriber.");
			catalog.OnItemsChanged += () => catalogNotifications++;
			item.OnItemChanged += () => throw new InvalidOperationException("Broken item subscriber.");
			item.OnItemChanged += () => itemNotifications++;

			Exception? exception = Record.Exception(() =>
			{
				catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "Updated Name") });
				catalog.UpdateMainThread();
			});

			Assert.Null(exception);
			Assert.Equal(1, catalogNotifications);
			Assert.Equal(1, itemNotifications);
			Assert.Equal("Updated Name", item.Name);
		}

		[Fact]
		public void UnchangedMarketplacePollRaisesNoChangeNotifications()
		{
			// Each poll builds new deployment delegates, dependency lists and icon arrays. Reporting those as changes
			// rebuilt the Tools view for every tool on every refresh and blocked the UI thread.
			ToolId toolId = new ToolId("unchanged-poll");
			ToolId dependencyId = new ToolId("unchanged-poll-dependency");
			MarketplaceTool Poll() => MakeTool(toolId, "LaunchIt", deps: new[] { dependencyId }, latest: MakeMarketplaceDeployment()) with { IconData = new byte[] { 1, 2, 3 } };
			ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, Poll(), MakeTool(dependencyId, "Coordinator"));
			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(candidate => candidate.Id == toolId);
			int catalogNotifications = 0;
			int itemNotifications = 0;
			catalog.OnItemsChanged += () => catalogNotifications++;
			item.OnItemChanged += () => itemNotifications++;

			ApplyAndFlush(catalog, Poll(), MakeTool(dependencyId, "Coordinator"));

			Assert.Equal(0, catalogNotifications);
			Assert.Equal(0, itemNotifications);
		}

		[Theory]
		[InlineData("000000000000000000000004", "1.0")]
		[InlineData("000000000000000000000002", "1.1")]
		public void MarketplacePollWithNewDeploymentRaisesItemChange(string deploymentId, string version)
		{
			// Unchanged polls are detected by deployment id and version, so a change to either must still reach the UI.
			ToolId toolId = new ToolId("new-release");
			ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: MakeMarketplaceDeployment()));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int itemNotifications = 0;
			item.OnItemChanged += () => itemNotifications++;

			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: MakeMarketplaceDeployment(deploymentId, version)));

			Assert.Equal(1, itemNotifications);
			Assert.Equal(new ToolDeploymentId(BinaryId.Parse(deploymentId)), item.Latest?.Id);
			Assert.Equal(version, item.Latest?.Version);
		}

		[Fact]
		public void MarketplacePollWithNewIconRaisesItemChange()
		{
			// Equal icon bytes keep the old array to skip unchanged polls, so different bytes must still replace it.
			ToolId toolId = new ToolId("new-icon");
			ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt") with { IconData = new byte[] { 1, 2, 3 } });
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int itemNotifications = 0;
			item.OnItemChanged += () => itemNotifications++;

			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt") with { IconData = new byte[] { 1, 2, 4 } });

			Assert.Equal(1, itemNotifications);
			Assert.Equal(new byte[] { 1, 2, 4 }, item.MarketplaceIcon);
		}

		[Fact]
		public void SetMarketplaceToolsNoDependenciesAllItemsHaveEmptyRequiredBy()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId aId = new ToolId("a");
			ToolId bId = new ToolId("b");

			ApplyAndFlush(catalog,
				MakeTool(aId, "Alpha"),
				MakeTool(bId, "Bravo"));

			IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
			Assert.True(items.Count >= 2, $"Expected >=2 items but found {items.Count}: [{String.Join(", ", items.Select(i => i.Id.ToString()))}]");
			IToolCatalogItem alpha = items.Single(i => i.Id == aId);
			IToolCatalogItem bravo = items.Single(i => i.Id == bId);
			Assert.Empty(alpha.RequiredByNames);
			Assert.Empty(bravo.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsInstalledConsumerPopulatesRequiredByOnProvider()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			// RequiredBy only includes installed consumers.
			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Equal(new[] { "Consumer" }, provider.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsUninstalledConsumerDoesNotPopulateRequiredBy()
		{
			// Dependency declarations from uninstalled tools should not block removal.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: null, deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Empty(provider.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsMultipleConsumersAllRecordedOnProvider()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId c1 = new ToolId("consumer-one");
			ToolId c2 = new ToolId("consumer-two");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(c1, "ConsumerOne", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(c2, "ConsumerTwo", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));

			IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(i => i.Id == providerId);
			Assert.Contains("ConsumerOne", provider.RequiredByNames);
			Assert.Contains("ConsumerTwo", provider.RequiredByNames);
			Assert.Equal(2, provider.RequiredByNames.Count);
		}

		[Fact]
		public void SetMarketplaceToolsConsumerWithMultipleDepsPopulatesAllProviders()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId p1 = new ToolId("provider-one");
			ToolId p2 = new ToolId("provider-two");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { p1, p2 }),
				MakeTool(p1, "ProviderOne"),
				MakeTool(p2, "ProviderTwo"));

			IToolCatalogItem p1Item = ((IToolCatalog)catalog).Items.Single(i => i.Id == p1);
			IToolCatalogItem p2Item = ((IToolCatalog)catalog).Items.Single(i => i.Id == p2);
			Assert.Equal(new[] { "Consumer" }, p1Item.RequiredByNames);
			Assert.Equal(new[] { "Consumer" }, p2Item.RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsTransitivelyInstalledChainOnlyDirectRequirersListed()
		{
			// Reverse dependencies are direct only: A -> B -> C does not make A require C.
			ToolCatalog catalog = CreateCatalog();
			ToolId aId = new ToolId("a");
			ToolId bId = new ToolId("b");
			ToolId cId = new ToolId("c");

			ApplyAndFlush(catalog,
				MakeTool(aId, "Atop",   current: MakeCurrent(), deps: new[] { bId }),
				MakeTool(bId, "Bridge", current: MakeCurrent(), deps: new[] { cId }),
				MakeTool(cId, "Cellar", current: MakeCurrent()));

			Assert.Empty(((IToolCatalog)catalog).Items.Single(i => i.Id == aId).RequiredByNames);
			Assert.Equal(new[] { "Atop" }, ((IToolCatalog)catalog).Items.Single(i => i.Id == bId).RequiredByNames);
			Assert.Equal(new[] { "Bridge" }, ((IToolCatalog)catalog).Items.Single(i => i.Id == cId).RequiredByNames);
		}

		[Fact]
		public void SetMarketplaceToolsReplacingToolsRecomputesRequiredByFromScratch()
		{
			// Re-applying marketplace tools must clear stale RequiredBy state.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId providerId = new ToolId("provider");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { providerId }),
				MakeTool(providerId, "Provider"));
			Assert.Equal(new[] { "Consumer" },
				((IToolCatalog)catalog).Items.Single(i => i.Id == providerId).RequiredByNames);

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: null),
				MakeTool(providerId, "Provider"));
			Assert.Empty(((IToolCatalog)catalog).Items.Single(i => i.Id == providerId).RequiredByNames);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task QueueUninstallUsesWorkerDependencyTruthWhenMainThreadSnapshotIsStale(bool workerHasDependent)
		{
			ToolId providerId = new ToolId("queue-worker-truth-provider");
			ToolId consumerId = new ToolId("queue-worker-truth-consumer");
			bool mainThreadHasDependent = !workerHasDependent;
			SynchronizationContext? previousSynchronizationContext = SynchronizationContext.Current;
			ToolCatalog catalog;
			try
			{
				SynchronizationContext.SetSynchronizationContext(new SuppressingSynchronizationContext());
				catalog = CreateCatalog(() => { });
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousSynchronizationContext);
			}

			await using (catalog)
			{
				catalog.SetMarketplaceTools(new[]
				{
					MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: mainThreadHasDependent ? new[] { providerId } : null),
					MakeTool(providerId, "Provider", current: MakeCurrent()),
				});
				catalog.UpdateMainThread();

				IToolCatalogItem provider = ((IToolCatalog)catalog).Items.Single(item => item.Id == providerId);
				Assert.Equal(mainThreadHasDependent, provider.RequiredByNames.Count > 0);

				catalog.SetMarketplaceTools(new[]
				{
					MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: workerHasDependent ? new[] { providerId } : null),
					MakeTool(providerId, "Provider", current: MakeCurrent()),
				});
				Assert.Equal(mainThreadHasDependent, provider.RequiredByNames.Count > 0);

				provider.Uninstall();
				object? deploymentTask = GetDeploymentTaskOrNull(catalog, providerId);
				if (workerHasDependent)
				{
					Assert.Null(deploymentTask);
					Assert.NotNull(provider.Current);
				}
				else
				{
					object queuedDeploymentTask = deploymentTask ?? throw new InvalidOperationException("The current worker state permits removal, so the uninstall task must be queued.");
					await WaitForDeploymentTaskAsync(queuedDeploymentTask);
					catalog.UpdateMainThread();
					Assert.Null(provider.Current);
				}
			}
		}

		[Fact]
		public void SetMarketplaceToolsDependencyOnUnknownToolIsTolerated()
		{
			// Unknown dependency IDs should not create phantom catalog items or crash.
			ToolCatalog catalog = CreateCatalog();
			ToolId consumerId = new ToolId("consumer");
			ToolId unknownId = new ToolId("never-registered");

			ApplyAndFlush(catalog,
				MakeTool(consumerId, "Consumer", current: MakeCurrent(), deps: new[] { unknownId }));

			IToolCatalogItem consumer = ((IToolCatalog)catalog).Items.Single(i => i.Id == consumerId);
			Assert.Empty(consumer.RequiredByNames);
			Assert.DoesNotContain(((IToolCatalog)catalog).Items, i => i.Id == unknownId);
		}

		[Fact]
		public void ToolConfigDeserializesToolExtensions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions
			{
				PropertyNameCaseInsensitive = true,
				AllowTrailingCommas = true,
				ReadCommentHandling = JsonCommentHandling.Skip,
			};
			string json = "{ \"toolExtensions\": [ { \"host\": \"sampleHost\", \"kind\": \"samplePlugin\", \"id\": \"sample-extension\", \"displayName\": \"Sample Extension\", \"policy\": \"recommended\", \"management\": \"informational\" } ] }";

			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(json, options)!;

			Assert.NotNull(config.ToolExtensions);
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("sampleHost", extension.Host);
			Assert.Equal("samplePlugin", extension.Kind);
			Assert.Equal("sample-extension", extension.Id);
			Assert.Equal("Sample Extension", extension.DisplayName);
			Assert.Equal("recommended", extension.Policy);
			Assert.Equal("informational", extension.Management);
		}

		[Fact]
		public void SetMarketplaceToolsInstalledToolProjectsToolExtensions()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("producer");
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "sampleHost",
						Kind = "samplePlugin",
						Id = "sample-extension",
						DisplayName = "Sample Extension",
						Icon = "icons/sample-extension.png",
						Policy = "recommended",
						Management = "informational",
					}
				},
			};

			ApplyAndFlush(catalog, MakeTool(toolId, "Producer", current: MakeCurrent(config: config)));

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(i => i.Id == toolId);
			ToolExtensionInfo extension = Assert.Single(item.ToolExtensions);
			Assert.Equal(toolId, extension.ToolId);
			Assert.Equal("Producer", extension.ToolName);
			Assert.NotNull(extension.ToolDir);
			Assert.Equal(DirectoryReference.Combine(_tempRoot, "Current").FullName, extension.ToolDir.FullName);
			Assert.Equal("sampleHost", extension.Host);
			Assert.Equal("samplePlugin", extension.Kind);
			Assert.Equal("sample-extension", extension.Id);
			Assert.Equal("Sample Extension", extension.DisplayName);
			Assert.Equal("icons/sample-extension.png", extension.Icon);
			Assert.Equal("recommended", extension.Policy);
			Assert.Equal("informational", extension.Management);
		}

		[Fact]
		public void SetMarketplaceToolsToolExtensionParametersTolerateCaseCollisions()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("producer");
			Dictionary<string, string> parameters = new Dictionary<string, string>
			{
				["scope"] = "user",
				["Scope"] = "project",
			};
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "sampleHost",
						Kind = "samplePlugin",
						Id = "sample-extension",
						Parameters = parameters,
					}
				},
			};

			ApplyAndFlush(catalog, MakeTool(toolId, "Producer", current: MakeCurrent(config: config)));

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(i => i.Id == toolId);
			ToolExtensionInfo extension = Assert.Single(item.ToolExtensions);
			Assert.Single(extension.Parameters);
			Assert.True(extension.Parameters.ContainsKey("scope"));
			Assert.True(extension.Parameters.ContainsKey("Scope"));

			// The manifest is malformed, so the surviving value is not meaningful. The important behavior is that projection collapses case variants without throwing.
			Assert.Contains(extension.Parameters["scope"], new[] { "user", "project" });
		}

		[Fact]
		public void SetMarketplaceToolsUninstalledToolHasNoToolExtensions()
		{
			ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("producer");

			ApplyAndFlush(catalog, MakeTool(toolId, "Producer"));

			IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(i => i.Id == toolId);
			Assert.Empty(item.ToolExtensions);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task MsiInstallIntentIsDurableBeforeProcessStart(bool isManifestMsi)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			string expectedProductCode = isManifestMsi ? ManifestProductCode : LegacyMsiProductCode;
			ToolId toolId = new ToolId($"msi-install-intent-{isManifestMsi}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse(isManifestMsi ? "000000000000000000000151" : "000000000000000000000152"));
			bool intentWasDurablyWritten = false;
			bool runnerSawDurableIntent = false;
			bool installed = false;
			int stateWrites = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref runnerSawDurableIntent, Volatile.Read(ref intentWasDurablyWritten));
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(expectedProductCode, isManifestMsi ? UpgradeCode : null, "1.0.0");
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				Interlocked.Increment(ref stateWrites);
				using JsonDocument document = JsonDocument.Parse(data);
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				if (savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent))
				{
					Assert.Equal((int)MsiLifecycleOperation.Install, intent.GetProperty("operation").GetInt32());
					Assert.Equal(expectedProductCode, intent.GetProperty("expectedProductCode").GetString());
					Assert.Equal(deploymentId.Id.ToString(), intent.GetProperty("deploymentId").GetString());
					Volatile.Write(ref intentWasDurablyWritten, true);
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, productCode => productCode == expectedProductCode && Volatile.Read(ref installed), () => true, () => TestSystemMsiExecPath, stateWriter: stateWriter, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
			{
				if (isManifestMsi)
				{
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode);
				}
				else
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
				}
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "MSI Install Intent", latest: deployment, msiProductId: isManifestMsi ? null : LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(Volatile.Read(ref runnerSawDurableIntent));
			Assert.Equal(2, Volatile.Read(ref stateWrites));
			Assert.NotNull(item.Current);
		}

		[Fact]
		public async Task MsiUpdateIntentIncludesPreviousProductAndUpgradeCode()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string UserSid = "S-1-5-21-1000";
			ToolId toolId = new ToolId("msi-update-intent-identity");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000154"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000155"));
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiUpgradeCode: UpgradeCode,
				CurrentMsiInstallContext: MsiInstallContext.UserManaged,
				CurrentMsiUserSid: UserSid,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			DirectoryReference previousToolDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(previousToolDirectory, "Toolbox.json"), "{}");

			bool installed = false;
			bool sawExpectedIntent = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.0.0");
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				using JsonDocument document = JsonDocument.Parse(data);
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				if (savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent))
				{
					bool hasPreviousProductCode = intent.TryGetProperty("previousProductCode", out JsonElement previousProductCode);
					bool hasDeclaredUpgradeCode = intent.TryGetProperty("declaredUpgradeCode", out JsonElement declaredUpgradeCode);
					bool hasIntendedInstallContext = intent.TryGetProperty("intendedInstallContext", out JsonElement intendedInstallContext);
					bool hasIntendedUserSid = intent.TryGetProperty("intendedUserSid", out JsonElement intendedUserSid);
					Volatile.Write(ref sawExpectedIntent, intent.GetProperty("operation").GetInt32() == (int)MsiLifecycleOperation.Update
						&& String.Equals(intent.GetProperty("expectedProductCode").GetString(), ManifestProductCode, StringComparison.Ordinal)
						&& hasPreviousProductCode
						&& String.Equals(previousProductCode.GetString(), PreviousManifestProductCode, StringComparison.Ordinal)
						&& hasDeclaredUpgradeCode
						&& String.Equals(declaredUpgradeCode.GetString(), UpgradeCode, StringComparison.Ordinal)
						&& hasIntendedInstallContext
						&& intendedInstallContext.GetInt32() == (int)MsiInstallContext.UserManaged
						&& hasIntendedUserSid
						&& String.Equals(intendedUserSid.GetString(), UserSid, StringComparison.Ordinal));
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && Volatile.Read(ref installed)), () => true, () => TestSystemMsiExecPath, stateWriter: stateWriter, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "MSI Update Intent", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(Volatile.Read(ref sawExpectedIntent));
			Assert.Equal(deploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
		}

		[Fact]
		public async Task SuccessfulManifestMsiInstallPersistsResolvedRegistrationIdentity()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string UserSid = "S-1-5-21-1000";
			ToolId toolId = new ToolId("manifest-msi-resolved-registration-identity");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000176"));
			bool installed = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.True(Volatile.Read(ref installed));
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				Assert.Null(context);
				Assert.Null(userSid);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.UserManaged, UserSid));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI resolved registration identity", latest: deployment));

			Assert.Single(((IToolCatalog)catalog).Items).Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.Equal(UpgradeCode, savedItem.GetProperty("currentMsiUpgradeCode").GetString());
			Assert.Equal((int)MsiInstallContext.UserManaged, savedItem.GetProperty("currentMsiInstallContext").GetInt32());
			Assert.Equal(UserSid, savedItem.GetProperty("currentMsiUserSid").GetString());
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task MsiUninstallIntentIsDurableBeforeProcessStart(bool isManifestMsi)
		{
			string expectedProductCode = isManifestMsi ? ManifestProductCode : LegacyMsiProductCode;
			ToolId toolId = new ToolId($"msi-uninstall-intent-{isManifestMsi}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse(isManifestMsi ? "000000000000000000000156" : "000000000000000000000157"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: isManifestMsi ? ManifestProductCode : null,
				CurrentMsiManualInstall: isManifestMsi ? false : null,
				CurrentMsiRequiresElevation: isManifestMsi ? false : null,
				MsiProductId: isManifestMsi ? null : LegacyMsiProductCode));
			DirectoryReference currentToolDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(currentToolDirectory, "Toolbox.json"), "{}");

			bool installed = true;
			bool intentWasDurablyWritten = false;
			bool runnerSawDurableIntent = false;
			int stateWrites = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref runnerSawDurableIntent, Volatile.Read(ref intentWasDurablyWritten));
				Volatile.Write(ref installed, false);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				Interlocked.Increment(ref stateWrites);
				using JsonDocument document = JsonDocument.Parse(data);
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				if (savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent))
				{
					Volatile.Write(ref intentWasDurablyWritten, intent.GetProperty("operation").GetInt32() == (int)MsiLifecycleOperation.Uninstall
						&& String.Equals(intent.GetProperty("expectedProductCode").GetString(), expectedProductCode, StringComparison.Ordinal));
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, productCode => productCode == expectedProductCode && Volatile.Read(ref installed), () => true, () => TestSystemMsiExecPath, stateWriter: stateWriter);
			ApplyAndFlush(catalog, MakeTool(toolId, "MSI Uninstall Intent", msiProductId: isManifestMsi ? null : LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(Volatile.Read(ref runnerSawDurableIntent));
			Assert.Equal(2, Volatile.Read(ref stateWrites));
			Assert.Null(item.Current);
		}

		[Theory]
		[InlineData(1602, true)]
		[InlineData(1602, false)]
		[InlineData(1603, false)]
		[InlineData(1618, false)]
		public async Task CompletedFailedManifestMsiUninstallCanRetryBeforeAndAfterRestart(int exitCode, bool cancelled)
		{
			ToolId toolId = new ToolId("manifest-msi-retry-failed-uninstall");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000178"));
			WriteState(new PersistedToolState(toolId, deploymentId, CurrentMsiProductCode: ManifestProductCode,
				CurrentMsiManualInstall: false, CurrentMsiRequiresElevation: false));
			DirectoryReference directory = CreateManagedStagingDirectory(toolId, deploymentId);
			WriteManifestMsi(directory.ToDirectoryInfo(), "Toolbox.json", "declared.msi", ManifestProductCode);
			bool registered = true;
			int runnerCalls = 0;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				if (Interlocked.Increment(ref runnerCalls) <= 2)
				{
					return Task.FromResult(new MsiProcessResult(true, true, cancelled, exitCode, null));
				}
				registered = false;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Removal must use persisted MSI identity.");
			};
			await using (ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedReader, _ => registered,
				() => true, () => TestSystemMsiExecPath, () => Interlocked.Increment(ref cleanupCalls)))
			{
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Uninstall();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.Equal(deploymentId, item.Current?.Id);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(cancelled ? "Uninstall cancelled." : $"Uninstall failed ({exitCode}).", item.Pending?.Message);
				Assert.Null(item.LifecycleError);
				Assert.Equal(0, cleanupCalls);
				Assert.Equal(1, runnerCalls);
				item.Uninstall();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.Equal(2, runnerCalls);
				Assert.Equal(deploymentId, item.Current?.Id);
				Assert.True(item.Pending?.Failed);
				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
				Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			}
			await using (ToolCatalog restarted = CreateCatalogWithMsiSeams(runner, unusedReader, _ => registered,
				() => true, () => TestSystemMsiExecPath, () => Interlocked.Increment(ref cleanupCalls)))
			{
				IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
				Assert.Equal(deploymentId, item.Current?.Id);
				Assert.Null(item.LifecycleError);
				item.Uninstall();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(restarted, toolId));
				restarted.UpdateMainThread();
				Assert.Null(item.Current);
				Assert.Equal(3, runnerCalls);
				Assert.Equal(1, cleanupCalls);
			}
		}

		[Theory]
		[InlineData("success-but-installed")]
		[InlineData("reboot-required")]
		[InlineData("unexpected-exit")]
		[InlineData("terminal-unobserved")]
		[InlineData("process-failure")]
		[InlineData("product-changed")]
		[InlineData("context-changed")]
		[InlineData("user-changed")]
		[InlineData("query-failed")]
		[InlineData("ambiguous")]
		[InlineData("save-failed")]
		public async Task UncertainManifestMsiUninstallRemainsBlocked(string outcome)
		{
			ToolId toolId = new ToolId("manifest-msi-uncertain-uninstall");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000178"));
			WriteState(new PersistedToolState(toolId, deploymentId, CurrentMsiProductCode: ManifestProductCode,
				CurrentMsiManualInstall: false, CurrentMsiRequiresElevation: false));
			DirectoryReference directory = CreateManagedStagingDirectory(toolId, deploymentId);
			WriteManifestMsi(directory.ToDirectoryInfo(), "Toolbox.json", "declared.msi", ManifestProductCode);
			int runnerCalls = 0;
			int writes = 0;
			MsiProductInstance original = new MsiProductInstance(ManifestProductCode, MsiInstallContext.UserUnmanaged, "S-1-5-21-1000");
			MsiProductResolver resolver = (_, _, _, _) =>
			{
				if (runnerCalls > 0)
				{
					return outcome switch
					{
						"product-changed" => new MsiProductResolution(MsiProductResolutionStatus.Installed, original with { ProductCode = PreviousManifestProductCode }),
						"context-changed" => new MsiProductResolution(MsiProductResolutionStatus.Installed, original with { Context = MsiInstallContext.UserManaged }),
						"user-changed" => new MsiProductResolution(MsiProductResolutionStatus.Installed, original with { UserSid = "S-1-5-21-2000" }),
						"query-failed" => new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null),
						"ambiguous" => new MsiProductResolution(MsiProductResolutionStatus.Ambiguous, null),
						_ => new MsiProductResolution(MsiProductResolutionStatus.Installed, original),
					};
				}
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, original);
			};
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				int exitCode = outcome switch { "success-but-installed" => 0, "reboot-required" => 3010, "unexpected-exit" => 1, _ => 1603 };
				return Task.FromResult(new MsiProcessResult(true, outcome != "terminal-unobserved", false, exitCode,
					outcome == "process-failure" ? new IOException("Result unavailable") : null));
			};
			CatalogStateWriter writer = (file, data, _) =>
			{
				if (Interlocked.Increment(ref writes) > 1 && outcome == "save-failed")
				{
					throw new IOException("Cannot save terminal result");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			}, _ => true, () => true, () => TestSystemMsiExecPath, stateWriter: writer, msiProductResolver: resolver);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.NotNull(item.Current);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.True(Assert.Single(document.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Equal(1, runnerCalls);
		}

		[Fact]
		public async Task SuccessfulManifestMsiUninstallClearsCompleteLifecycleState()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string UserSid = "S-1-5-21-1000";
			ToolId toolId = new ToolId("manifest-msi-uninstall-terminal-state");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000178"));
			DirectoryReference toolDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			WriteManifestMsi(toolDirectory.ToDirectoryInfo(), "Toolbox.json", "nested/declared.msi", ManifestProductCode, manualInstall: true, requiresElevation: true, upgradeCode: UpgradeCode, windowsMsiProductVersion: true);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Manifest MSI uninstall terminal state",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = UpgradeCode,
						currentMsiInstallContext = (int)MsiInstallContext.UserManaged,
						currentMsiUserSid = UserSid,
						currentMsiManualInstall = true,
						currentMsiRequiresElevation = true,
					},
				},
			}));

			bool registered = true;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref registered, false);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiProductResolver resolver = (_, _, _, _) => Volatile.Read(ref registered)
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.UserManaged, UserSid))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MsiProductVersionReader versionReader = _ => "1.0.0";

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Removal must not inspect the MSI package.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver, msiProductVersionReader: versionReader);
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI uninstall terminal state", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal("1.0.0", item.ObservedVersion);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Null(item.Current);
			Assert.Null(item.ObservedVersion);
			object workerState = item.GetType().GetField("_state", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!.GetValue(item)!;
			Assert.False((bool)workerState.GetType().GetProperty("IsManifestMsi")!.GetValue(workerState)!);
			Assert.False((bool)workerState.GetType().GetProperty("HasValidManifestMsiPolicy")!.GetValue(workerState)!);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiUpgradeCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiInstallContext", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiUserSid", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
			Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task ManifestMsiUninstallTerminalWriteFailureRestoresDurableIntent()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("manifest-msi-uninstall-terminal-write-failure");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000184"));
			DirectoryReference toolDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			WriteManifestMsi(toolDirectory.ToDirectoryInfo(), "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Manifest MSI uninstall terminal write failure",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = UpgradeCode,
						currentMsiInstallContext = (int)MsiInstallContext.Machine,
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
					},
				},
			}));

			bool registered = true;
			bool blockResolver = false;
			TaskCompletionSource resolverEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim releaseResolver = new ManualResetEventSlim();
			bool allowSave = false;
			int runnerCalls = 0;
			int stateWrites = 0;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				Volatile.Write(ref registered, false);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiProductResolver resolver = (_, _, _, _) =>
			{
				if (Volatile.Read(ref blockResolver))
				{
					resolverEntered.TrySetResult();
					if (!releaseResolver.Wait(TimeSpan.FromSeconds(20)))
					{
						throw new TimeoutException("The test did not release MSI validation.");
					}
				}
				return Volatile.Read(ref registered)
					? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
					: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				if (Interlocked.Increment(ref stateWrites) == 1 || allowSave)
				{
					FileReference.WriteAllBytes(file, data);
					return Task.CompletedTask;
				}
				return Task.FromException(new IOException("The terminal uninstall state write failed."));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Removal must not inspect the MSI package.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, requestCleanup: () => Interlocked.Increment(ref cleanupCalls), stateWriter: stateWriter, msiProductResolver: resolver);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(2, Volatile.Read(ref stateWrites));
			Assert.Equal(0, Volatile.Read(ref cleanupCalls));
			Assert.Equal("The deployment state could not be saved.", item.Pending?.Message);
			Assert.Equal(deploymentId, item.Current?.Id);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("msiLifecycleIntent").GetProperty("deploymentId").GetString());
			Assert.True(item.CanRetrySaving);
			allowSave = true;
			registered = true;
			await item.RetrySavingAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			Assert.Equal(deploymentId, item.Current?.Id);
			Assert.Equal(2, stateWrites);
			Assert.Equal(0, cleanupCalls);
			registered = false;
			Volatile.Write(ref blockResolver, true);
			Task retry = item.RetrySavingAsync();
			Task otherSave = Task.CompletedTask;
			try
			{
				await resolverEntered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				otherSave = SaveStateAsync(catalog);
				await otherSave.WaitAsync(TimeSpan.FromSeconds(5));
				// Unrelated persistence can finish, but the MSI intent must stay durable until validation finishes.
				using JsonDocument duringValidation = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.True(Assert.Single(duringValidation.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
				Assert.False(retry.IsCompleted);
			}
			finally
			{
				releaseResolver.Set();
				await retry;
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				await otherSave;
			}
			Assert.Null(item.Current);
			Assert.Null(item.LifecycleError);
			Assert.False(item.CanRetrySaving);
			Assert.Equal(1, runnerCalls);
			Assert.Equal(1, cleanupCalls);
			using JsonDocument recovered = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement recoveredItem = Assert.Single(recovered.RootElement.GetProperty("items").EnumerateArray());
			Assert.False(recoveredItem.TryGetProperty("msiLifecycleIntent", out _));
			Assert.Equal(JsonValueKind.Null, recoveredItem.GetProperty("current").ValueKind);
		}

		[Theory]
		[InlineData(true, false)]
		[InlineData(false, false)]
		[InlineData(true, true)]
		[InlineData(false, true)]
		public async Task IntentWriteFailureRestoresPreOperationStateAndNeverStartsMsiexec(bool isManifestMsi, bool terminalWriteFails)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			string expectedProductCode = isManifestMsi ? ManifestProductCode : LegacyMsiProductCode;
			ToolId toolId = new ToolId($"msi-intent-write-failure-{isManifestMsi}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse(isManifestMsi ? "000000000000000000000158" : "000000000000000000000159"));
			int runnerCalls = 0;
			int cleanupCalls = 0;
			int stateWrites = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(expectedProductCode, isManifestMsi ? UpgradeCode : null, "1.0.0");
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				if (Interlocked.Increment(ref stateWrites) <= (terminalWriteFails ? 2 : 1))
				{
					return Task.FromException(new IOException("The intent write failed."));
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => false, () => true, () => TestSystemMsiExecPath, requestCleanup: () => Interlocked.Increment(ref cleanupCalls), stateWriter: stateWriter, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
			{
				if (isManifestMsi)
				{
					WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode);
				}
				else
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
				}
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "MSI Intent Write Failure", latest: deployment, msiProductId: isManifestMsi ? null : LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(0, Volatile.Read(ref cleanupCalls));
			Assert.Equal(2, Volatile.Read(ref stateWrites));
			Assert.Null(item.Current);
			if (terminalWriteFails)
			{
				Assert.True(item.CanRetrySaving);
				await item.RetrySavingAsync();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				Assert.False(item.CanRetrySaving);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(3, Volatile.Read(ref stateWrites));
				Assert.Equal(0, Volatile.Read(ref runnerCalls));
				Assert.Equal(0, Volatile.Read(ref cleanupCalls));
			}
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Theory]
		[InlineData((int)MsiProductResolutionStatus.Ambiguous)]
		[InlineData((int)MsiProductResolutionStatus.Advertised)]
		[InlineData((int)MsiProductResolutionStatus.QueryFailed)]
		public async Task UncertainManifestMsiFinalVerificationBlocksFurtherLifecycle(int resolutionStatusValue)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			MsiProductResolutionStatus resolutionStatus = (MsiProductResolutionStatus)resolutionStatusValue;
			ToolId toolId = new ToolId($"uncertain-manifest-msi-final-verification-{resolutionStatus}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000185"));
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => new MsiProductResolution(resolutionStatus, null);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode));

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The package identity seam must be used.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			ApplyAndFlush(catalog, MakeTool(toolId, "Uncertain manifest MSI final verification", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.NotNull(item.LifecycleError);
			Assert.Null(item.Current);
			Assert.False(catalog.CleanupOnce());
			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task MsiInstallIntentRemainsBlockedWhenTerminalStateWriteFails()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("msi-install-intent-terminal-write-failure");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000153"));
			bool installed = false;
			int stateWrites = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.0.0");
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				if (Interlocked.Increment(ref stateWrites) == 1)
				{
					FileReference.WriteAllBytes(file, data);
					return Task.CompletedTask;
				}
				return Task.FromException(new IOException("The terminal state write failed."));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, productCode => productCode == ManifestProductCode && Volatile.Read(ref installed), () => true, () => TestSystemMsiExecPath, stateWriter: stateWriter, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "MSI Intent Terminal Write Failure", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(2, Volatile.Read(ref stateWrites));
			Assert.Equal("The deployment state could not be saved.", item.Pending?.Message);
			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object workerItems = itemsField.GetValue(catalog)!;
			object workerEntry = ((System.Collections.IEnumerable)workerItems).Cast<object>().Single();
			object workerItem = workerEntry.GetType().GetProperty("Value")!.GetValue(workerEntry)!;
			object workerState = workerItem.GetType().GetField("_state", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!.GetValue(workerItem)!;
			MsiLifecycleIntent intent = Assert.IsType<MsiLifecycleIntent>(workerState.GetType().GetProperty("MsiLifecycleIntent")!.GetValue(workerState));
			Assert.Equal(deploymentId, intent.DeploymentId);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("msiLifecycleIntent").GetProperty("deploymentId").GetString());
		}

		[Fact]
		public async Task FinalWriteFailureLeavesDurableIntentAndSkipsCleanup()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("msi-final-write-failure-skips-cleanup");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000160"));
			bool installed = false;
			int stateWrites = 0;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.0.0");
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				if (Interlocked.Increment(ref stateWrites) == 1)
				{
					FileReference.WriteAllBytes(file, data);
					return Task.CompletedTask;
				}
				return Task.FromException(new IOException("The terminal state write failed."));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, productCode => productCode == ManifestProductCode && Volatile.Read(ref installed), () => true, () => TestSystemMsiExecPath, requestCleanup: () => Interlocked.Increment(ref cleanupCalls), stateWriter: stateWriter, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "MSI Final Write Failure", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(2, Volatile.Read(ref stateWrites));
			Assert.Equal(0, Volatile.Read(ref cleanupCalls));
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("msiLifecycleIntent").GetProperty("deploymentId").GetString());
		}

		[Fact]
		public async Task LegacyMsiPackageProductCodeMismatchNeverStartsMsiexec()
		{
			ToolId toolId = new ToolId("legacy-msi-package-mismatch-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000047"));
			int runnerCalls = 0;
			int identityReads = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				Interlocked.Increment(ref identityReads);
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0");
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => true, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Legacy MSI Package Mismatch", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref identityReads));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiRemovalUsesPersistedRegistrationIdentityForResolutionAndIntent()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string UserSid = "S-1-5-21-1000";
			ToolId toolId = new ToolId("manifest-msi-removal-registration-identity");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000177"));
			DirectoryReference toolDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(toolDirectory, "Toolbox.json"), "{}");
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Manifest MSI removal registration identity",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = UpgradeCode,
						currentMsiInstallContext = (int)MsiInstallContext.UserManaged,
						currentMsiUserSid = UserSid,
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
					},
				},
			}));

			bool registered = true;
			bool durableIntentUsedIdentity = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref registered, false);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Removal must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				Assert.Equal(MsiInstallContext.UserManaged, context);
				Assert.Equal(UserSid, userSid);
				return Volatile.Read(ref registered)
					? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.UserManaged, UserSid))
					: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				using JsonDocument document = JsonDocument.Parse(data);
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				if (savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent))
				{
					Volatile.Write(ref durableIntentUsedIdentity, intent.GetProperty("intendedInstallContext").GetInt32() == (int)MsiInstallContext.UserManaged
						&& String.Equals(intent.GetProperty("intendedUserSid").GetString(), UserSid, StringComparison.Ordinal));
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, stateWriter: stateWriter, msiProductResolver: resolver);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.True(Volatile.Read(ref durableIntentUsedIdentity));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ManifestMsiPackageUpgradeCodeMismatchNeverStartsMsiexec()
		{
			const string DeclaredUpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string PackageUpgradeCode = "FFFFFFFF-1111-4222-8333-444444444444";
			ToolId toolId = new ToolId("manifest-msi-upgrade-mismatch-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000044"));
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, PackageUpgradeCode, "1.0.0");
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => true, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: DeclaredUpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Upgrade Mismatch", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task MsiAuthorityInvalidPackageVersionNeverStartsMsiexec()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("manifest-msi-invalid-version-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000045"));
			int runnerCalls = 0;
			int identityReads = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				Interlocked.Increment(ref identityReads);
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "not-a-valid-msi-version");
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => true, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode, windowsMsiProductVersion: true));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Invalid Version", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Null(item.LifecycleError);
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(1, Volatile.Read(ref identityReads));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task MsiAuthorityPackageMarketplaceVersionMismatchNeverStartsMsiexec()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("manifest-msi-version-mismatch-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000046"));
			int runnerCalls = 0;
			int identityReads = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				Interlocked.Increment(ref identityReads);
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.0.1");
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => true, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "nested/declared.msi", ManifestProductCode, upgradeCode: UpgradeCode, windowsMsiProductVersion: true));
			ApplyAndFlush(catalog, MakeTool(toolId, "Manifest MSI Version Mismatch", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Null(item.LifecycleError);
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(1, Volatile.Read(ref identityReads));
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ActiveIntentSerializesPreventsPruningAndProtectsStagingFromCleanup()
		{
			ToolId toolId = new ToolId("active-msi-intent-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000043"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Active MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = 0,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							intendedInstallContext = (int)MsiInstallContext.Machine,
						},
					},
				},
			}));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(stagingDirectory, "Toolbox.json"), "{}");

			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceKind> { ToolSourceKind.Horde });
			catalog.UpdateMainThread();

			Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(catalog.CleanupOnce());
			Assert.True(DirectoryReference.Exists(stagingDirectory));
			Assert.False(DirectoryReference.Exists(new DirectoryReference(stagingDirectory.FullName + ".dead")));
			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent));
			Assert.Equal(deploymentId.ToString(), intent.GetProperty("deploymentId").GetString());
		}

		[Fact]
		public async Task MalformedMsiIntentRemainsPersistedAndBlocksLifecycleAndCleanup()
		{
			ToolId toolId = new ToolId("malformed-msi-intent-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000161"));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(stagingDirectory, "Toolbox.json"), "{}");
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Malformed MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = "relative-root",
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			}));

			int runnerCalls = 0;
			int extractCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => false, () => true, () => TestSystemMsiExecPath);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", _ => Interlocked.Increment(ref extractCalls));
			ApplyAndFlush(catalog, MakeTool(toolId, "Malformed MSI intent", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();

			Assert.Equal(0, Volatile.Read(ref extractCalls));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal("MSI lifecycle intent is invalid.", item.LifecycleError);
			Assert.False(catalog.CleanupOnce());
			Assert.True(DirectoryReference.Exists(stagingDirectory));

			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal("relative-root", savedItem.GetProperty("msiLifecycleIntent").GetProperty("managedStagingRoot").GetString());
		}

		[Fact]
		public async Task MsiIntentWithoutOperationRemainsInvalidAndBlocksLifecycle()
		{
			ToolId toolId = new ToolId("msi-intent-without-operation");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a1"));
			await AssertInvalidMsiLifecycleIntentAsync(toolId, deploymentId, new
			{
				managedStagingRoot = _toolsDir.FullName,
				deploymentId = deploymentId.ToString(),
				marketplaceVersion = "1.0.0",
				expectedProductCode = ManifestProductCode,
			}, intent => Assert.False(intent.TryGetProperty("operation", out _)));
		}

		[Fact]
		public async Task MsiIntentWithoutDeploymentIdRemainsInvalidAndBlocksLifecycle()
		{
			ToolId toolId = new ToolId("msi-intent-without-deployment-id");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a2"));
			await AssertInvalidMsiLifecycleIntentAsync(toolId, deploymentId, new
			{
				operation = (int)MsiLifecycleOperation.Install,
				managedStagingRoot = _toolsDir.FullName,
				marketplaceVersion = "1.0.0",
				expectedProductCode = ManifestProductCode,
			}, intent => Assert.False(intent.TryGetProperty("deploymentId", out _)));
		}

		[Theory]
		[InlineData("operation")]
		[InlineData("deploymentId")]
		public async Task MsiIntentWithNullRequiredFieldRemainsInvalidAndBlocksLifecycle(string propertyName)
		{
			ToolId toolId = new ToolId("msi-intent-with-null-required-field");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001aa"));
			Dictionary<string, object?> intent = new Dictionary<string, object?>
			{
				["operation"] = (int)MsiLifecycleOperation.Install,
				["managedStagingRoot"] = _toolsDir.FullName,
				["deploymentId"] = deploymentId.ToString(),
				["marketplaceVersion"] = "1.0.0",
				["expectedProductCode"] = ManifestProductCode,
			};
			intent[propertyName] = null;

			await AssertInvalidMsiLifecycleIntentAsync(toolId, deploymentId, intent, savedIntent => Assert.False(savedIntent.TryGetProperty(propertyName, out _)));
		}

		[Fact]
		public async Task MsiIntentWithZeroDeploymentIdRemainsInvalidAndBlocksLifecycle()
		{
			ToolId toolId = new ToolId("msi-intent-with-zero-deployment-id");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a3"));
			await AssertInvalidMsiLifecycleIntentAsync(toolId, deploymentId, new
			{
				operation = (int)MsiLifecycleOperation.Install,
				managedStagingRoot = _toolsDir.FullName,
				deploymentId = default(ToolDeploymentId).ToString(),
				marketplaceVersion = "1.0.0",
				expectedProductCode = ManifestProductCode,
			}, intent => Assert.Equal(default(ToolDeploymentId).ToString(), intent.GetProperty("deploymentId").GetString()));
		}

		async Task AssertInvalidMsiLifecycleIntentAsync(ToolId toolId, ToolDeploymentId deploymentId, object intent, Action<JsonElement> assertSavedIntent)
		{
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(stagingDirectory, "Toolbox.json"), "{}");
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Invalid MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = intent,
					},
				},
			}));

			int runnerCalls = 0;
			int extractCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				return false;
			}, _ => false, () => true, () => TestSystemMsiExecPath);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0.0", _ => Interlocked.Increment(ref extractCalls));
			ApplyAndFlush(catalog, MakeTool(toolId, "Invalid MSI intent", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();

			Assert.Equal("MSI lifecycle intent is invalid.", item.LifecycleError);
			Assert.Equal(0, Volatile.Read(ref extractCalls));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.False(catalog.CleanupOnce());
			Assert.True(DirectoryReference.Exists(stagingDirectory));

			await SaveStateAsync(catalog);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			assertSavedIntent(savedItem.GetProperty("msiLifecycleIntent"));
		}

		[Fact]
		public async Task UnknownMsiTerminalExitRetainsIntentAndPoison()
		{
			ToolId toolId = new ToolId("unknown-msi-terminal-exit-tool");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000162"));
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, false, false, null, null));
			};
			MsiPackageProductCodeReader unusedProductReader = (FileReference packageFile, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam should be used.");
			};
			MsiPackageIdentityReader identityReader = (FileReference packageFile, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(LegacyMsiProductCode, null, "1.0.0");
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, unusedProductReader, _ => false, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Unknown MSI Terminal Exit", latest: deployment, msiProductId: LegacyMsiProductCode));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(item.CanRetrySaving);
			Assert.False(item.CanRecheckLocation);
			await item.RetrySavingAsync();
			await item.RecheckLocationAsync();
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			using (JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("msiLifecycleIntent").GetProperty("deploymentId").GetString());
			}

			Assert.False(item.CanRetrySaving);
			Assert.False(item.CanRecheckLocation);
			await item.RetrySavingAsync();
			await item.RecheckLocationAsync();
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			using JsonDocument finalDocument = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement finalSavedItem = Assert.Single(finalDocument.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), finalSavedItem.GetProperty("msiLifecycleIntent").GetProperty("deploymentId").GetString());
		}

		[Fact]
		public async Task StartupRecoversSuccessfulInstallBeforeManifestRead()
		{
			ToolId toolId = new ToolId("startup-successful-msi-install");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000163"));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(stagingDirectory, "Toolbox.json"), "{ invalid json");
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup successful MSI install",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							intendedInstallContext = (int)MsiInstallContext.Machine,
						},
					},
				},
			}));

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, productCode => productCode == ManifestProductCode, () => true, () => TestSystemMsiExecPath);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentId, current.Id);
			Assert.Null(current.Dir);
			Assert.NotNull(item.LifecycleError);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task StartupRecoversFreshInstallWithOneDiscoveredContext()
		{
			const string UserSid = "S-1-5-21-1000";
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("startup-fresh-msi-user-context");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000164"));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			WriteManifestMsi(new DirectoryInfo(stagingDirectory.FullName), "Toolbox.json", "nested/installer.msi", ManifestProductCode, manualInstall: true, requiresElevation: true, upgradeCode: UpgradeCode);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup fresh MSI user context",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							declaredUpgradeCode = UpgradeCode,
						},
					},
				},
			}));

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				Assert.Null(context);
				Assert.Null(userSid);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.UserManaged, UserSid));
			};

			{
				await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);

				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Equal(deploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
				Assert.Null(item.LifecycleError);
				Assert.True(item.Current.Config.ManualInstall);
				Assert.True(item.Current.Config.RequiresElevation);

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal((int)MsiInstallContext.UserManaged, savedItem.GetProperty("currentMsiInstallContext").GetInt32());
				Assert.Equal(UserSid, savedItem.GetProperty("currentMsiUserSid").GetString());
				Assert.True(savedItem.GetProperty("currentMsiManualInstall").GetBoolean());
				Assert.True(savedItem.GetProperty("currentMsiRequiresElevation").GetBoolean());
				Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
			}

			await using ToolCatalog restartedCatalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("Restart must not resolve an MSI without a lifecycle intent."), () => true, () => TestSystemMsiExecPath);
			IToolCatalogItem restartedItem = Assert.Single(((IToolCatalog)restartedCatalog).Items);
			Assert.Equal(deploymentId, Assert.IsType<CurrentToolDeploymentInfo>(restartedItem.Current).Id);
			Assert.True(restartedItem.Current.Config.ManualInstall);
			Assert.True(restartedItem.Current.Config.RequiresElevation);
		}

		[Fact]
		public async Task StartupRetainsFreshInstallIntentWhenContextDiscoveryIsAmbiguous()
		{
			ToolId toolId = new ToolId("startup-ambiguous-msi-user-context");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000167"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup ambiguous MSI user context",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			}));

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(ManifestProductCode, productCode);
				return new MsiProductResolution(MsiProductResolutionStatus.Ambiguous, null);
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			JsonElement intent = savedItem.GetProperty("msiLifecycleIntent");
			Assert.Equal((int)MsiLifecycleOperation.Install, intent.GetProperty("operation").GetInt32());
			Assert.Equal(_toolsDir.FullName, intent.GetProperty("managedStagingRoot").GetString());
			Assert.Equal(deploymentId.Id.ToString(), intent.GetProperty("deploymentId").GetString());
		}

		[Fact]
		public async Task StartupRetainsFreshInstallIntentWhenOnlyRelatedProductIsInstalled()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("startup-related-msi-product");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001ae"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup related MSI product",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							declaredUpgradeCode = UpgradeCode,
						},
					},
				},
			}));

			MsiProductResolver resolver = (productCode, upgradeCode, _, _) =>
			{
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(PreviousManifestProductCode, MsiInstallContext.Machine, null));
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process."),
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
				},
				_ => throw new InvalidOperationException("The explicit resolver must be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiProductResolver: resolver);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);
			Assert.Equal("MSI lifecycle recovery is required.", item.LifecycleError);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("msiLifecycleIntent").GetProperty("expectedProductCode").GetString());
		}

		[Fact]
		public async Task StartupRecoversOneMajorUpgradeReplacementWithoutPersistedContextAndHydratesTargetManifestPolicy()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("startup-major-msi-update");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000165"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000166"));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			WriteManifestMsi(new DirectoryInfo(stagingDirectory.FullName), "Toolbox.json", "nested/installer.msi", ManifestProductCode, upgradeCode: UpgradeCode);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup major MSI update",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = previousDeploymentId.ToString(), version = "0.9.0" },
						currentMsiProductCode = PreviousManifestProductCode,
						currentMsiManualInstall = true,
						currentMsiRequiresElevation = true,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Update,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							previousProductCode = PreviousManifestProductCode,
							declaredUpgradeCode = UpgradeCode,
						},
					},
				},
			}));

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				Assert.Null(context);
				Assert.Null(userSid);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(deploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.False(item.Current.Config.ManualInstall);
			Assert.False(item.Current.Config.RequiresElevation);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.False(savedItem.GetProperty("currentMsiManualInstall").GetBoolean());
			Assert.False(savedItem.GetProperty("currentMsiRequiresElevation").GetBoolean());
			Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task FailedStartupManifestMsiPolicyHydrationDoesNotReclassifyAsLegacyAfterRestart()
		{
			ToolId toolId = new ToolId("startup-missing-manifest-msi-policy");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001b0"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001af"));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(stagingDirectory, "Toolbox.json"), "{}");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup missing manifest MSI policy",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						current = new { id = previousDeploymentId.ToString(), version = "0.9.0" },
						msiProductId = LegacyMsiProductCode,
						currentMsiProductCode = PreviousManifestProductCode,
						currentMsiManualInstall = true,
						currentMsiRequiresElevation = true,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Update,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							previousProductCode = PreviousManifestProductCode,
						},
					},
				},
			}));

			MsiProductResolver resolver = (_, _, _, _) => new MsiProductResolution(
				MsiProductResolutionStatus.Installed,
				new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null));
			int runnerCalls = 0;
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) =>
				{
					Interlocked.Increment(ref runnerCalls);
					throw new InvalidOperationException("Startup recovery must not start an MSI process.");
				},
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
				},
				_ => throw new InvalidOperationException("The explicit resolver must be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiProductResolver: resolver);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.LifecycleError);
			item.Uninstall();
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.GetProperty("currentMsiIsManifest").GetBoolean());
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));

			int restartRunnerCalls = 0;
			await using ToolCatalog restartedCatalog = CreateCatalogWithMsiSeams(
				(_, _, _) =>
				{
					Interlocked.Increment(ref restartRunnerCalls);
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				},
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("Restart must not inspect the MSI package.");
				},
				_ => throw new InvalidOperationException("Restart must not resolve an MSI without a lifecycle intent."),
				() => true,
				() => TestSystemMsiExecPath);
			IToolCatalogItem restartedItem = Assert.Single(((IToolCatalog)restartedCatalog).Items);
			Assert.NotNull(restartedItem.LifecycleError);
			restartedItem.Uninstall();
			Assert.Null(GetDeploymentTaskOrNull(restartedCatalog, toolId));
			Assert.Equal(0, Volatile.Read(ref restartRunnerCalls));
		}

		[Fact]
		public async Task StartupRetainsPreviousProductAndIntentWhenUpdateHasNoReplacement()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("startup-major-msi-update-no-replacement");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000168"));
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000169"));
			DirectoryReference previousStagingDirectory = CreateManagedStagingDirectory(toolId, previousDeploymentId);
			WriteManifestMsi(new DirectoryInfo(previousStagingDirectory.FullName), "Toolbox.json", "nested/installer.msi", PreviousManifestProductCode, upgradeCode: UpgradeCode);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup major MSI update without replacement",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = previousDeploymentId.ToString(), version = "0.9.0" },
						currentMsiProductCode = PreviousManifestProductCode,
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Update,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							previousProductCode = PreviousManifestProductCode,
							declaredUpgradeCode = UpgradeCode,
							intendedInstallContext = (int)MsiInstallContext.Machine,
						},
					},
				},
			}));

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(PreviousManifestProductCode, MsiInstallContext.Machine, null));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(previousDeploymentId, Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Id);
			Assert.NotNull(item.LifecycleError);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(previousDeploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(PreviousManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.True(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task StartupClearsUninstalledProductForResolvedUninstallIntent()
		{
			const string UserSid = "S-1-5-21-1000";
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("startup-uninstalled-msi-intent");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000170"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup uninstalled MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = UpgradeCode,
						currentMsiInstallContext = (int)MsiInstallContext.UserManaged,
						currentMsiUserSid = UserSid,
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Uninstall,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							previousProductCode = ManifestProductCode,
							declaredUpgradeCode = UpgradeCode,
							intendedInstallContext = (int)MsiInstallContext.UserManaged,
							intendedUserSid = UserSid,
						},
					},
				},
			}));

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				Assert.Equal(MsiInstallContext.UserManaged, context);
				Assert.Equal(UserSid, userSid);
				return new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiUpgradeCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiInstallContext", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiUserSid", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
			Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task StartupRetainsAdvertisedUninstallIntentAfterMarketplaceRefresh()
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string UserSid = "S-1-5-21-advertised";
			ToolId toolId = new ToolId("startup-advertised-msi-uninstall");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000175"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup advertised MSI uninstall",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = UpgradeCode,
						currentMsiInstallContext = (int)MsiInstallContext.UserManaged,
						currentMsiUserSid = UserSid,
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Uninstall,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							previousProductCode = ManifestProductCode,
							declaredUpgradeCode = UpgradeCode,
							intendedInstallContext = (int)MsiInstallContext.UserManaged,
							intendedUserSid = UserSid,
						},
					},
				},
			}));

			int resolverCalls = 0;
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Interlocked.Increment(ref resolverCalls);
				Assert.Equal(ManifestProductCode, productCode);
				Assert.Equal(UpgradeCode, upgradeCode);
				Assert.Equal(MsiInstallContext.UserManaged, context);
				Assert.Equal(UserSid, userSid);
				return new MsiProductResolution(MsiProductResolutionStatus.Advertised, null);
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process."),
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
				},
				_ => throw new InvalidOperationException("The explicit resolver must be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiProductResolver: resolver);

			ApplyAndFlush(catalog, MakeTool(toolId, "Startup advertised MSI uninstall", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			await SaveStateAsync(catalog);

			Assert.Equal(2, Volatile.Read(ref resolverCalls));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(deploymentId, item.Current?.Id);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(deploymentId.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(ManifestProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
			Assert.Equal(UpgradeCode, savedItem.GetProperty("currentMsiUpgradeCode").GetString());
			Assert.Equal((int)MsiInstallContext.UserManaged, savedItem.GetProperty("currentMsiInstallContext").GetInt32());
			Assert.Equal(UserSid, savedItem.GetProperty("currentMsiUserSid").GetString());
			Assert.True(savedItem.TryGetProperty("msiLifecycleIntent", out _));
		}

		[Theory]
		[InlineData((int)MsiProductResolutionStatus.Ambiguous)]
		[InlineData((int)MsiProductResolutionStatus.Advertised)]
		[InlineData((int)MsiProductResolutionStatus.QueryFailed)]
		public async Task UncertainManifestMsiRegistrationBlocksLifecycleObservationAndCleanup(int resolutionStatusValue)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			const string UserSid = "S-1-5-21-1000";
			MsiProductResolutionStatus resolutionStatus = (MsiProductResolutionStatus)resolutionStatusValue;
			ToolId toolId = new ToolId($"uncertain-msi-registration-{resolutionStatus}");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000179"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000180"));
			ToolDeploymentId staleDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000181"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			WriteManifestMsi(currentDirectory.ToDirectoryInfo(), "Toolbox.json", "nested/current.msi", ManifestProductCode, upgradeCode: UpgradeCode, windowsMsiProductVersion: true);
			DirectoryReference staleDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, staleDeploymentId);
			DirectoryReference.CreateDirectory(staleDirectory);
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = true,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Uncertain MSI registration",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = currentDeploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = UpgradeCode,
						currentMsiInstallContext = (int)MsiInstallContext.UserManaged,
						currentMsiUserSid = UserSid,
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Update,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = latestDeploymentId.ToString(),
							marketplaceVersion = "2.0.0",
							expectedProductCode = ManifestProductCode,
							previousProductCode = ManifestProductCode,
							declaredUpgradeCode = UpgradeCode,
							intendedInstallContext = (int)MsiInstallContext.UserManaged,
							intendedUserSid = UserSid,
						},
					},
				},
			}));

			int runnerCalls = 0;
			int observationCalls = 0;
			int extractCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiProductResolver resolver = (_, _, _, _) => new MsiProductResolution(resolutionStatus, null);
			MsiProductVersionReader versionReader = _ =>
			{
				Interlocked.Increment(ref observationCalls);
				return "1.0.0";
			};
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.ToString(), "2.0.0", directory =>
			{
				Interlocked.Increment(ref extractCalls);
				WriteManifestMsi(directory, "Toolbox.json", "nested/latest.msi", ManifestProductCode, upgradeCode: UpgradeCode, windowsMsiProductVersion: true);
			});

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The package identity must not be read while registration is uncertain.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver, msiProductVersionReader: versionReader);
			ApplyAndFlush(catalog, MakeTool(toolId, "Uncertain MSI registration", latest: latest, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.LifecycleError);
			Assert.Equal(0, Volatile.Read(ref observationCalls));
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			item.Install();
			item.Uninstall();
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, Volatile.Read(ref extractCalls));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.False(catalog.CleanupOnce());
			Assert.True(DirectoryReference.Exists(staleDirectory));
		}

		[Fact]
		public void StartupReconciliationWriteFailurePreventsHydration()
		{
			ToolId toolId = new ToolId("startup-msi-reconciliation-write-barrier");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000173"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup MSI reconciliation write barrier",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							intendedInstallContext = (int)MsiInstallContext.Machine,
						},
					},
				},
			}));
			Directory.CreateDirectory(_configFile.FullName + ".incoming");

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (_, _, _, _) => new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null));
			ManagedToolRootProbe rootProbe = _ => throw new InvalidOperationException("Hydration must not run before reconciled state is written.");

			Exception? exception = Record.Exception(() => CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver, managedToolRootProbe: rootProbe));

			Assert.True(exception is IOException || exception is UnauthorizedAccessException, exception?.ToString());
		}

		[Theory]
		[InlineData((int)MsiProductResolutionStatus.Ambiguous)]
		[InlineData((int)MsiProductResolutionStatus.Advertised)]
		[InlineData((int)MsiProductResolutionStatus.QueryFailed)]
		public async Task StartupRetainsAmbiguousAdvertisedAndQueryFailedIntents(int resolutionStatusValue)
		{
			MsiProductResolutionStatus resolutionStatus = (MsiProductResolutionStatus)resolutionStatusValue;
			ToolId toolId = new ToolId($"startup-retained-msi-intent-{resolutionStatus}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000171"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup retained MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			}));

			int resolverCalls = 0;
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (_, _, _, _) =>
			{
				Interlocked.Increment(ref resolverCalls);
				return new MsiProductResolution(resolutionStatus, null);
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);

			Assert.Equal(1, Volatile.Read(ref resolverCalls));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Current);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			JsonElement intent = savedItem.GetProperty("msiLifecycleIntent");
			Assert.Equal((int)MsiLifecycleOperation.Install, intent.GetProperty("operation").GetInt32());
			Assert.Equal(_toolsDir.FullName, intent.GetProperty("managedStagingRoot").GetString());
			Assert.Equal(deploymentId.Id.ToString(), intent.GetProperty("deploymentId").GetString());
		}

		[Fact]
		public async Task StartupInvalidAndUnrealGameSyncIntentsDoNotInvokeResolver()
		{
			ToolId invalidToolId = new ToolId("startup-invalid-msi-intent");
			ToolId ugsToolId = new ToolId("startup-ugs-msi-intent");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000172"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new object[]
				{
					new
					{
						id = invalidToolId.ToString(),
						name = "Startup invalid MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiLifecycleIntent = new
						{
							operation = 99,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
						},
					},
					new
					{
						id = ugsToolId.ToString(),
						name = "Startup UGS MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			}));

			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect the MSI package.");
			};
			MsiProductResolver resolver = (_, _, _, _) => throw new InvalidOperationException("Invalid and UnrealGameSync intents must not resolve MSI registrations.");

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);

			IToolCatalogItem invalidItem = ((IToolCatalog)catalog).Items.Single(item => item.Id == invalidToolId);
			Assert.NotNull(invalidItem.LifecycleError);
			Assert.Null(invalidItem.Current);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement[] savedItems = document.RootElement.GetProperty("items").EnumerateArray().ToArray();
			JsonElement invalidIntent = savedItems.Single(item => item.GetProperty("id").GetString() == invalidToolId.ToString()).GetProperty("msiLifecycleIntent");
			Assert.Equal(99, invalidIntent.GetProperty("operation").GetInt32());
			Assert.Equal(_toolsDir.FullName, invalidIntent.GetProperty("managedStagingRoot").GetString());
			Assert.DoesNotContain(savedItems, item => item.GetProperty("id").GetString() == ugsToolId.ToString());
		}

		[Theory]
		[InlineData((int)MsiProductResolutionStatus.Ambiguous)]
		[InlineData((int)MsiProductResolutionStatus.Advertised)]
		[InlineData((int)MsiProductResolutionStatus.QueryFailed)]
		public async Task UncertainLegacyMsiRegistrationRetainsStateAndBlocksLifecycle(int resolutionStatusValue)
		{
			const string UserSid = "S-1-5-21-legacy-uncertain";
			MsiProductResolutionStatus resolutionStatus = (MsiProductResolutionStatus)resolutionStatusValue;
			ToolId toolId = new ToolId($"uncertain-legacy-msi-{resolutionStatus}");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000186"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000187"));
			ToolDeploymentId staleDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000188"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, currentDeploymentId);
			FileReference.WriteAllText(FileReference.Combine(currentDirectory, "Toolbox.json"), "{ \"installedVersion\": { \"windowsMsiProductVersion\": true } }");
			DirectoryReference staleDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, staleDeploymentId);
			DirectoryReference.CreateDirectory(staleDirectory);
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = true,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Uncertain legacy MSI",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						managedToolsRoot = _toolsDir.FullName,
						msiProductId = LegacyMsiProductCode,
						current = new { id = currentDeploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = LegacyMsiProductCode,
						currentMsiInstallContext = (int)MsiInstallContext.UserManaged,
						currentMsiUserSid = UserSid,
					},
				},
			}));

			int runnerCalls = 0;
			int observationCalls = 0;
			int extractCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(LegacyMsiProductCode, productCode);
				Assert.Null(upgradeCode);
				Assert.Equal(MsiInstallContext.UserManaged, context);
				Assert.Equal(UserSid, userSid);
				return new MsiProductResolution(resolutionStatus, null);
			};
			MsiProductVersionReader versionReader = _ =>
			{
				Interlocked.Increment(ref observationCalls);
				return "1.0.0";
			};
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.ToString(), "2.0.0", _ => Interlocked.Increment(ref extractCalls));

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Uncertain legacy registration must not inspect an MSI package.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver, msiProductVersionReader: versionReader);
			ApplyAndFlush(catalog, MakeTool(toolId, "Uncertain legacy MSI", latest: latest, msiProductId: LegacyMsiProductCode, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(currentDeploymentId, item.Current?.Id);
			Assert.NotNull(item.LifecycleError);
			Assert.Equal(0, Volatile.Read(ref observationCalls));
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			item.Install();
			item.Uninstall();
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			Assert.Equal(0, Volatile.Read(ref extractCalls));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.False(catalog.CleanupOnce());
			Assert.True(DirectoryReference.Exists(staleDirectory));
		}

		[Theory]
		[InlineData((int)MsiProductResolutionStatus.Ambiguous)]
		[InlineData((int)MsiProductResolutionStatus.Advertised)]
		[InlineData((int)MsiProductResolutionStatus.QueryFailed)]
		public async Task UncertainLegacyMsiUninstallDoesNotMasqueradeAsAbsence(int resolutionStatusValue)
		{
			const string UserSid = "S-1-5-21-legacy-uninstall";
			MsiProductResolutionStatus resolutionStatus = (MsiProductResolutionStatus)resolutionStatusValue;
			ToolId toolId = new ToolId($"uncertain-legacy-msi-uninstall-{resolutionStatus}");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000189"));
			DirectoryReference deploymentDirectory = WriteInstalledState(toolId, deploymentId, LegacyMsiProductCode);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			FileReference.WriteAllText(FileReference.Combine(deploymentDirectory, "Toolbox.json"), "{}");

			int resolverCalls = 0;
			int runnerCalls = 0;
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				int resolverCall = Interlocked.Increment(ref resolverCalls);
				Assert.Equal(LegacyMsiProductCode, productCode);
				Assert.Null(upgradeCode);
				if (resolverCall == 1)
				{
					Assert.Null(context);
					Assert.Null(userSid);
					return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid));
				}
				Assert.Equal(MsiInstallContext.UserManaged, context);
				Assert.Equal(UserSid, userSid);
				return new MsiProductResolution(resolutionStatus, null);
			};
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Legacy uninstall must not inspect an MSI package.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);
			ApplyAndFlush(catalog, MakeTool(toolId, "Uncertain legacy MSI uninstall", msiProductId: LegacyMsiProductCode, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(2, Volatile.Read(ref resolverCalls));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(deploymentId, item.Current?.Id);
			Assert.NotNull(item.LifecycleError);
			Assert.False(catalog.CleanupOnce());
		}

		[Fact]
		public async Task SuccessfulLegacyMsiInstallPersistsExactRegistrationIdentityAcrossRestart()
		{
			const string UserSid = "S-1-5-21-legacy-install";
			ToolId toolId = new ToolId("legacy-msi-exact-registration-identity");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000190"));
			bool installed = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(LegacyMsiProductCode, null, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.True(Volatile.Read(ref installed));
				Assert.Equal(LegacyMsiProductCode, productCode);
				Assert.Null(upgradeCode);
				Assert.Null(context);
				Assert.Null(userSid);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid));
			};
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.0.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});

			{
				await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("The identity seam must be used.");
				}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
				ApplyAndFlush(catalog, MakeTool(toolId, "Legacy MSI exact registration identity", latest: deployment, msiProductId: LegacyMsiProductCode, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

				Assert.Single(((IToolCatalog)catalog).Items).Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
				Assert.Equal((int)MsiInstallContext.UserManaged, savedItem.GetProperty("currentMsiInstallContext").GetInt32());
				Assert.Equal(UserSid, savedItem.GetProperty("currentMsiUserSid").GetString());
				Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
				Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
			}

			await using ToolCatalog restartedCatalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("Restart must not start an MSI process."),
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("Restart must not inspect an MSI package.");
				},
				_ => throw new InvalidOperationException("Restart must not resolve an MSI without an intent."),
				() => true,
				() => TestSystemMsiExecPath);
			IToolCatalogItem restartedItem = Assert.Single(((IToolCatalog)restartedCatalog).Items);
			Assert.Equal(deploymentId, restartedItem.Current?.Id);
			Assert.Null(restartedItem.LifecycleError);
		}

		[Fact]
		public async Task LegacyMsiUpdateAndUninstallIntentsRetainExactUserContext()
		{
			const string UserSid = "S-1-5-21-legacy-update";
			ToolId toolId = new ToolId("legacy-msi-update-and-uninstall-context");
			ToolDeploymentId initialDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000191"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000192"));

			Queue<MsiProductResolution> resolutions = new Queue<MsiProductResolution>(new[]
			{
				new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid)),
				new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid)),
				new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid)),
				new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null),
				new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid)),
				new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid)),
				new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null),
			});
			List<IReadOnlyList<string>> invocations = new List<IReadOnlyList<string>>();
			bool sawInstallIntentWithoutKnownContext = false;
			bool sawUpdateIntent = false;
			bool sawUninstallIntent = false;
			int resolverCalls = 0;
			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				int resolverCall = Interlocked.Increment(ref resolverCalls);
				Assert.Equal(LegacyMsiProductCode, productCode);
				Assert.Null(upgradeCode);
				if (resolverCall == 1)
				{
					Assert.Null(context);
					Assert.Null(userSid);
				}
				else
				{
					Assert.Equal(MsiInstallContext.UserManaged, context);
					Assert.Equal(UserSid, userSid);
				}
				return resolutions.Dequeue();
			};
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				invocations.Add(startInfo.ArgumentList.ToArray());
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(LegacyMsiProductCode, null, "2.0.0");
				return true;
			};
			CatalogStateWriter stateWriter = (FileReference file, byte[] data, CancellationToken cancellationToken) =>
			{
				using JsonDocument document = JsonDocument.Parse(data);
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				if (savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent))
				{
					MsiLifecycleOperation operation = (MsiLifecycleOperation)intent.GetProperty("operation").GetInt32();
					Assert.Equal(LegacyMsiProductCode, intent.GetProperty("expectedProductCode").GetString());
					if (operation == MsiLifecycleOperation.Install)
					{
						Assert.False(intent.TryGetProperty("previousProductCode", out _));
						Assert.False(intent.TryGetProperty("intendedInstallContext", out _));
						Assert.False(intent.TryGetProperty("intendedUserSid", out _));
						Volatile.Write(ref sawInstallIntentWithoutKnownContext, true);
					}
					else
					{
						Assert.Equal(LegacyMsiProductCode, intent.GetProperty("previousProductCode").GetString());
						Assert.Equal((int)MsiInstallContext.UserManaged, intent.GetProperty("intendedInstallContext").GetInt32());
						Assert.Equal(UserSid, intent.GetProperty("intendedUserSid").GetString());
					}
					if (operation == MsiLifecycleOperation.Update)
					{
						Volatile.Write(ref sawUpdateIntent, true);
					}
					if (operation == MsiLifecycleOperation.Uninstall)
					{
						Volatile.Write(ref sawUninstallIntent, true);
					}
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};
			MarketplaceToolDeployment initial = MakeMarketplaceDeployment(initialDeploymentId.ToString(), "1.0.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.ToString(), "2.0.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("The identity seam must be used.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, stateWriter: stateWriter, msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Legacy MSI update and uninstall context", latest: initial, msiProductId: LegacyMsiProductCode, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			ApplyAndFlush(catalog, MakeTool(toolId, "Legacy MSI update and uninstall context", latest: latest, msiProductId: LegacyMsiProductCode, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Empty(resolutions);
			Assert.True(Volatile.Read(ref sawInstallIntentWithoutKnownContext));
			Assert.True(Volatile.Read(ref sawUpdateIntent));
			Assert.True(Volatile.Read(ref sawUninstallIntent));
			Assert.Equal("/I", invocations[0][0]);
			Assert.Equal(new[] { "/x", $"{{{LegacyMsiProductCode}}}", "/norestart" }, invocations[1]);
			Assert.Equal("/I", invocations[2][0]);
			Assert.Equal(new[] { "/x", $"{{{LegacyMsiProductCode}}}", "/norestart" }, invocations[3]);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task StartupRecoversLegacyMsiInstallWithoutManifestPolicyHydration()
		{
			const string UserSid = "S-1-5-21-legacy-recovery";
			ToolId toolId = new ToolId("startup-legacy-msi-install");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000193"));
			DirectoryReference stagingDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference.WriteAllText(FileReference.Combine(stagingDirectory, "Toolbox.json"), "{}");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Startup legacy MSI install",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiProductId = LegacyMsiProductCode,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = LegacyMsiProductCode,
						},
					},
				},
			}));

			MsiProductResolver resolver = (productCode, upgradeCode, context, userSid) =>
			{
				Assert.Equal(LegacyMsiProductCode, productCode);
				Assert.Null(upgradeCode);
				Assert.Null(context);
				Assert.Null(userSid);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(LegacyMsiProductCode, MsiInstallContext.UserManaged, UserSid));
			};
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("Startup recovery must not start an MSI process.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("Startup recovery must not inspect an MSI package.");
			};

			{
				await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Equal(deploymentId, item.Current?.Id);
				Assert.NotNull(item.Current?.Dir);
				Assert.False(item.Current!.Config.ManualInstall);
				Assert.False(item.Current.Config.RequiresElevation);
				Assert.Null(item.LifecycleError);

				using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal(LegacyMsiProductCode, savedItem.GetProperty("currentMsiProductCode").GetString());
				Assert.Equal((int)MsiInstallContext.UserManaged, savedItem.GetProperty("currentMsiInstallContext").GetInt32());
				Assert.Equal(UserSid, savedItem.GetProperty("currentMsiUserSid").GetString());
				Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
				Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
				Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
			}

			await using ToolCatalog restartedCatalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("Restart must not resolve an MSI without an intent."), () => true, () => TestSystemMsiExecPath);
			IToolCatalogItem restartedItem = Assert.Single(((IToolCatalog)restartedCatalog).Items);
			Assert.Equal(deploymentId, restartedItem.Current?.Id);
			Assert.Null(restartedItem.LifecycleError);
		}

		[Fact]
		public async Task UnresolvedLegacyMsiIntentRecreatesLifecycleBlockAfterRestart()
		{
			ToolId toolId = new ToolId("restart-unresolved-legacy-msi-intent");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000194"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Restart unresolved legacy MSI intent",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						msiProductId = LegacyMsiProductCode,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = LegacyMsiProductCode,
						},
					},
				},
			}));

			int resolverCalls = 0;
			MsiProductResolver resolver = (_, _, _, _) =>
			{
				Interlocked.Increment(ref resolverCalls);
				return new MsiProductResolution(MsiProductResolutionStatus.Ambiguous, null);
			};
			MsiCommandRunner runner = (_, _, _) => throw new InvalidOperationException("An unresolved lifecycle intent must block MSI execution.");
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("An unresolved lifecycle intent must block MSI package inspection.");
			};

			{
				await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.NotNull(item.LifecycleError);
				Assert.False(catalog.CleanupOnce());
			}

			await using ToolCatalog restartedCatalog = CreateCatalogWithMsiSeams(runner, packageReader, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);
			IToolCatalogItem restartedItem = Assert.Single(((IToolCatalog)restartedCatalog).Items);
			Assert.Equal(2, Volatile.Read(ref resolverCalls));
			Assert.NotNull(restartedItem.LifecycleError);
			Assert.False(restartedCatalog.CleanupOnce());
		}

		[Fact]
		public async Task UnrealGameSyncMsiMetadataIsNotReserializedAndLifecycleRemainsDelegated()
		{
			ToolId toolId = new ToolId("ugs-ignores-msi-lifecycle");
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000182"));
			ToolDeploymentId latestDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000183"));
			DirectoryReference currentDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), currentDeploymentId.ToString());
			DirectoryReference.CreateDirectory(currentDirectory);
			FileReference.WriteAllText(FileReference.Combine(currentDirectory, "Toolbox.json"), "{}");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "UnrealGameSync ignores MSI lifecycle",
						description = "Test tool",
						msiProductId = LegacyMsiProductCode,
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
						current = new { id = currentDeploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE",
						currentMsiInstallContext = MsiInstallContext.UserManaged,
						currentMsiUserSid = "S-1-5-21-123",
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
						msiLifecycleIntent = new
						{
							operation = 99,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = latestDeploymentId.ToString(),
							marketplaceVersion = "2.0.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			}));

			int resolverCalls = 0;
			int runnerCalls = 0;
			int extractCalls = 0;
			MsiProductResolver resolver = (_, _, _, _) =>
			{
				Interlocked.Increment(ref resolverCalls);
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null));
			};
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(latestDeploymentId.ToString(), "2.0.0", directory =>
			{
				Interlocked.Increment(ref extractCalls);
			});

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner, (FileReference _, out string productCode) =>
			{
				productCode = String.Empty;
				throw new InvalidOperationException("UnrealGameSync must not inspect MSI packages.");
			}, _ => throw new InvalidOperationException("The explicit resolver must be used."), () => true, () => TestSystemMsiExecPath, msiProductResolver: resolver);
			ApplyAndFlush(catalog, MakeTool(toolId, "UnrealGameSync ignores MSI lifecycle", latest: latest, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.LifecycleError);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(0, Volatile.Read(ref resolverCalls));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Equal(1, Volatile.Read(ref extractCalls));
			Assert.Equal(latestDeploymentId, item.Current?.Id);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.False(savedItem.TryGetProperty("currentMsiProductCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiUpgradeCode", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiInstallContext", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiUserSid", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiManualInstall", out _));
			Assert.False(savedItem.TryGetProperty("currentMsiRequiresElevation", out _));
			Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
			Assert.False(savedItem.TryGetProperty("msiProductId", out _));
		}

		[Fact]
		public async Task UnrealGameSyncStartupWithoutIntentClearsPersistedMsiState()
		{
			ToolId toolId = new ToolId("ugs-startup-clears-msi-state-without-intent");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a9"));
			DirectoryReference currentDirectory = DirectoryReference.Combine(_toolsDir, toolId.ToString(), deploymentId.ToString());
			DirectoryReference.CreateDirectory(currentDirectory);
			FileReference.WriteAllText(FileReference.Combine(currentDirectory, "Toolbox.json"), "{}");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "UGS startup clears MSI state without intent",
						description = "Test tool",
						msiProductId = LegacyMsiProductCode,
						sourceKind = ToolSourceKind.UnrealGameSync,
						sourceDetail = "UnrealGameSync",
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE",
						currentMsiInstallContext = MsiInstallContext.UserManaged,
						currentMsiUserSid = "S-1-5-21-123",
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
					},
				},
			}));

			await using ToolCatalog catalog = CreateCatalog();
			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object workerItems = itemsField.GetValue(catalog)!;
			object workerEntry = ((System.Collections.IEnumerable)workerItems).Cast<object>().Single();
			object workerItem = workerEntry.GetType().GetProperty("Value")!.GetValue(workerEntry)!;
			object workerState = workerItem.GetType().GetField("_state", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!.GetValue(workerItem)!;
			Type workerStateType = workerState.GetType();
			foreach (string propertyName in new[]
			{
				"MsiProductId",
				"CurrentMsiProductCode",
				"CurrentMsiUpgradeCode",
				"CurrentMsiInstallContext",
				"CurrentMsiUserSid",
				"MsiLifecycleIntent",
				"ObservedVersion",
				"LifecycleError",
			})
			{
				Assert.Null(workerStateType.GetProperty(propertyName)!.GetValue(workerState));
			}
			Assert.False((bool)workerStateType.GetProperty("CurrentMsiManualInstall")!.GetValue(workerState)!);
			Assert.False((bool)workerStateType.GetProperty("CurrentMsiRequiresElevation")!.GetValue(workerState)!);
			Assert.False((bool)workerStateType.GetProperty("MsiLifecycleBlocked")!.GetValue(workerState)!);
			Assert.False((bool)workerStateType.GetProperty("IsManifestMsi")!.GetValue(workerState)!);

			await SaveStateAsync(catalog);
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "UGS startup clears MSI state without intent", source: hordeSource) });
			catalog.UpdateMainThread();
			await SaveStateAsync(catalog);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			foreach (string propertyName in new[]
			{
				"msiProductId",
				"currentMsiProductCode",
				"currentMsiUpgradeCode",
				"currentMsiInstallContext",
				"currentMsiUserSid",
				"currentMsiManualInstall",
				"currentMsiRequiresElevation",
				"msiLifecycleIntent",
			})
			{
				Assert.False(savedItem.TryGetProperty(propertyName, out _));
			}
		}

		[Fact]
		public async Task UnrealGameSyncCannotClearAnotherSourcesBlockedMsiState()
		{
			ToolId toolId = new ToolId("ugs-cannot-clear-blocked-msi-state");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a4"));
			CreateManagedStagingDirectory(toolId, deploymentId);
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "UGS cannot clear blocked MSI state",
						description = "Test tool",
						msiProductId = LegacyMsiProductCode,
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE",
						currentMsiInstallContext = MsiInstallContext.UserManaged,
						currentMsiUserSid = "S-1-5-21-123",
						currentMsiManualInstall = false,
						currentMsiRequiresElevation = false,
						msiLifecycleIntent = new
						{
							operation = 99,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			}));

			await using ToolCatalog catalog = CreateCatalog();
			IToolCatalogItem initialItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal("MSI lifecycle intent is invalid.", initialItem.LifecycleError);
			await SaveStateAsync(catalog);
			using JsonDocument originalDocument = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			string originalState = Assert.Single(originalDocument.RootElement.GetProperty("items").EnumerateArray()).GetRawText();

			ToolSourceInfo unrealGameSyncSource = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "UGS cannot clear blocked MSI state", source: unrealGameSyncSource) });
			catalog.UpdateMainThread();
			IToolCatalogItem ugsItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(new ToolSourceInfo(ToolSourceKind.Horde, "Horde"), ugsItem.Source);
			Assert.Equal("MSI lifecycle intent is invalid.", ugsItem.LifecycleError);
			Assert.Null(ugsItem.ObservedVersion);
			await SaveStateAsync(catalog);
			using JsonDocument unchangedDocument = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Equal(originalState, Assert.Single(unchangedDocument.RootElement.GetProperty("items").EnumerateArray()).GetRawText());

			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "UGS cannot clear blocked MSI state", source: hordeSource) });
			catalog.UpdateMainThread();
			IToolCatalogItem hordeItem = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(hordeSource, hordeItem.Source);
			Assert.NotNull(hordeItem.LifecycleError);
			Assert.Null(hordeItem.ObservedVersion);
			Assert.Equal(_toolsDir.FullName, hordeItem.ManagedToolsRoot);
			Assert.False(hordeItem.TryGetOperationDeployment(out _));
			Assert.Equal(deploymentId, hordeItem.Current?.Id);
		}

		[Fact]
		public async Task FailedOlderMsiIntentWriteDoesNotRestoreOverNewerIntent()
		{
			ToolId toolId = new ToolId("newer-msi-intent-survives-older-write-failure");
			ToolDeploymentId firstDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a5"));
			ToolDeploymentId secondDeploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a6"));
			TaskCompletionSource firstWriteEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int writeCount = 0;
			CatalogStateWriter stateWriter = async (file, data, cancellationToken) =>
			{
				if (Interlocked.Increment(ref writeCount) == 1)
				{
					firstWriteEntered.TrySetResult();
					await releaseFirstWrite.Task.WaitAsync(cancellationToken);
					throw new IOException("The older intent write failed.");
				}
				FileReference.WriteAllBytes(file, data);
			};

			await using ToolCatalog catalog = CreateCatalogWithStateWriter(stateWriter);
			ApplyAndFlush(catalog, MakeTool(toolId, "Newer MSI intent survives older write failure"));
			FieldInfo itemsField = typeof(ToolCatalog).GetField("_items", BindingFlags.Instance | BindingFlags.NonPublic)!;
			object workerItems = itemsField.GetValue(catalog)!;
			object workerEntry = ((System.Collections.IEnumerable)workerItems).Cast<object>().Single();
			object workerItem = workerEntry.GetType().GetProperty("Value")!.GetValue(workerEntry)!;
			MethodInfo persistIntentMethod = typeof(ToolCatalog).GetMethod("PersistMsiLifecycleIntentAsync", BindingFlags.Instance | BindingFlags.NonPublic, new[] { workerItem.GetType(), typeof(MsiLifecycleIntent) })!;
			MsiLifecycleIntent firstIntent = new MsiLifecycleIntent(MsiLifecycleOperation.Install, _toolsDir.FullName, firstDeploymentId, "1.0.0", ManifestProductCode, null, null, null, null);
			MsiLifecycleIntent secondIntent = new MsiLifecycleIntent(MsiLifecycleOperation.Install, _toolsDir.FullName, secondDeploymentId, "2.0.0", ManifestProductCode, null, null, null, null);

			Task firstPersist = Assert.IsAssignableFrom<Task>(persistIntentMethod.Invoke(catalog, new object[] { workerItem, firstIntent }));
			await firstWriteEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
			Task secondPersist = Assert.IsAssignableFrom<Task>(persistIntentMethod.Invoke(catalog, new object[] { workerItem, secondIntent }));
			releaseFirstWrite.TrySetResult();

			await Assert.ThrowsAnyAsync<Exception>(async () => await firstPersist);
			await secondPersist;
			object workerState = workerItem.GetType().GetField("_state", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!.GetValue(workerItem)!;
			MsiLifecycleIntent currentIntent = Assert.IsType<MsiLifecycleIntent>(workerState.GetType().GetProperty("MsiLifecycleIntent")!.GetValue(workerState));
			Assert.Equal(secondDeploymentId, currentIntent.DeploymentId);

			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(secondDeploymentId.ToString(), savedItem.GetProperty("msiLifecycleIntent").GetProperty("deploymentId").GetString());
		}

		[Fact]
		public async Task ThrowingMsiResolverAtStartupPreservesIntentAndBlocksCleanup()
		{
			ToolId toolId = new ToolId("throwing-msi-resolver-startup");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a7"));
			CreateManagedStagingDirectory(toolId, deploymentId);
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Throwing MSI resolver startup",
						description = "Test tool",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Horde",
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							intendedInstallContext = (int)MsiInstallContext.Machine,
						},
					},
				},
			}));

			int resolverCalls = 0;
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("MSI process must not run during startup recovery."),
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("MSI package inspection must not run during startup recovery.");
				},
				_ => throw new InvalidOperationException("The registration seam must not be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiProductResolver: (_, _, _, _) =>
				{
				Interlocked.Increment(ref resolverCalls);
					throw new InvalidOperationException("The MSI resolver failed.");
				});

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(1, Volatile.Read(ref resolverCalls));
			Assert.Equal(deploymentId, item.Current?.Id);
			Assert.Equal("MSI lifecycle recovery is required.", item.LifecycleError);
			Assert.False(catalog.CleanupOnce());
		}

		[Fact]
		public async Task ThrowingMsiResolverDuringRefreshPreservesCurrentAndBlocksCleanup()
		{
			ToolId toolId = new ToolId("throwing-msi-resolver-refresh");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("0000000000000000000001a8"));
			WriteState(new PersistedToolState(
				toolId,
				deploymentId,
				CurrentMsiProductCode: ManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, deploymentId);

			int resolverCalls = 0;
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("MSI process must not run during marketplace refresh."),
				(FileReference _, out string productCode) =>
				{
					productCode = String.Empty;
					throw new InvalidOperationException("MSI package inspection must not run during marketplace refresh.");
				},
				_ => throw new InvalidOperationException("The registration seam must not be used."),
				() => true,
				() => TestSystemMsiExecPath,
				msiProductResolver: (_, _, _, _) =>
				{
					Interlocked.Increment(ref resolverCalls);
					throw new InvalidOperationException("The MSI resolver failed.");
				});
			ApplyAndFlush(catalog, MakeTool(toolId, "Throwing MSI resolver refresh", source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(1, Volatile.Read(ref resolverCalls));
			Assert.Equal(deploymentId, item.Current?.Id);
			Assert.Equal("The MSI registration could not be confirmed.", item.LifecycleError);
			Assert.False(catalog.CleanupOnce());
		}

		sealed class FixedSourceMarketplace : IToolMarketplace, IToolMarketplaceSource
		{
			public event Action? OnStateChanged
			{
				add { }
				remove { }
			}

			public bool IsConfigured { get; }
			public ToolSourceInfo Source { get; }

			public FixedSourceMarketplace(ToolSourceInfo source, bool isConfigured)
			{
				Source = source;
				IsConfigured = isConfigured;
			}

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Task.FromResult<IReadOnlyList<MarketplaceTool>>(Array.Empty<MarketplaceTool>());
		}
	}
}
