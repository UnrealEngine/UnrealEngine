// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Reflection;
using System.Text.Json;

namespace UnrealToolbox
{
	class SelfUpdateState
	{
		class JsonState
		{
			public string? LaunchApp { get; set; }
			public string? LatestVersion { get; set; }
			public string? UpdateVersion { get; set; }
		}

		readonly string? _currentVersion;
		readonly DirectoryReference _baseDir;
		readonly JsonConfig<JsonState> _config;
		readonly string[] _args;
		readonly bool _isLaunchApp;

		public string? CurrentVersionString
			=> _currentVersion;

		public string? LatestVersion
			=> _config.Current.LatestVersion;

		public DirectoryReference LatestDir
			=> DirectoryReference.Combine(_baseDir, "Latest");

		public DirectoryReference UpdateDir
			=> DirectoryReference.Combine(_baseDir, "Update");

		public string? UpdateVersion
		{
			get => _config.Current.UpdateVersion;
			set => UpdateState(x => x.UpdateVersion = value);
		}

		public SelfUpdateState(DirectoryReference baseDir, string[] args)
		{
			_baseDir = baseDir;
			_config = new JsonConfig<JsonState>(FileReference.Combine(baseDir, "Update.json"));
			_config.LoadSettings();
			_args = args;

			FileReference currentAssembly = new FileReference(Assembly.GetExecutingAssembly().Location);
			_currentVersion = ReadVersion(currentAssembly.Directory);

			_isLaunchApp = !currentAssembly.IsUnderDirectory(_baseDir);
			if (_isLaunchApp && !String.Equals(_config.Current.LaunchApp, currentAssembly.FullName, StringComparison.OrdinalIgnoreCase))
			{
				UpdateState(x => x.LaunchApp = currentAssembly.FullName);
			}
		}

		public bool IsUpdatePending()
			=> !String.IsNullOrEmpty(_config.Current.UpdateVersion);

		void UpdateState(Action<JsonState> update)
		{
			JsonState curState = _config.Current;

			JsonState newState = new JsonState();
			newState.LaunchApp = curState.LaunchApp;
			newState.LatestVersion = curState.LatestVersion;
			newState.UpdateVersion = curState.UpdateVersion;
			update(newState);

			_config.UpdateSettings(newState);
		}

		public static SelfUpdateState? TryCreate(string appName, string[] args)
		{
			DirectoryReference? localAppData = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData);
			if (localAppData == null)
			{
				return null;
			}

			DirectoryReference baseDir = DirectoryReference.Combine(localAppData, "Epic Games", appName);
			return new SelfUpdateState(baseDir, args);
		}

		public bool TryLaunchLatest()
		{
			if (_isLaunchApp)
			{
				string launchApp = Assembly.GetExecutingAssembly().Location;
				if (!String.Equals(_config.Current.LaunchApp, launchApp, StringComparison.OrdinalIgnoreCase))
				{
					UpdateState(x => x.LaunchApp = launchApp);
				}

				string? updateVersion = _config.Current.UpdateVersion;
				if (!String.IsNullOrEmpty(updateVersion))
				{
					UpdateState(x => x.LatestVersion = null);
					ClearLatestDir();

					UpdateState(x => x.UpdateVersion = null);
					DirectoryReference.Move(UpdateDir, LatestDir);
					UpdateState(x => x.LatestVersion = updateVersion);
				}

				if (!String.IsNullOrEmpty(_config.Current.LatestVersion))
				{
					string fileName = Path.GetFileName(Assembly.GetExecutingAssembly().Location);
					FileReference executable = FileReference.Combine(LatestDir, fileName);
					if (FileReference.Exists(executable) && ShouldLaunchLatest(LatestDir))
					{
						return Launch(executable.FullName, _args);
					}
				}
			}
			else
			{
				string? updateVersion = _config.Current.UpdateVersion;
				if (!String.IsNullOrEmpty(updateVersion) && !String.IsNullOrEmpty(_config.Current.LaunchApp))
				{
					return Launch(_config.Current.LaunchApp, _args);
				}
			}
			return false;
		}

		void ClearLatestDir()
		{
			if (DirectoryReference.Exists(LatestDir))
			{
				FileUtils.ForceDeleteDirectory(LatestDir);
				return;
			}

			FileReference asFile = new FileReference(LatestDir.FullName);
			if (FileReference.Exists(asFile))
			{
				FileReference.Delete(asFile);
			}
		}

		static bool TryParseVersion(string? version, [NotNullWhen(true)] out VersionNumber? versionNumber)
		{
			if (version == null)
			{
				versionNumber = null;
				return false;
			}

			version = version.Replace("-PF-", ".", StringComparison.OrdinalIgnoreCase);
			version = version.Replace("-", ".", StringComparison.Ordinal);

			return VersionNumber.TryParse(version, out versionNumber);
		}

		bool ShouldLaunchLatest(DirectoryReference latestDir)
			=> ShouldUpdateTo(ReadVersion(latestDir));

		/// <summary>
		/// Test whether the current instance should update to the given version
		/// </summary>
		public bool ShouldUpdateTo(string? version)
		{
			// If this build is not versioned, do not upgrade
			VersionNumber? currentVersionNumber;
			if (!TryParseVersion(_currentVersion, out currentVersionNumber))
			{
				return false;
			}

			// If the other build is not versioned, do not upgrade
			VersionNumber? latestVersionNumber;
			if (!TryParseVersion(version, out latestVersionNumber))
			{
				return false;
			}

			// Otherwise, only upgrade if the latest version is newer
			return latestVersionNumber > currentVersionNumber;
		}

		class VersionFile
		{
			public string? Version { get; set; }
		}

		internal static string? ReadVersion(DirectoryReference dir)
		{
			FileReference file = FileReference.Combine(dir, "Version.json");
			if (!FileReference.Exists(file))
			{
				return null;
			}

			string? version;
			try
			{
				byte[] versionData = FileReference.ReadAllBytes(file);
				VersionFile? versionFile = JsonSerializer.Deserialize<VersionFile>(versionData, new JsonSerializerOptions { PropertyNameCaseInsensitive = true });
				version = versionFile?.Version;
			}
			catch
			{
				return null;
			}

			return version;
		}

		static bool Launch(string executable, string[] args)
		{
			using Process process = new Process();
			if (executable.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))
			{
				string baseExecutable = executable.Substring(0, executable.Length - 4);
				if (OperatingSystem.IsWindows())
				{
					baseExecutable += ".exe";
				}

				if (File.Exists(baseExecutable))
				{
					process.StartInfo.FileName = baseExecutable;
				}
				else
				{
					process.StartInfo.FileName = "dotnet";
					process.StartInfo.ArgumentList.Add(executable);
				}
			}
			else
			{
				process.StartInfo.FileName = executable;
			}

			foreach (string arg in args)
			{
				process.StartInfo.ArgumentList.Add(arg);
			}

			return process.Start();
		}
	}

	class SelfUpdateService : IAsyncDisposable
	{
		readonly IHordeClientProvider _hordeClientProvider;
		readonly BackgroundTask _backgroundTask;
		readonly ToolId _toolId;
		readonly ILogger _logger;
		readonly IToolboxTelemetry _telemetry;
		readonly ToolboxSentry _sentry;
		readonly ToolboxTelemetryEventBuilder _telemetryEventBuilder;
		readonly SemaphoreSlim _updateStateLock = new SemaphoreSlim(1, 1);
		readonly object _restartOperationLock = new object();
		readonly List<Task<bool>> _restartOperations = new List<Task<bool>>();
		bool _restartPrepared;
		bool _disposing;

		public event Action? OnUpdateReady;

		public SelfUpdateService(IHordeClientProvider hordeClientProvider, SelfUpdateDeploySettings settings, ILogger<SelfUpdateService> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, ToolboxSentry? sentry = null)
		{
			if (String.IsNullOrWhiteSpace(settings.ToolId))
			{
				throw new InvalidOperationException("Self-update tool id must be configured.");
			}

			_hordeClientProvider = hordeClientProvider;
			_backgroundTask = new BackgroundTask(CheckForUpdatesAsync);
			_toolId = new ToolId(settings.ToolId);
			_logger = logger;
			_telemetry = telemetry;
			_sentry = sentry ?? ToolboxSentry.Disabled;
			_telemetryEventBuilder = telemetryEventBuilder;
		}

		public void Start()
		{
			_backgroundTask.Start();
		}

		public async ValueTask DisposeAsync()
		{
			Task<bool>[] restartOperations;
			lock (_restartOperationLock)
			{
				_disposing = true;
				restartOperations = _restartOperations.ToArray();
			}

			await _backgroundTask.DisposeAsync();
			try
			{
				await Task.WhenAll(restartOperations);
			}
			catch (OperationCanceledException)
			{
				_logger.LogDebug("Self-update restart preparation was canceled during shutdown");
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Self-update restart preparation failed during shutdown");
			}
			_updateStateLock.Dispose();
		}

		public void RecordRestartRequested()
		{
			SelfUpdateState? selfUpdate = Program.Update;
			if (selfUpdate == null || !selfUpdate.IsUpdatePending())
			{
				return;
			}

			RecordRestartRequested(_telemetry, _telemetryEventBuilder, _logger, selfUpdate.CurrentVersionString, selfUpdate.UpdateDir);
		}

		public Task<bool> PrepareRestartAsync(CancellationToken cancellationToken)
		{
			return PrepareRestartAsync(() => Program.Update?.IsUpdatePending() == true, RecordRestartRequested, cancellationToken);
		}

		internal Task<bool> PrepareRestartAsync(Func<bool> isUpdatePending, Action recordRestartRequested, CancellationToken cancellationToken)
		{
			lock (_restartOperationLock)
			{
				if (_disposing)
				{
					return Task.FromResult(false);
				}

				Task<bool> restartOperation = PrepareRestartCoreAsync(isUpdatePending, recordRestartRequested, cancellationToken);
				_restartOperations.Add(restartOperation);
				return restartOperation;
			}
		}

		async Task<bool> PrepareRestartCoreAsync(Func<bool> isUpdatePending, Action recordRestartRequested, CancellationToken cancellationToken)
		{
			using ToolboxSentry.Operation? rootOperation = _sentry.StartOperation("self_update.restart_prepare");
			try
			{
				using (ToolboxSentry.Operation? operation = _sentry.StartChild("self_update.wait"))
				{
					try
					{
						await _updateStateLock.WaitAsync(cancellationToken).ConfigureAwait(false);
						operation?.SetOutcome("acquired");
					}
					catch (Exception ex)
					{
						operation?.Fail(ex, capture: false);
						throw;
					}
				}
				try
				{
					if (_restartPrepared || !isUpdatePending())
					{
						rootOperation?.SetOutcome("not_pending_or_already_prepared");
						return false;
					}

					_restartPrepared = true;
					recordRestartRequested();
					rootOperation?.SetOutcome("restart_prepared");
					return true;
				}
				finally
				{
					_updateStateLock.Release();
				}
			}
			catch (Exception ex)
			{
				rootOperation?.Fail(ex, capture: false);
				throw;
			}
		}

		internal async Task<bool> RunStagingOperationAsync(Func<CancellationToken, Task> stageUpdate, CancellationToken cancellationToken)
		{
			using (ToolboxSentry.Operation? operation = _sentry.StartChild("self_update.wait"))
			{
				try
				{
					await _updateStateLock.WaitAsync(cancellationToken);
					operation?.SetOutcome("acquired");
				}
				catch (Exception ex)
				{
					operation?.Fail(ex, capture: false);
					throw;
				}
			}
			try
			{
				if (_restartPrepared)
				{
					return false;
				}

				await stageUpdate(cancellationToken);
				return true;
			}
			finally
			{
				_updateStateLock.Release();
			}
		}

		internal static void RecordRestartRequested(IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, ILogger logger, string? fromVersion, DirectoryReference updateDirectory)
		{
			string? updateVersion = SelfUpdateState.ReadVersion(updateDirectory);
			RecordSelfUpdateStage(telemetry, telemetryEventBuilder, logger, ToolboxTelemetrySelfUpdateStage.Relaunch, true, fromVersion, updateVersion, durationMs: 0, ToolboxTelemetryErrorKind.None);
		}

		Task CheckForUpdatesAsync(CancellationToken cancellationToken)
			=> CheckForUpdatesAsync(CheckForUpdateAsync, Task.Delay, cancellationToken);

		internal async Task CheckForUpdatesAsync(Func<CancellationToken, Task> checkForUpdateAsync, Func<TimeSpan, CancellationToken, Task> delayAsync, CancellationToken cancellationToken)
		{
			for (; ; )
			{
				try
				{
					await checkForUpdateAsync(cancellationToken);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					if (ex is not OperationCanceledException && ClassifySelfUpdateError(ex) == ToolboxTelemetryErrorKind.Unknown)
					{
						_sentry.CaptureException(ex, "self_update.check");
					}
					_logger.LogError(ex, "Error checking for updates: {Message}", ex.Message);
				}
				await delayAsync(TimeSpan.FromMinutes(3.0), cancellationToken);
			}
		}

		async Task CheckForUpdateAsync(CancellationToken cancellationToken)
		{
			using ToolboxSentry.Operation? rootOperation = _sentry.StartOperation("self_update.check");
			try
			{
				SelfUpdateState? selfUpdate = Program.Update;
				if (selfUpdate == null)
				{
					rootOperation?.SetOutcome("unavailable");
					return;
				}

				string? fromVersion = selfUpdate.CurrentVersionString;
				long checkStartTimestamp = Stopwatch.GetTimestamp();

				using IHordeClientRef? clientRef = _hordeClientProvider.GetClientRef();
				if (clientRef == null)
				{
					rootOperation?.SetOutcome("authentication_required", Sentry.SpanStatus.Unauthenticated);
					RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Check, false, fromVersion, null, GetElapsedMilliseconds(checkStartTimestamp), ToolboxTelemetryErrorKind.Auth);
					_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
					return;
				}

				ITool? tool;
				try
				{
					using (ToolboxSentry.Operation? operation = _sentry.StartChild("self_update.feed"))
					{
						try
						{
							tool = await clientRef.Client.Tools.GetAsync(_toolId, cancellationToken);
							operation?.SetOutcome("success");
						}
						catch (Exception ex)
						{
							operation?.Fail(ex, capture: false);
							if (ex is TaskCanceledException && !cancellationToken.IsCancellationRequested)
							{
								operation?.SetOutcome("timeout", Sentry.SpanStatus.DeadlineExceeded);
							}
							throw;
						}
					}
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Check, false, fromVersion, null, GetElapsedMilliseconds(checkStartTimestamp), ClassifySelfUpdateError(ex));
					_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
					throw;
				}

				if (tool == null || tool.Deployments.Count == 0)
				{
					rootOperation?.SetOutcome("missing_deployment", Sentry.SpanStatus.NotFound);
					RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Check, false, fromVersion, null, GetElapsedMilliseconds(checkStartTimestamp), ToolboxTelemetryErrorKind.MissingFile);
					_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
					return;
				}

				IToolDeployment deployment = tool.Deployments[^1];
				_logger.LogInformation("Latest deployment is {Id} ({Version})", deployment.Id, deployment.Version);
				RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Check, true, fromVersion, deployment.Version, GetElapsedMilliseconds(checkStartTimestamp), ToolboxTelemetryErrorKind.None);

				bool staged = await RunStagingOperationAsync(token => StageDeploymentAsync(selfUpdate, deployment, fromVersion, token), cancellationToken);
				rootOperation?.SetOutcome(!staged ? "restart_prepared" : selfUpdate.IsUpdatePending() ? "update_ready" : "no_update");
			}
			catch (Exception ex)
			{
				rootOperation?.Fail(ex, capture: false);
				if (ex is TaskCanceledException && !cancellationToken.IsCancellationRequested)
				{
					rootOperation?.SetOutcome("timeout", Sentry.SpanStatus.DeadlineExceeded);
				}
				throw;
			}
		}

		async Task StageDeploymentAsync(SelfUpdateState selfUpdate, IToolDeployment deployment, string? fromVersion, CancellationToken cancellationToken)
		{
			string updateVersion = deployment.Id.ToString();
			if (!String.Equals(updateVersion, selfUpdate.LatestVersion, StringComparison.OrdinalIgnoreCase) 
				&& !String.Equals(updateVersion, selfUpdate.UpdateVersion, StringComparison.OrdinalIgnoreCase)
				&& selfUpdate.ShouldUpdateTo(deployment.Version))
			{
				long downloadStartTimestamp = Stopwatch.GetTimestamp();
				try
				{
					using (ToolboxSentry.Operation? operation = _sentry.StartChild("self_update.persist"))
					{
						try
						{
							selfUpdate.UpdateVersion = null;
							operation?.SetOutcome("success");
						}
						catch (Exception ex)
						{
							operation?.Fail(ex, capture: false);
							throw;
						}
					}

					DirectoryReference updateDir = selfUpdate.UpdateDir;
					DirectoryReference.CreateDirectory(updateDir);

					FileUtils.ForceDeleteDirectoryContents(updateDir);

					using (ToolboxSentry.Operation? operation = _sentry.StartChild("payload.acquire_extract"))
					{
						try
						{
							await deployment.Content.ExtractAsync(updateDir.ToDirectoryInfo(), new ExtractOptions(), _logger, cancellationToken);
							operation?.SetOutcome("success");
						}
						catch (Exception ex)
						{
							operation?.Fail(ex, capture: false);
							if (ex is TaskCanceledException && !cancellationToken.IsCancellationRequested)
							{
								operation?.SetOutcome("timeout", Sentry.SpanStatus.DeadlineExceeded);
							}
							throw;
						}
					}

					using (ToolboxSentry.Operation? operation = _sentry.StartChild("self_update.persist"))
					{
						try
						{
							selfUpdate.UpdateVersion = updateVersion;
							operation?.SetOutcome("success");
						}
						catch (Exception ex)
						{
							operation?.Fail(ex, capture: false);
							throw;
						}
					}
					_logger.LogInformation("Extracted {UpdateVersion} to {UpdateDir}", updateVersion, updateDir);
					RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Download, true, fromVersion, deployment.Version, GetElapsedMilliseconds(downloadStartTimestamp), ToolboxTelemetryErrorKind.None);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Download, false, fromVersion, deployment.Version, GetElapsedMilliseconds(downloadStartTimestamp), ClassifySelfUpdateError(ex));
					_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
					throw;
				}
			}

			if (selfUpdate.IsUpdatePending())
			{
				_logger.LogInformation("Update {UpdateVersion} is ready to install", selfUpdate.UpdateVersion);
				OnUpdateReady?.Invoke();
			}
		}

		void RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage stage, bool success, string? fromVersion, string? toVersion, long durationMs, ToolboxTelemetryErrorKind errorKind)
		{
			RecordSelfUpdateStage(_telemetry, _telemetryEventBuilder, _logger, stage, success, fromVersion, toVersion, durationMs, errorKind);
		}

		internal static void RecordSelfUpdateStage(IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder, ILogger logger, ToolboxTelemetrySelfUpdateStage stage, bool success, string? fromVersion, string? toVersion, long durationMs, ToolboxTelemetryErrorKind errorKind)
		{
			try
			{
				Dictionary<string, object?> properties = new Dictionary<string, object?>
				{
					["stage"] = stage,
					["success"] = success,
					["fromVersion"] = fromVersion,
					["toVersion"] = toVersion,
					["durationMs"] = durationMs,
					["errorKind"] = errorKind,
				};

				telemetry.Record(telemetryEventBuilder.Create(ToolboxTelemetryEventNames.SelfUpdateStageCompleted, properties));
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Failed to record self-update telemetry stage");
			}
		}

		static long GetElapsedMilliseconds(long startTimestamp)
		{
			return Math.Max(0, (long)Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds);
		}

		internal static ToolboxTelemetryErrorKind ClassifySelfUpdateError(Exception ex)
		{
			if (ex is TimeoutException || ex is TaskCanceledException)
			{
				return ToolboxTelemetryErrorKind.Timeout;
			}
			if (ex is HttpRequestException)
			{
				return ToolboxTelemetryErrorKind.Network;
			}
			if (ex is UnauthorizedAccessException)
			{
				return ToolboxTelemetryErrorKind.Auth;
			}

			return ToolboxTelemetryErrorKind.Unknown;
		}
	}
}
