// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	sealed class SelfUpdateMutexTimeoutException : TimeoutException
	{
		public SelfUpdateMutexTimeoutException(string? message = null, Exception? innerException = null)
			: base(message ?? "Timed out waiting for another Unreal Toolbox process to finish updating.", innerException)
		{
		}
	}

	sealed class SelfUpdatePromotionException : Exception
	{
		public SelfUpdatePromotionException(Exception innerException)
			: base("The pending Toolbox update could not be safely promoted.", innerException)
		{
		}
	}

	partial class SelfUpdateState
	{
		partial void BeginMcpPromotion(DirectoryReference latestDir, ref IDisposable? promotion);
		partial void MoveMcpLatest(DirectoryReference source, DirectoryReference target, IDisposable? promotion,
			Action<DirectoryReference, DirectoryReference> moveDirectory, ref bool moved);
		partial void RestoreMcpLatest(IDisposable? promotion);

		const string UpdateMutexName = "UnrealToolbox-Update";
		const byte PublishedStagingLeaseMarker = 1;

		// Self-update also runs before the application's logger factory is available.
		static readonly ILogger s_logger = new ToolboxLoggerProvider(Log.Logger).CreateLogger(typeof(SelfUpdateState).ToString());

		class JsonState
		{
			public string? LaunchApp { get; set; }
			public string? LatestVersion { get; set; }
			public string? UpdateVersion { get; set; }
		}

		readonly string? _currentVersion;
		readonly DirectoryReference _baseDir;
		JsonConfig<JsonState> _config;
		string? _promotedUpdateVersion;
		volatile bool _replacingStagedUpdate;
		readonly string[] _args;
		readonly bool _isLaunchApp;
		readonly string _updateMutexName;
		readonly TimeSpan _updateMutexTimeout;

		public string? CurrentVersionString
			=> _currentVersion;

		public string? LatestVersion
			=> _config.Current.LatestVersion;

		public DirectoryReference LatestDir
			=> DirectoryReference.Combine(_baseDir, "Latest");

		public DirectoryReference UpdateDir
			=> DirectoryReference.Combine(_baseDir, "Update");

		/// <summary>
		/// The installed copy that started this one from <see cref="LatestDir"/>, or null when this process is the installed copy.
		/// </summary>
		public string? InstalledApp
			=> _isLaunchApp ? null : _config.Current.LaunchApp;

		public string? UpdateVersion
		{
			get => _config.Current.UpdateVersion ?? _promotedUpdateVersion;
			set
			{
				using SingleInstanceMutex? sharedMutex = OperatingSystem.IsWindows() ? new SingleInstanceMutex(_updateMutexName, currentSessionOnly: false) : null;
				using SingleInstanceMutex mutex = new SingleInstanceMutex(_updateMutexName);
				WaitForUpdateMutex(mutex, sharedMutex);
				ReloadState();
				UpdateState(x => x.UpdateVersion = value);
			}
		}

		public SelfUpdateState(DirectoryReference baseDir, string[] args)
			: this(baseDir, args, UpdateMutexName, TimeSpan.FromSeconds(30))
		{
		}

		internal SelfUpdateState(DirectoryReference baseDir, string[] args, string updateMutexName, TimeSpan updateMutexTimeout, string? currentVersion = null)
		{
			_updateMutexName = updateMutexName;
			_updateMutexTimeout = updateMutexTimeout;
			using SingleInstanceMutex? sharedMutex = OperatingSystem.IsWindows() ? new SingleInstanceMutex(_updateMutexName, currentSessionOnly: false) : null;
			using SingleInstanceMutex mutex = new SingleInstanceMutex(_updateMutexName);
			WaitForUpdateMutex(mutex, sharedMutex);

			_baseDir = baseDir;
			_config = new JsonConfig<JsonState>(FileReference.Combine(baseDir, "Update.json"));
			_config.LoadSettings();
			_args = args;

			FileReference currentAssembly = new FileReference(Assembly.GetExecutingAssembly().Location);
			_currentVersion = currentVersion ?? ReadVersion(currentAssembly.Directory);

			_isLaunchApp = !currentAssembly.IsUnderDirectory(_baseDir);
		}

		// Another thread can replace a staged update between these reads. The second version read covers a replacement
		// that finished after the first read and before the flag read.
		public bool IsUpdatePending()
			=> !String.IsNullOrEmpty(UpdateVersion) || _replacingStagedUpdate || !String.IsNullOrEmpty(UpdateVersion);

		public static bool IsUpdateStaged(string appName)
		{
			DirectoryReference? baseDir = GetBaseDir(appName);
			return baseDir != null && IsUpdateStaged(baseDir);
		}

		// For a process that runs without self-update state. Reads committed metadata without the mutex or writes.
		internal static bool IsUpdateStaged(DirectoryReference baseDir)
		{
			try
			{
				using FileStream stream = FileReference.Open(FileReference.Combine(baseDir, "Update.json"), FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
				JsonState? state = JsonSerializer.Deserialize<JsonState>(stream, new JsonSerializerOptions { PropertyNameCaseInsensitive = true, AllowTrailingCommas = true });
				return !String.IsNullOrEmpty(state?.UpdateVersion);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException)
			{
				return false;
			}
		}

		void ReloadState()
		{
			// Other processes can publish or promote an update while this instance is running.
			JsonConfig<JsonState> config = new JsonConfig<JsonState>(FileReference.Combine(_baseDir, "Update.json"));
			config.LoadSettings();
			string? pendingVersion = _config.Current.UpdateVersion;
			if (!String.IsNullOrEmpty(pendingVersion) && String.Equals(pendingVersion, config.Current.LatestVersion, StringComparison.OrdinalIgnoreCase))
			{
				// The resident still needs to restart after another launcher promotes its pending update.
				_promotedUpdateVersion = pendingVersion;
			}
			_config = config;
		}

		// Call only after acquiring the update mutex and loading the latest state.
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

		public bool ShouldStageUpdate(string updateVersion, string? version, CancellationToken cancellationToken = default)
		{
			using SingleInstanceMutex? sharedMutex = OperatingSystem.IsWindows() ? new SingleInstanceMutex(_updateMutexName, currentSessionOnly: false) : null;
			using SingleInstanceMutex mutex = new SingleInstanceMutex(_updateMutexName);
			WaitForUpdateMutex(mutex, sharedMutex, cancellationToken);
			ReloadState();
			return IsDeploymentNeeded(updateVersion, version);
		}

		bool IsDeploymentNeeded(string updateVersion, string? version)
			=> !String.Equals(updateVersion, _config.Current.LatestVersion, StringComparison.OrdinalIgnoreCase)
				&& !String.Equals(updateVersion, _config.Current.UpdateVersion, StringComparison.OrdinalIgnoreCase)
				&& ShouldUpdateTo(version);

		public bool TryPublishUpdate(DirectoryReference stagingDir, string updateVersion, string? version, CancellationToken cancellationToken)
			=> TryPublishUpdate(stagingDir, updateVersion, version, DirectoryReference.Move, cancellationToken);

		internal bool TryPublishUpdate(DirectoryReference stagingDir, string updateVersion, string? version,
			Action<DirectoryReference, DirectoryReference> moveDirectory, CancellationToken cancellationToken)
		{
			DirectoryReference retiredDir = new DirectoryReference(stagingDir.FullName + ".old");
			bool published = false;
			try
			{
				cancellationToken.ThrowIfCancellationRequested();
				using SingleInstanceMutex? sharedMutex = OperatingSystem.IsWindows() ? new SingleInstanceMutex(_updateMutexName, currentSessionOnly: false) : null;
				using SingleInstanceMutex mutex = new SingleInstanceMutex(_updateMutexName);
				WaitForUpdateMutex(mutex, sharedMutex, cancellationToken);
				cancellationToken.ThrowIfCancellationRequested();
				ReloadState();
				if (!IsDeploymentNeeded(updateVersion, version))
				{
					return false;
				}

				JsonState previousState = _config.Current;
				bool retired = false;
				bool installed = false;
				// The staged version is cleared while the payload is replaced. IsUpdatePending must keep reporting the staged update.
				_replacingStagedUpdate = !String.IsNullOrEmpty(previousState.UpdateVersion);
				try
				{
					// Publish only complete payloads. Retain the previous payload until metadata commits.
					UpdateState(x => x.UpdateVersion = null);
					if (DirectoryReference.Exists(UpdateDir))
					{
						moveDirectory(UpdateDir, retiredDir);
						retired = true;
					}
					moveDirectory(stagingDir, UpdateDir);
					installed = true;
					UpdateState(x => x.UpdateVersion = updateVersion);
					published = true;
					return true;
				}
				catch
				{
					try
					{
						if (installed)
						{
							moveDirectory(UpdateDir, stagingDir);
						}
						if (retired)
						{
							moveDirectory(retiredDir, UpdateDir);
						}
						_config.UpdateSettings(previousState);
					}
					catch (Exception recoveryException)
					{
						s_logger.LogWarning(recoveryException, "Unable to restore the previous pending self-update. Retained payload: {RetiredDir}", retiredDir);
					}
					throw;
				}
				finally
				{
					_replacingStagedUpdate = false;
				}
			}
			finally
			{
				if (published)
				{
					CleanupStagingDirectory(retiredDir, s_logger);
				}
			}
		}

		internal FileStream CreateStagingLease(out DirectoryReference stagingDir)
		{
			DirectoryReference.CreateDirectory(_baseDir);
			stagingDir = new DirectoryReference(UpdateDir.FullName + $"-{Guid.NewGuid():N}");
			// Keep this sibling file open across extraction and publication, including asynchronous work.
			return FileReference.Open(new FileReference(stagingDir.FullName + ".lock"), FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None);
		}

		internal static void MarkStagingPublished(FileStream lease, ILogger logger)
		{
			try
			{
				lease.WriteByte(PublishedStagingLeaseMarker);
				lease.Flush(flushToDisk: true);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
			{
				logger.LogWarning(exception, "Unable to mark published self-update staging for cleanup");
			}
		}

		internal void CleanupAbandonedStagingDirectories(ILogger logger, CancellationToken cancellationToken)
		{
			try
			{
				if (!DirectoryReference.Exists(_baseDir))
				{
					return;
				}
				foreach (FileReference leaseFile in DirectoryReference.EnumerateFiles(_baseDir, "Update-*.lock"))
				{
					cancellationToken.ThrowIfCancellationRequested();
					string name = leaseFile.GetFileNameWithoutExtension();
					if (!name.StartsWith("Update-", StringComparison.Ordinal) || !Guid.TryParseExact(name.AsSpan(7), "N", out _))
					{
						continue;
					}

					DirectoryReference stagingDir = DirectoryReference.Combine(_baseDir, name);
					try
					{
						// Only an existing, exclusively opened lease proves that its owner is gone.
						using FileStream lease = FileReference.Open(leaseFile, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
						bool published = lease.Length == 1 && lease.ReadByte() == PublishedStagingLeaseMarker;
						CleanupStagingDirectory(new DirectoryReference(stagingDir.FullName + ".dead"), logger);
						CleanupStagingDirectory(new DirectoryReference(stagingDir.FullName + ".old.dead"), logger);
						// Unmarked .old directories may be the only payload retained after failed rollback.
						if (published)
						{
							CleanupStagingDirectory(new DirectoryReference(stagingDir.FullName + ".old"), logger);
						}
						CleanupStagingDirectory(stagingDir, logger);
					}
					catch (IOException)
					{
						continue; // An active attempt or another cleanup may own this lease.
					}
					catch (UnauthorizedAccessException exception)
					{
						logger.LogWarning(exception, "Unable to access self-update staging lease {File}", leaseFile);
						continue;
					}
					DeleteStagingLeaseIfClean(stagingDir, logger);
				}
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
			{
				logger.LogWarning(exception, "Unable to clean abandoned self-update staging directories");
			}
		}

		internal static void DeleteStagingLeaseIfClean(DirectoryReference stagingDir, ILogger logger)
		{
			try
			{
				// Retain the marker when deletion fails so a later check can retry safely.
				if (!DirectoryReference.Exists(stagingDir)
					&& !DirectoryReference.Exists(new DirectoryReference(stagingDir.FullName + ".dead"))
					&& !DirectoryReference.Exists(new DirectoryReference(stagingDir.FullName + ".old"))
					&& !DirectoryReference.Exists(new DirectoryReference(stagingDir.FullName + ".old.dead")))
				{
					FileReference.Delete(new FileReference(stagingDir.FullName + ".lock"));
				}
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
			{
				logger.LogWarning(exception, "Unable to remove self-update staging lease {Directory}", stagingDir);
			}
		}

		internal static void CleanupStagingDirectory(DirectoryReference directory, ILogger logger)
		{
			try
			{
				if (DirectoryReference.Exists(directory))
				{
					DirectoryReference deadDir = directory;
					if (!directory.FullName.EndsWith(".dead", StringComparison.Ordinal))
					{
						deadDir = new DirectoryReference(directory.FullName + ".dead");
						DirectoryReference.Move(directory, deadDir);
					}
					FileUtils.ForceDeleteDirectory(deadDir);
				}
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Unable to remove self-update staging directory {Directory}", directory);
			}
		}

		public static SelfUpdateState? TryCreate(string appName, string[] args)
		{
			DirectoryReference? baseDir = GetBaseDir(appName);
			return baseDir == null || !CanUpdate(new FileReference(Assembly.GetExecutingAssembly().Location).Directory) ? null : new SelfUpdateState(baseDir, args);
		}

		/// <summary>
		/// Whether the build in a directory has a version to update from. A local build has none, so it never updates, and it must not
		/// record itself as the copy that starts updates in place of the installed one.
		/// </summary>
		internal static bool CanUpdate(DirectoryReference appDir)
			=> TryParseVersion(ReadVersion(appDir), out _);

		static DirectoryReference? GetBaseDir(string appName)
		{
			DirectoryReference? localAppData = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData);
			return localAppData == null ? null : DirectoryReference.Combine(localAppData, "Epic Games", appName);
		}

		public static bool TryLaunchWithoutUpdate(string appName, string[] args)
		{
			DirectoryReference? baseDir = GetBaseDir(appName);
			return baseDir != null && TryLaunchWithoutUpdate(baseDir, new FileReference(Assembly.GetExecutingAssembly().Location), args, Launch);
		}

		internal static bool TryLaunchWithoutUpdate(DirectoryReference baseDir, FileReference currentAssembly, string[] args, Func<string, string[], bool> launch)
		{
			try
			{
				FileReference executable = currentAssembly;
				if (currentAssembly.IsUnderDirectory(baseDir))
				{
					// The mutex is unavailable. Read committed metadata without transaction recovery or writes.
					using FileStream stream = FileReference.Open(FileReference.Combine(baseDir, "Update.json"), FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
					JsonState? state = JsonSerializer.Deserialize<JsonState>(stream, new JsonSerializerOptions { PropertyNameCaseInsensitive = true, AllowTrailingCommas = true });
					if (String.IsNullOrEmpty(state?.LaunchApp) || !Path.IsPathFullyQualified(state.LaunchApp))
					{
						return false;
					}
					executable = new FileReference(state.LaunchApp);
				}
				if (executable.IsUnderDirectory(baseDir) || !FileReference.Exists(executable))
				{
					return false;
				}

				// Bypass updating only in the recovery process, so it cannot repeat this timeout.
				// Options must stay ahead of a URL handler's end-of-options marker.
				int optionCount = Array.IndexOf(args, Program.EndOfOptions) is int marker and >= 0 ? marker : args.Length;
				string[] launchArgs = args[..optionCount].Any(arg => arg.Equals("-NoUpdate", StringComparison.OrdinalIgnoreCase)) ? args : [.. args[..optionCount], "-NoUpdate", .. args[optionCount..]];
				return launch(executable.FullName, launchArgs);
			}
			catch (Exception exception)
			{
				s_logger.LogWarning(exception, "Unable to launch Unreal Toolbox without self-update after an update mutex timeout");
				return false;
			}
		}

		public bool TryLaunchLatest() => TryLaunchLatest(null);

		internal bool TryLaunchLatest(Func<string, IDisposable?>? beginPromotion,
			Action<DirectoryReference, DirectoryReference>? moveDirectory = null)
		{
			moveDirectory ??= DirectoryReference.Move;
			using SingleInstanceMutex? sharedMutex = OperatingSystem.IsWindows() ? new SingleInstanceMutex(_updateMutexName, currentSessionOnly: false) : null;
			using SingleInstanceMutex mutex = new SingleInstanceMutex(_updateMutexName);
			WaitForUpdateMutex(mutex, sharedMutex);
			ReloadState();
			_promotedUpdateVersion = null;

			if (_isLaunchApp)
			{
				string launchApp = Assembly.GetExecutingAssembly().Location;
				if (!String.Equals(_config.Current.LaunchApp, launchApp, StringComparison.OrdinalIgnoreCase))
				{
					UpdateState(x => x.LaunchApp = launchApp);
				}

				string? updateVersion = _config.Current.UpdateVersion;
				if (!String.IsNullOrEmpty(updateVersion) && !DirectoryReference.Exists(UpdateDir))
				{
					s_logger.LogWarning("Discarding pending self-update {UpdateVersion} because its directory is missing", updateVersion);
					UpdateState(x => x.UpdateVersion = null);
					updateVersion = null;
				}
				if (!String.IsNullOrEmpty(updateVersion))
				{
					DirectoryReference retiredDir = new DirectoryReference(LatestDir.FullName + $"-{Guid.NewGuid():N}.old");
					bool published = false;
					try
					{
						IDisposable? promotion = beginPromotion?.Invoke(LatestDir.FullName);
						if (beginPromotion == null)
						{
							BeginMcpPromotion(LatestDir, ref promotion);
						}
						using (promotion)
						{
							JsonState previousState = _config.Current;
							bool retired = false;
							bool installed = false;
							try
							{
								if (DirectoryReference.Exists(LatestDir))
								{
									MoveLatest(LatestDir, retiredDir, promotion, moveDirectory, ref retired);
								}
								else
								{
									ClearLatestDir();
								}
								moveDirectory(UpdateDir, LatestDir);
								installed = true;
								UpdateState(x =>
								{
									x.LatestVersion = updateVersion;
									x.UpdateVersion = null;
								});
								published = true;
							}
							catch
							{
								try
								{
									try
									{
										if (installed)
										{
											moveDirectory(LatestDir, UpdateDir);
											installed = false;
										}
										if (retired)
										{
											bool restored = false;
											MoveLatest(retiredDir, LatestDir, promotion, moveDirectory, ref restored);
										}
									}
									finally
									{
										try
										{
											RestoreMcpLatest(promotion);
										}
										finally
										{
											_config.UpdateSettings(new JsonState
											{
												LaunchApp = previousState.LaunchApp,
												LatestVersion = installed ? updateVersion : DirectoryReference.Exists(LatestDir) ? previousState.LatestVersion : null,
												UpdateVersion = installed ? null : previousState.UpdateVersion
											});
										}
									}
								}
								catch (Exception recoveryException)
								{
									s_logger.LogWarning(recoveryException, "Unable to restore the previous Toolbox deployment. Retained payload: {RetiredDir}", retiredDir);
								}
								throw;
							}
						}
					}
					catch (Exception exception) when (exception is not TimeoutException)
					{
						throw new SelfUpdatePromotionException(exception);
					}
					finally
					{
						if (published)
						{
							CleanupStagingDirectory(retiredDir, s_logger);
						}
					}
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

		void MoveLatest(DirectoryReference source, DirectoryReference target, IDisposable? promotion,
			Action<DirectoryReference, DirectoryReference> moveDirectory, ref bool moved)
		{
			MoveMcpLatest(source, target, promotion, moveDirectory, ref moved);
			if (!moved)
			{
				moveDirectory(source, target);
				moved = true;
			}
		}

		void WaitForUpdateMutex(SingleInstanceMutex mutex, SingleInstanceMutex? sharedMutex, CancellationToken cancellationToken = default)
		{
			long startTimestamp = Stopwatch.GetTimestamp();
			if (sharedMutex != null)
			{
				// Updated Windows writers share a per-account lock and retain the legacy lock for same-session updaters.
				WaitForUpdateMutex(sharedMutex, _updateMutexTimeout, cancellationToken);
			}
			WaitForUpdateMutex(mutex, _updateMutexTimeout - Stopwatch.GetElapsedTime(startTimestamp), cancellationToken);
		}

		static void WaitForUpdateMutex(SingleInstanceMutex mutex, TimeSpan timeout, CancellationToken cancellationToken)
		{
			if (!cancellationToken.CanBeCanceled)
			{
				if (!mutex.Wait(timeout > TimeSpan.Zero ? timeout : TimeSpan.Zero))
				{
					throw new SelfUpdateMutexTimeoutException();
				}
				return;
			}

			// The mutex must be acquired and released on this thread. Bound each wait so shutdown can cancel it.
			long startTimestamp = Stopwatch.GetTimestamp();
			TimeSpan remaining = timeout;
			do
			{
				cancellationToken.ThrowIfCancellationRequested();
				TimeSpan waitTime = remaining > TimeSpan.FromMilliseconds(100) ? TimeSpan.FromMilliseconds(100) : remaining;
				if (mutex.Wait(waitTime > TimeSpan.Zero ? waitTime : TimeSpan.Zero))
				{
					cancellationToken.ThrowIfCancellationRequested();
					return;
				}
				remaining = timeout - Stopwatch.GetElapsedTime(startTimestamp);
			} while (remaining > TimeSpan.Zero);

			cancellationToken.ThrowIfCancellationRequested();
			throw new SelfUpdateMutexTimeoutException();
		}

		public bool LaunchCurrent()
			=> Launch(Assembly.GetExecutingAssembly().Location, _args);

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
			_toolId = new ToolId(settings.GetToolId(OperatingSystem.IsLinux()));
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
				_logger.LogDebug("Latest deployment is {Id} ({Version})", deployment.Id, deployment.Version);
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

		Task StageDeploymentAsync(SelfUpdateState selfUpdate, IToolDeployment deployment, string? fromVersion, CancellationToken cancellationToken)
			=> StageDeploymentAsync(selfUpdate, deployment.Id.ToString(), deployment.Version, fromVersion,
				(directory, token) => deployment.Content.ExtractAsync(directory.ToDirectoryInfo(), new ExtractOptions(), _logger, token), cancellationToken);

		internal async Task StageDeploymentAsync(SelfUpdateState selfUpdate, string updateVersion, string? version, string? fromVersion,
			Func<DirectoryReference, CancellationToken, Task> extractAsync, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			selfUpdate.CleanupAbandonedStagingDirectories(_logger, cancellationToken);
			if (selfUpdate.ShouldStageUpdate(updateVersion, version, cancellationToken))
			{
				DirectoryReference? stagingDir = null;
				FileStream? stagingLease = null;
				long downloadStartTimestamp = Stopwatch.GetTimestamp();
				try
				{
					stagingLease = selfUpdate.CreateStagingLease(out stagingDir);
					DirectoryReference.CreateDirectory(stagingDir);

					using (ToolboxSentry.Operation? operation = _sentry.StartChild("payload.acquire_extract"))
					{
						try
						{
							await extractAsync(stagingDir, cancellationToken);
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

					bool published;
					using (ToolboxSentry.Operation? operation = _sentry.StartChild("self_update.persist"))
					{
						try
						{
							published = selfUpdate.TryPublishUpdate(stagingDir, updateVersion, version, cancellationToken);
							operation?.SetOutcome("success");
						}
						catch (Exception ex)
						{
							operation?.Fail(ex, capture: false);
							throw;
						}
					}
					if (published)
					{
						SelfUpdateState.MarkStagingPublished(stagingLease, _logger);
						_logger.LogInformation("Extracted {UpdateVersion} to {UpdateDir}", updateVersion, selfUpdate.UpdateDir);
					}
					RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Download, true, fromVersion, version, GetElapsedMilliseconds(downloadStartTimestamp), ToolboxTelemetryErrorKind.None);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					RecordSelfUpdateStage(ToolboxTelemetrySelfUpdateStage.Download, false, fromVersion, version, GetElapsedMilliseconds(downloadStartTimestamp), ClassifySelfUpdateError(ex));
					_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
					throw;
				}
				finally
				{
					try
					{
						await using (stagingLease)
						{
							if (stagingLease != null && stagingDir != null)
							{
								SelfUpdateState.CleanupStagingDirectory(stagingDir, _logger);
							}
						}
					}
					catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
					{
						_logger.LogWarning(exception, "Unable to close self-update staging lease");
					}
					if (stagingLease != null && stagingDir != null)
					{
						SelfUpdateState.DeleteStagingLeaseIfClean(stagingDir, _logger);
					}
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
