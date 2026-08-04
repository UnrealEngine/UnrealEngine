// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	class ProjectContextService : IProjectContextService
	{
		readonly IReadOnlyList<IProjectContextProvider> _providers;
		readonly ILogger<ProjectContextService> _logger;
		readonly TimeSpan _providerTimeout;
		readonly object _lockObject = new object();
		readonly Dictionary<IProjectContextProvider, Task<IReadOnlyList<ProjectContext>>> _providerDiscoveryTasks = new Dictionary<IProjectContextProvider, Task<IReadOnlyList<ProjectContext>>>(ReferenceEqualityComparer.Instance);
		ProjectContextSnapshot _snapshot = ProjectContextSnapshot.Empty;
		bool _hasSnapshot;
		Task<ProjectContextSnapshot>? _refreshTask;

		public ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger)
			: this(providers, logger, TimeSpan.FromMinutes(1.0))
		{
		}

		internal ProjectContextService(IEnumerable<IProjectContextProvider> providers, ILogger<ProjectContextService> logger, TimeSpan providerTimeout)
		{
			_providers = providers.ToList();
			_logger = logger;
			_providerTimeout = providerTimeout;
		}

		public Task<ProjectContextSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
		{
			return GetOrStartRefresh(forceRefresh: false).WaitAsync(cancellationToken);
		}

		public Task<ProjectContextSnapshot> RefreshAsync(CancellationToken cancellationToken = default)
		{
			return GetOrStartRefresh(forceRefresh: true).WaitAsync(cancellationToken);
		}

		Task<ProjectContextSnapshot> GetOrStartRefresh(bool forceRefresh)
		{
			lock (_lockObject)
			{
				if (_refreshTask != null)
				{
					return _refreshTask;
				}
				if (!forceRefresh && _hasSnapshot)
				{
					return Task.FromResult(_snapshot);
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
			try
			{
				IReadOnlyList<ProjectContext>[] providerContexts = await Task.WhenAll(_providers.Select(DiscoverProviderAsync));
				StringComparer localPathComparer = ProjectContextPath.Comparer;
				snapshot = new ProjectContextSnapshot
				{
					Contexts = providerContexts.SelectMany(x => x)
						.OrderBy(x => x.Id.WorkspaceId.ProviderId, StringComparer.Ordinal)
						.ThenBy(x => x.Workspace.DisplayName, StringComparer.OrdinalIgnoreCase)
						.ThenBy(x => x.Id.WorkspaceId.WorkspaceKey, StringComparer.Ordinal)
						.ThenBy(x => x.Id.ProjectPath, localPathComparer)
						.ToList()
				};

				lock (_lockObject)
				{
					_snapshot = snapshot;
					_hasSnapshot = true;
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

		async Task<IReadOnlyList<ProjectContext>> DiscoverProviderAsync(IProjectContextProvider provider)
		{
			using CancellationTokenSource timeout = new CancellationTokenSource(_providerTimeout);
			try
			{
				Task<IReadOnlyList<ProjectContext>> discoveryTask = GetOrStartProviderDiscovery(provider, timeout.Token);
				IReadOnlyList<ProjectContext> contexts = await discoveryTask.WaitAsync(timeout.Token);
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
					return Array.Empty<ProjectContext>();
				}
				return contexts;
			}
			catch (Exception ex)
			{
				bool timedOut = ex is OperationCanceledException && timeout.IsCancellationRequested;
				string failureCategory = timedOut ? "timed out" : "failed";
				string message = timedOut ? $"Discovery timed out after {_providerTimeout.TotalSeconds} seconds." : ex.Message;
				_logger.LogWarning(
					ex,
					"Project context provider {ProviderId} {FailureCategory}: {Message}",
					provider.ProviderId,
					failureCategory,
					message);
				return Array.Empty<ProjectContext>();
			}
		}

		Task<IReadOnlyList<ProjectContext>> GetOrStartProviderDiscovery(IProjectContextProvider provider, CancellationToken cancellationToken)
		{
			lock (_lockObject)
			{
				if (_providerDiscoveryTasks.TryGetValue(provider, out Task<IReadOnlyList<ProjectContext>>? currentTask))
				{
					if (!currentTask.IsCompleted)
					{
						return currentTask;
					}
					_providerDiscoveryTasks.Remove(provider);
				}

				Task<IReadOnlyList<ProjectContext>> discoveryTask;
				try
				{
					discoveryTask = Task.Run(() => provider.DiscoverAsync(cancellationToken), cancellationToken);
				}
				catch (Exception ex)
				{
					discoveryTask = Task.FromException<IReadOnlyList<ProjectContext>>(ex);
				}

				_providerDiscoveryTasks.Add(provider, discoveryTask);
				_ = ObserveProviderDiscoveryAsync(provider, discoveryTask);
				return discoveryTask;
			}
		}

		async Task ObserveProviderDiscoveryAsync(IProjectContextProvider provider, Task<IReadOnlyList<ProjectContext>> discoveryTask)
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
					if (_providerDiscoveryTasks.TryGetValue(provider, out Task<IReadOnlyList<ProjectContext>>? currentTask)
						&& ReferenceEquals(currentTask, discoveryTask))
					{
						_providerDiscoveryTasks.Remove(provider);
					}
				}
			}
		}
	}
}
