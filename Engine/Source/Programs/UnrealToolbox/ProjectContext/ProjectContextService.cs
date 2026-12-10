// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	class ProjectContextService : IProjectContextService, IAsyncDisposable
	{
		readonly IReadOnlyList<IProjectContextProvider> _providers;
		readonly ILogger<ProjectContextService> _logger;
		readonly TimeSpan _providerTimeout;
		readonly IToolboxTelemetry? _telemetry;
		readonly ToolboxTelemetryEventBuilder? _telemetryEventBuilder;
		readonly ProjectContextCache? _cache;
		readonly Task _cacheLoadTask;
		readonly object _lockObject = new object();
		readonly object _disposeLockObject = new object();
		readonly CancellationTokenSource _lifetimeCancellationSource = new CancellationTokenSource();
		readonly Dictionary<IProjectContextProvider, (Task<ProjectContextDiscoveryResult> Task, CancellationToken TimeoutToken)> _providerDiscoveryTasks = new Dictionary<IProjectContextProvider, (Task<ProjectContextDiscoveryResult>, CancellationToken)>(ReferenceEqualityComparer.Instance);
		ProjectContextSnapshot _snapshot = ProjectContextSnapshot.Empty;
		bool _hasSnapshot;
		bool _stopped;
		Task<ProjectContextSnapshot>? _refreshTask;
		Task? _stopTask;
		Task? _disposeTask;

		public ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger, IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder)
			: this(providers, logger, TimeSpan.FromMinutes(1.0), FileReference.Combine(Program.DataDir, "ProjectContexts.json"), null, telemetry, telemetryEventBuilder)
		{
		}

		internal ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger, TimeSpan providerTimeout)
			: this(providers, logger, providerTimeout, (FileReference?)null)
		{
		}

		internal ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger, TimeSpan providerTimeout, FileReference? cacheFile)
			: this(providers, logger, providerTimeout, cacheFile, null)
		{
		}

		internal ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger, TimeSpan providerTimeout, FileReference? cacheFile, ProjectContextCache? cacheOverride, IToolboxTelemetry? telemetry = null, ToolboxTelemetryEventBuilder? telemetryEventBuilder = null)
		{
			_providers = providers.ToList();
			_logger = logger;
			_providerTimeout = providerTimeout;
			_telemetry = telemetry;
			_telemetryEventBuilder = telemetryEventBuilder;
			_cache = cacheOverride ?? (cacheFile == null ? null : new ProjectContextCache(cacheFile));
			_cacheLoadTask = _cache == null ? Task.CompletedTask : Task.Run(LoadCache);
		}

		void LoadCache()
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			bool loaded = false;
			int contextCount = 0;
			string reason = "missing";
			try
			{
				string? cacheFailureReason = null;
				if (_cache != null && _cache.TryLoad(out ProjectContextSnapshot cachedSnapshot, out DateTimeOffset cachedSavedAt, out cacheFailureReason))
				{
					lock (_lockObject)
					{
						if (_stopped)
						{
							reason = "cancelled";
							return;
						}
						_snapshot = cachedSnapshot;
						_hasSnapshot = true;
					}
					loaded = true;
					contextCount = cachedSnapshot.Contexts.Count;
					reason = ProjectContextCache.IsFresh(cachedSavedAt) ? "fresh" : "stale";
					_logger.LogInformation(
						"Loaded {ContextCount} project contexts from {CacheFreshness} cache",
						cachedSnapshot.Contexts.Count,
						ProjectContextCache.IsFresh(cachedSavedAt) ? "fresh" : "stale");
				}
				else if (cacheFailureReason != null)
				{
					reason = "failed";
					_logger.LogWarning("Unable to load project context cache: {Message}", cacheFailureReason);
				}
			}
			catch (Exception ex)
			{
				reason = "failed";
				_logger.LogWarning(ex, "Unable to load project context cache due to an unexpected error.");
			}
			finally
			{
				RecordTelemetry(ToolboxTelemetryEventNames.WorkspaceCacheLoadCompleted, new Dictionary<string, object?>
				{
					["durationMs"] = stopwatch.ElapsedMilliseconds,
					["success"] = loaded,
					["reason"] = reason,
					["returnedContextCount"] = contextCount,
				});
			}
		}

		void RecordTelemetry(string eventName, IReadOnlyDictionary<string, object?> properties)
		{
			try
			{
				if (_telemetry != null && _telemetryEventBuilder != null)
				{
					_telemetry.Record(_telemetryEventBuilder.Create(eventName, properties));
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to record workspace telemetry");
			}
		}

		public async Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
		{
			cancellationToken.ThrowIfCancellationRequested();
			await _cacheLoadTask.WaitAsync(cancellationToken);

			ProjectContextSnapshot snapshot;
			lock (_lockObject)
			{
				snapshot = _snapshot;
			}
			string? configurationKey = GetConfigurationKey();
			return String.Equals(snapshot.ConfigurationKey, configurationKey, StringComparison.Ordinal)
				? snapshot
				: ProjectContextSnapshot.Empty with { ConfigurationKey = configurationKey, IsComplete = false };
		}

		string? GetConfigurationKey()
		{
			string?[] keys = _providers.Select(provider => provider.ConfigurationKey).ToArray();
			return keys.All(key => key == null) ? null : JsonSerializer.Serialize(keys);
		}

		public async Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
		{
			while (true)
			{
				cancellationToken.ThrowIfCancellationRequested();
				ProjectContextSnapshot snapshot = await GetOrStartRefresh().WaitAsync(cancellationToken);
				if (String.Equals(snapshot.ConfigurationKey, GetConfigurationKey(), StringComparison.Ordinal))
				{
					return snapshot;
				}
			}
		}

		Task<ProjectContextSnapshot> GetOrStartRefresh()
		{
			lock (_lockObject)
			{
				if (_stopped)
				{
					return Task.FromCanceled<ProjectContextSnapshot>(new CancellationToken(true));
				}
				if (_refreshTask != null)
				{
					return _refreshTask;
				}
				TaskCompletionSource<ProjectContextSnapshot> source = new TaskCompletionSource<ProjectContextSnapshot>(TaskCreationOptions.RunContinuationsAsynchronously);
				Task<ProjectContextSnapshot> task = source.Task;
				_refreshTask = task;
				_ = CompleteRefreshAsync(source, task);
				return task;
			}
		}

		async Task CompleteRefreshAsync(TaskCompletionSource<ProjectContextSnapshot> source, Task<ProjectContextSnapshot> task)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			int discoveredContextCount = 0;
			int timedOutProviderCount = 0;
			bool usedCachedResult = false;
			ProjectContextSnapshot? snapshot = null;
			Exception? exception = null;
			string? configurationKey = GetConfigurationKey();
			try
			{
				await _cacheLoadTask.WaitAsync(_lifetimeCancellationSource.Token);
				ProjectContextDiscoveryResult[] providerResults = await Task.WhenAll(_providers.Select(DiscoverProviderAsync));
				StringComparer localPathComparer = ProjectContextPath.Comparer;
				ProjectContextSnapshot discoveredSnapshot = new ProjectContextSnapshot
				{
					ConfigurationKey = configurationKey,
					Statuses = providerResults.SelectMany(result => result.Statuses).ToArray(),
					Contexts = providerResults.SelectMany(x => x.Contexts)
						.OrderBy(x => x.Id.WorkspaceId.ProviderId, StringComparer.Ordinal)
						.ThenBy(x => x.Workspace.DisplayName, StringComparer.OrdinalIgnoreCase)
						.ThenBy(x => x.Id.WorkspaceId.WorkspaceKey, StringComparer.Ordinal)
						.ThenBy(x => x.Id.ProjectPath, localPathComparer)
						.ToList(),
					IsComplete = providerResults.All(x => x.IsComplete)
				};
				discoveredContextCount = discoveredSnapshot.Contexts.Count;
				timedOutProviderCount = providerResults.Count(result => result.TimedOut);
				bool refreshSucceeded = discoveredSnapshot.IsComplete;
				DateTimeOffset? authoritativeRefreshTime = refreshSucceeded ? DateTimeOffset.UtcNow : null;
				if (authoritativeRefreshTime.HasValue)
				{
					discoveredSnapshot = discoveredSnapshot with { LastAuthoritativeRefreshTime = authoritativeRefreshTime };
				}

				lock (_lockObject)
				{
					if (!String.Equals(configurationKey, GetConfigurationKey(), StringComparison.Ordinal))
					{
						snapshot = discoveredSnapshot;
					}
					else
					{
						_snapshot = refreshSucceeded || !_hasSnapshot
							? discoveredSnapshot
							: ProjectContextSnapshot.MergeIncomplete(_snapshot, discoveredSnapshot);
						_hasSnapshot = true;
						snapshot = _snapshot;
					}
				}

				HashSet<ProjectContextId> discoveredIds = discoveredSnapshot.Contexts.Select(context => context.Id).ToHashSet();
				usedCachedResult = snapshot.Contexts.Any(context => !discoveredIds.Contains(context.Id));

				if (refreshSucceeded && _cache != null && String.Equals(configurationKey, GetConfigurationKey(), StringComparison.Ordinal))
				{
					try
					{
						_cache.Save(discoveredSnapshot, authoritativeRefreshTime!.Value);
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to save project context cache: {Message}", ex.Message);
					}
				}
			}
			catch (Exception ex)
			{
				exception = ex;
			}

			lock (_lockObject)
			{
				if (ReferenceEquals(_refreshTask, task))
				{
					_refreshTask = null;
				}
			}

			bool cancelled = _lifetimeCancellationSource.IsCancellationRequested || exception is OperationCanceledException;
			bool success = !cancelled && exception == null && snapshot?.IsComplete == true;
			RecordTelemetry(ToolboxTelemetryEventNames.WorkspaceDiscoveryCompleted, new Dictionary<string, object?>
			{
				["durationMs"] = stopwatch.ElapsedMilliseconds,
				["success"] = success,
				["isAuthoritative"] = success,
				["errorKind"] = cancelled ? ToolboxTelemetryErrorKind.Cancelled
					: timedOutProviderCount > 0 ? ToolboxTelemetryErrorKind.Timeout
					: success ? ToolboxTelemetryErrorKind.None : ToolboxTelemetryErrorKind.Unknown,
				["providerCount"] = _providers.Count,
				["timedOutProviderCount"] = timedOutProviderCount,
				["discoveredContextCount"] = discoveredContextCount,
				["returnedContextCount"] = snapshot?.Contexts.Count ?? 0,
				["availableContextCount"] = snapshot?.Contexts.Count(context => context.Availability == ProjectContextAvailability.Available) ?? 0,
				["usedCachedResult"] = usedCachedResult,
			});

			if (exception == null)
			{
				source.TrySetResult(snapshot!);
			}
			else
			{
				source.TrySetException(exception);
			}
		}

		async Task<ProjectContextDiscoveryResult> DiscoverProviderAsync(IProjectContextProvider provider)
		{
			CancellationTokenSource? timeout = null;
			CancellationTokenSource? cancellationSource = null;
			CancellationToken timeoutToken = default;
			CancellationToken discoveryTimeoutToken = default;
			bool cancellationSourcesOwnedByDiscovery = false;
			try
			{
				timeout = new CancellationTokenSource(_providerTimeout);
				timeoutToken = timeout.Token;
				cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(timeoutToken, _lifetimeCancellationSource.Token);
				CancellationTokenSource timeoutSource = timeout;
				CancellationTokenSource cancellationSourceValue = cancellationSource;
				// A fast completion can dispose the sources as soon as ownership transfers below.
				CancellationToken discoveryCancellationToken = cancellationSourceValue.Token;
				Task<ProjectContextDiscoveryResult> discoveryTask = GetOrStartProviderDiscovery(
					provider,
					timeoutSource,
					cancellationSourceValue,
					out cancellationSourcesOwnedByDiscovery,
					out discoveryTimeoutToken,
					discoveryCancellationToken);
				if (cancellationSourcesOwnedByDiscovery)
				{
					timeout = null;
					cancellationSource = null;
				}
				ProjectContextDiscoveryResult result = await discoveryTask.WaitAsync(discoveryCancellationToken);
				IReadOnlyList<ProjectContext> contexts = result.Contexts;
				if (contexts.Any(context =>
					!String.Equals(context.Id.WorkspaceId.ProviderId, provider.ProviderId, StringComparison.Ordinal)
					|| !String.Equals(context.Workspace.Id.ProviderId, provider.ProviderId, StringComparison.Ordinal)
					|| context.Id.WorkspaceId != context.Workspace.Id))
				{
					string message = "Provider returned a context with an invalid workspace identity.";
					_logger.LogWarning(
						"Project context provider {ProviderId} {FailureCategory}: {Message}",
						provider.ProviderId,
						"returned an invalid result",
						message);
					return new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), false);
				}
				return result;
			}
			catch (Exception ex)
			{
				if (_lifetimeCancellationSource.IsCancellationRequested)
				{
					return new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), false);
				}

				// A retry can join work still unwinding after an earlier refresh's timeout.
				bool timedOut = ex is OperationCanceledException && (timeoutToken.IsCancellationRequested || discoveryTimeoutToken.IsCancellationRequested);
				string failureCategory = timedOut ? "timed out" : "failed";
				string message = timedOut ? $"Discovery timed out after {_providerTimeout.TotalSeconds} seconds." : ex.Message;
				_logger.LogWarning(
					ex,
					"Project context provider {ProviderId} {FailureCategory}: {Message}",
					provider.ProviderId,
					failureCategory,
					message);
				return new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), false)
				{
					TimedOut = timedOut,
					Statuses = new[] { new ProjectContextDiscoveryStatus(provider.ProviderId, timedOut ? "Workspace discovery timed out." : "Workspace discovery failed. See the log for details.", false) }
				};
			}
			finally
			{
				cancellationSource?.Dispose();
				timeout?.Dispose();
			}
		}

		Task<ProjectContextDiscoveryResult> GetOrStartProviderDiscovery(
			IProjectContextProvider provider,
			CancellationTokenSource timeout,
			CancellationTokenSource cancellationSource,
			out bool cancellationSourcesOwnedByDiscovery,
			out CancellationToken discoveryTimeoutToken,
			CancellationToken cancellationToken)
		{
			cancellationSourcesOwnedByDiscovery = false;
			discoveryTimeoutToken = timeout.Token;
			lock (_lockObject)
			{
				if (_providerDiscoveryTasks.TryGetValue(provider, out (Task<ProjectContextDiscoveryResult> Task, CancellationToken TimeoutToken) currentDiscovery))
				{
					if (!currentDiscovery.Task.IsCompleted)
					{
						discoveryTimeoutToken = currentDiscovery.TimeoutToken;
						return currentDiscovery.Task;
					}
					_providerDiscoveryTasks.Remove(provider);
				}
				if (_stopped)
				{
					return Task.FromResult(new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), false));
				}

				Task<ProjectContextDiscoveryResult> discoveryTask;
				try
				{
					discoveryTask = Task.Run(() => provider.DiscoverAsync(cancellationToken), cancellationToken);
				}
				catch (Exception ex)
				{
					discoveryTask = Task.FromException<ProjectContextDiscoveryResult>(ex);
				}

				_providerDiscoveryTasks.Add(provider, (discoveryTask, discoveryTimeoutToken));
				cancellationSourcesOwnedByDiscovery = true;
				_ = ObserveProviderDiscoveryAsync(provider, discoveryTask, timeout, cancellationSource);
				return discoveryTask;
			}
		}

		public Task StopAsync(CancellationToken cancellationToken = default)
		{
			Task stopTask;
			lock (_lockObject)
			{
				if (_stopTask == null)
				{
					_stopped = true;
					Task<ProjectContextSnapshot>? refreshTask = _refreshTask;
					Task<ProjectContextDiscoveryResult>[] providerTasks = _providerDiscoveryTasks.Values.Select(discovery => discovery.Task).ToArray();
					_stopTask = StopCoreAsync(refreshTask, providerTasks);
				}
				stopTask = _stopTask;
			}
			return stopTask.WaitAsync(cancellationToken);
		}

		async Task StopCoreAsync(Task<ProjectContextSnapshot>? refreshTask, IReadOnlyList<Task<ProjectContextDiscoveryResult>> providerTasks)
		{
			try
			{
				await _lifetimeCancellationSource.CancelAsync();
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "A project context cancellation callback failed during shutdown.");
			}

			if (refreshTask != null)
			{
				try
				{
					await refreshTask;
				}
				catch (Exception ex)
				{
					_logger.LogDebug(ex, "Project context refresh stopped with an exception: {Message}", ex.Message);
				}
			}

			foreach (Task<ProjectContextDiscoveryResult> providerTask in providerTasks)
			{
				try
				{
					await providerTask;
				}
				catch (Exception ex)
				{
					_logger.LogDebug(ex, "Project context provider stopped with an exception: {Message}", ex.Message);
				}
			}
		}

		public ValueTask DisposeAsync()
		{
			Task disposeTask;
			lock (_disposeLockObject)
			{
				_disposeTask ??= DisposeCoreAsync();
				disposeTask = _disposeTask;
			}
			return new ValueTask(disposeTask);
		}

		async Task DisposeCoreAsync()
		{
			try
			{
				await StopAsync(CancellationToken.None);
			}
			finally
			{
				_lifetimeCancellationSource.Dispose();
			}
		}

		async Task ObserveProviderDiscoveryAsync(
			IProjectContextProvider provider,
			Task<ProjectContextDiscoveryResult> discoveryTask,
			CancellationTokenSource timeout,
			CancellationTokenSource cancellationSource)
		{
			try
			{
				await discoveryTask;
			}
			catch
			{
			}
			finally
			{
				lock (_lockObject)
				{
					if (_providerDiscoveryTasks.TryGetValue(provider, out (Task<ProjectContextDiscoveryResult> Task, CancellationToken TimeoutToken) currentDiscovery)
						&& ReferenceEquals(currentDiscovery.Task, discoveryTask))
					{
						_providerDiscoveryTasks.Remove(provider);
					}
				}
				cancellationSource.Dispose();
				timeout.Dispose();
			}
		}
	}
}
