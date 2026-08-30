// Copyright Epic Games, Inc. All Rights Reserved.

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
		readonly ProjectContextCache? _cache;
		readonly Task _cacheLoadTask;
		readonly object _lockObject = new object();
		readonly object _disposeLockObject = new object();
		readonly CancellationTokenSource _lifetimeCancellationSource = new CancellationTokenSource();
		readonly Dictionary<IProjectContextProvider, Task<ProjectContextDiscoveryResult>> _providerDiscoveryTasks = new Dictionary<IProjectContextProvider, Task<ProjectContextDiscoveryResult>>(ReferenceEqualityComparer.Instance);
		ProjectContextSnapshot _snapshot = ProjectContextSnapshot.Empty;
		bool _hasSnapshot;
		bool _stopped;
		Task<ProjectContextSnapshot>? _refreshTask;
		Task? _stopTask;
		Task? _disposeTask;

		public ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger)
			: this(providers, logger, TimeSpan.FromMinutes(1.0), FileReference.Combine(Program.DataDir, "ProjectContexts.json"))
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

		internal ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger, TimeSpan providerTimeout, FileReference? cacheFile, ProjectContextCache? cacheOverride)
		{
			_providers = providers.ToList();
			_logger = logger;
			_providerTimeout = providerTimeout;
			_cache = cacheOverride ?? (cacheFile == null ? null : new ProjectContextCache(cacheFile));
			_cacheLoadTask = _cache == null ? Task.CompletedTask : Task.Run(LoadCache);
		}

		void LoadCache()
		{
			try
			{
				string? cacheFailureReason = null;
				if (_cache != null && _cache.TryLoad(out ProjectContextSnapshot cachedSnapshot, out DateTimeOffset cachedSavedAt, out cacheFailureReason))
				{
					lock (_lockObject)
					{
						if (_stopped)
						{
							return;
						}
						_snapshot = cachedSnapshot;
						_hasSnapshot = true;
					}
					_logger.LogInformation(
						"Loaded {ContextCount} project contexts from {CacheFreshness} cache",
						cachedSnapshot.Contexts.Count,
						ProjectContextCache.IsFresh(cachedSavedAt) ? "fresh" : "stale");
				}
				else if (cacheFailureReason != null)
				{
					_logger.LogWarning("Unable to load project context cache: {Message}", cacheFailureReason);
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to load project context cache due to an unexpected error.");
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
			bool cancellationSourcesOwnedByDiscovery = false;
			try
			{
				timeout = new CancellationTokenSource(_providerTimeout);
				timeoutToken = timeout.Token;
				cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(timeoutToken, _lifetimeCancellationSource.Token);
				CancellationTokenSource timeoutSource = timeout;
				CancellationTokenSource cancellationSourceValue = cancellationSource;
				Task<ProjectContextDiscoveryResult> discoveryTask = GetOrStartProviderDiscovery(
					provider,
					timeoutSource,
					cancellationSourceValue,
					out cancellationSourcesOwnedByDiscovery,
					cancellationSourceValue.Token);
				if (cancellationSourcesOwnedByDiscovery)
				{
					timeout = null;
					cancellationSource = null;
				}
				ProjectContextDiscoveryResult result = await discoveryTask.WaitAsync(cancellationSourceValue.Token);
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

				bool timedOut = ex is OperationCanceledException && timeoutToken.IsCancellationRequested;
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
			CancellationToken cancellationToken)
		{
			cancellationSourcesOwnedByDiscovery = false;
			lock (_lockObject)
			{
				if (_providerDiscoveryTasks.TryGetValue(provider, out Task<ProjectContextDiscoveryResult>? currentTask))
				{
					if (!currentTask.IsCompleted)
					{
						return currentTask;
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

				_providerDiscoveryTasks.Add(provider, discoveryTask);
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
					Task<ProjectContextDiscoveryResult>[] providerTasks = _providerDiscoveryTasks.Values.ToArray();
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
					if (_providerDiscoveryTasks.TryGetValue(provider, out Task<ProjectContextDiscoveryResult>? currentTask)
						&& ReferenceEquals(currentTask, discoveryTask))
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
