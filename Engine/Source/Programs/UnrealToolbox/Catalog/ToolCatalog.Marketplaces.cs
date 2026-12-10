// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		// Transient diagnostics belong to the source and never enter persisted tool state.
		readonly Dictionary<ToolSourceInfo, string> _marketplaceRefreshErrors = new Dictionary<ToolSourceInfo, string>();
		// A stuck source fails the same way on every poll. Capture each failure once until the source refreshes cleanly, so a later return is reported again.
		readonly HashSet<(IToolMarketplace Marketplace, string Failure)> _capturedMarketplaceFailures = new HashSet<(IToolMarketplace Marketplace, string Failure)>();
		ToolCatalogRefreshState _refreshState = new ToolCatalogRefreshState(false);

		/// <inheritdoc/>
		public ToolCatalogRefreshState RefreshState
		{
			get
			{
				lock (_lifecycleLockObject)
				{
					return _refreshState;
				}
			}
		}

		/// <inheritdoc/>
		public event Action? OnRefreshStateChanged;

		/// <inheritdoc/>
		public string? RefreshError
		{
			get
			{
				lock (_workerThreadLockObject)
				{
					return _marketplaceRefreshErrors.Count == 0 ? null : String.Join(Environment.NewLine, _marketplaceRefreshErrors.Values.Distinct());
				}
			}
		}

		#region Updates

		void BeginCatalogRefresh()
		{
			bool notify;
			lock (_lifecycleLockObject)
			{
				if (_stopTask != null)
				{
					return;
				}
				notify = SetRefreshStateLocked(new ToolCatalogRefreshState(true, _refreshState.Result, SignInRequired: _refreshState.SignInRequired));
			}
			if (notify)
			{
				PostRefreshStateChanged();
			}
		}

		bool SetRefreshStateLocked(ToolCatalogRefreshState state)
		{
			if (_refreshState == state)
			{
				return false;
			}
			_refreshState = state;
			return true;
		}

		void PostRefreshStateChanged()
		{
			if (_mainThreadSynchronizationContext == null || SynchronizationContext.Current == _mainThreadSynchronizationContext)
			{
				NotifyRefreshStateChanged();
			}
			else
			{
				_mainThreadSynchronizationContext.Post(_ => NotifyRefreshStateChanged(), null);
			}
		}

		void NotifyRefreshStateChanged()
		{
			Delegate[] handlers = OnRefreshStateChanged?.GetInvocationList() ?? Array.Empty<Delegate>();
			foreach (Delegate handler in handlers)
			{
				try
				{
					((Action)handler)();
				}
				catch (Exception exception)
				{
					_logger.LogWarning(exception, "Catalog refresh state notification failed");
				}
			}
		}

		async Task UpdateAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				Task updateTask;
				TaskCompletionSource<ToolCatalogRefreshResult>[] refreshRequests;
				lock (_lifecycleLockObject)
				{
					updateTask = _updateEvent.Task;
					refreshRequests = _refreshRequests.ToArray();
					_refreshPassStartsAutomaticUpdates = !_mcpRefreshRequested;
					_mcpRefreshRequested = false;
				}
				BeginCatalogRefresh();

				using (CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken))
				{
					bool complete = false;
					_ = updateTask.ContinueWith(_ =>
					{
						lock (cancellationSource)
						{
							if (!complete)
							{
								cancellationSource.Cancel();
							}
						}
					}, TaskScheduler.Default);

					using ToolboxSentry.Operation? operation = _sentry.StartOperation("catalog.refresh", StartupTraceParent);
					StartupTraceParent = null;
					try
					{
						(ToolCatalogRefreshSummary refreshSummary, ToolCatalogRefreshResult result) = await PollForUpdatesOnceAsync(cancellationSource.Token);
						operation?.SetOutcome(result.ToString(), result == ToolCatalogRefreshResult.Success || result == ToolCatalogRefreshResult.Unavailable ? Sentry.SpanStatus.Ok : Sentry.SpanStatus.InternalError);
						operation?.Dispose();
						_initialRefreshCompletion.TrySetResult(refreshSummary);
						CompleteRefreshRequests(updateTask, refreshRequests, result, cancellationToken);
					}
					catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
					{
						operation?.SetOutcome("cancelled", Sentry.SpanStatus.Cancelled);
						operation?.Dispose();
						_initialRefreshCompletion.TrySetResult(ToolCatalogRefreshSummary.Skipped);
						CompleteCancelledRefresh(updateTask, refreshRequests);
					}
					catch (OperationCanceledException)
					{
						// A non-shutdown cancellation can interrupt a refresh before it returns a summary.
						// The initial refresh gate must still reach a terminal state for callers waiting on startup readiness.
						operation?.SetOutcome("cancelled", Sentry.SpanStatus.Cancelled);
						operation?.Dispose();
						_initialRefreshCompletion.TrySetResult(ToolCatalogRefreshSummary.Skipped);
						CompleteCancelledRefresh(updateTask, refreshRequests);
					}
					catch (Exception ex)
					{
						operation?.Fail(ex, capture: false);
						CaptureOperationFailure(ex, "catalog.refresh");
						_logger.LogError(ex, "Exception while checking for tool updates: {Message}", ex.Message);
						operation?.Dispose();
						_initialRefreshCompletion.TrySetResult(ToolCatalogRefreshSummary.Failed(ToolboxTelemetryErrorKind.Unknown));
						CompleteRefreshRequests(updateTask, refreshRequests, ToolCatalogRefreshResult.Failed, cancellationToken);
					}
					finally
					{
						lock (cancellationSource)
						{
							complete = true;
						}
					}
				}

				await Task.WhenAny(updateTask, Task.Delay(TimeSpan.FromMinutes(5.0), cancellationToken));
			}
		}

		IReadOnlyList<ToolSourceSignIn>? GetRequiredSignIns(ToolCatalogRefreshResult result)
		{
			if (result != ToolCatalogRefreshResult.AuthenticationRequired)
			{
				return null;
			}
			ToolSourceSignIn[] signIns = _marketplaces.OfType<IToolMarketplaceSignIn>()
				.Where(marketplace => marketplace.IsSignInRequired)
				.Select(marketplace => new ToolSourceSignIn(marketplace.SignInName, marketplace.SignInAsync))
				.ToArray();
			return signIns.Length > 0 ? signIns : null;
		}

		void CompleteRefreshRequests(Task updateTask, IReadOnlyList<TaskCompletionSource<ToolCatalogRefreshResult>> requests, ToolCatalogRefreshResult result, CancellationToken cancellationToken)
		{
			bool notify;
			lock (_lifecycleLockObject)
			{
				// A new request may supersede a poll before its cancellation continuation executes.
				if (updateTask.IsCompleted || cancellationToken.IsCancellationRequested || _stopTask != null)
				{
					KeepMcpOriginForNextPassLocked();
					return;
				}
				notify = SetRefreshStateLocked(new ToolCatalogRefreshState(false, result, SignInRequired: GetRequiredSignIns(result)));
				foreach (TaskCompletionSource<ToolCatalogRefreshResult> completion in requests)
				{
					completion.TrySetResult(result);
				}
			}
			if (notify)
			{
				PostRefreshStateChanged();
			}
		}

		// A superseded pass leaves its requests pending for the next pass, which must not start automatic updates for an MCP request either.
		// Called under _lifecycleLockObject, in the same decision that leaves the requests pending.
		void KeepMcpOriginForNextPassLocked()
		{
			_mcpRefreshRequested |= !_refreshPassStartsAutomaticUpdates;
		}

		void CompleteCancelledRefresh(Task? updateTask = null, IReadOnlyList<TaskCompletionSource<ToolCatalogRefreshResult>>? requests = null)
		{
			bool notify;
			lock (_lifecycleLockObject)
			{
				if (updateTask?.IsCompleted == true)
				{
					KeepMcpOriginForNextPassLocked();
					return;
				}
				notify = _refreshState.IsRefreshing && SetRefreshStateLocked(new ToolCatalogRefreshState(false, IsCancelled: true));
				if (requests != null)
				{
					foreach (TaskCompletionSource<ToolCatalogRefreshResult> completion in requests)
					{
						completion.TrySetCanceled(CancellationToken.None);
					}
				}
			}
			if (notify)
			{
				PostRefreshStateChanged();
			}
		}

		async Task<(ToolCatalogRefreshSummary Summary, ToolCatalogRefreshResult Result)> PollForUpdatesOnceAsync(CancellationToken cancellationToken)
		{
			List<MarketplaceTool> marketplaceTools = new List<MarketplaceTool>();
			Dictionary<(ToolSourceInfo? Source, ToolId Id), string> toolRefreshErrors = new Dictionary<(ToolSourceInfo? Source, ToolId Id), string>();
			HashSet<ToolSourceInfo> prunableSources = new HashSet<ToolSourceInfo>();
			HashSet<ToolSourceKind> prunableSourceKinds = new HashSet<ToolSourceKind>();
			int successCount = 0;
			int failureCount = 0;
			ToolboxTelemetryErrorKind firstErrorKind = ToolboxTelemetryErrorKind.None;
			Task<MarketplacePollResult>[] pollTasks = _marketplaces.Select(marketplace => PollMarketplaceAsync(marketplace, cancellationToken)).ToArray();
			MarketplacePollResult[] pollResults = await Task.WhenAll(pollTasks);

			foreach (MarketplacePollResult pollResult in pollResults)
			{
				marketplaceTools.AddRange(pollResult.Tools);
				foreach (ToolMarketplaceException failure in pollResult.ToolFailures ?? Array.Empty<ToolMarketplaceException>())
				{
					if (failure.ToolId is ToolId toolId)
					{
						toolRefreshErrors[(pollResult.Source, toolId)] = failure.Message;
					}
				}
				if (pollResult.Success)
				{
					successCount++;
					if (pollResult.SourceKind.HasValue && pollResult.IsAuthoritative)
					{
						prunableSourceKinds.Add(pollResult.SourceKind.Value);
					}
					if (pollResult.Source != null && pollResult.IsAuthoritative)
					{
						prunableSources.Add(pollResult.Source);
					}
				}
				else
				{
					failureCount++;
					if (firstErrorKind == ToolboxTelemetryErrorKind.None)
					{
						firstErrorKind = pollResult.ErrorKind;
					}
				}
			}

			// Cancellation runs asynchronously, so serialize pending MCP checks with automatic-update queueing.
			lock (_lifecycleLockObject)
			{
				SetMarketplaceTools(marketplaceTools, prunableSources, prunableSourceKinds, _refreshPassStartsAutomaticUpdates && !_mcpRefreshRequested, toolRefreshErrors);
			}
			await RefreshExternalInstallationsAsync(cancellationToken);
			lock (_lifecycleLockObject)
			{
				if (_refreshPassStartsAutomaticUpdates && !_mcpRefreshRequested && !cancellationToken.IsCancellationRequested)
				{
					QueueAutomaticHostUpdates();
				}
			}
			InjectLocalTools();
			bool initialRefreshCompleted = _initialRefreshCompletion.Task.IsCompleted;
			if (!initialRefreshCompleted && HasInstalledWorkspaceTool() && !HasWorkspaceProfileSnapshotForInstalledWorkspaceTools())
			{
				ReplayWorkspaceProfilesFromCachedSnapshot(cancellationToken);
			}
			const int DiskFullHResult = unchecked((int)0x80070070);
			const int HandleDiskFullHResult = unchecked((int)0x80070027);
			try
			{
				await SaveStateAsync(cancellationToken);
			}
			catch (IOException ex) when (ex.HResult is DiskFullHResult or HandleDiskFullHResult)
			{
				// Refresh can use the in-memory catalog. Deployment saves must still propagate failures.
				_logger.LogWarning(ex, "Unable to save refreshed catalog state to {ConfigFile}. Changes remain in memory and will be retried on the next refresh.", _configFile);
			}
			cancellationToken.ThrowIfCancellationRequested();
			ToolCatalogRefreshSummary refreshSummary = ToolCatalogRefreshSummary.Create(_marketplaces.Count, successCount, failureCount, marketplaceTools.Count, firstErrorKind);
			ToolCatalogRefreshResult result = pollResults.Any(poll => poll.RefreshResult == ToolCatalogRefreshResult.AuthenticationRequired)
				? ToolCatalogRefreshResult.AuthenticationRequired
				: pollResults.Any(poll => poll.RefreshResult != ToolCatalogRefreshResult.Success)
					? ToolCatalogRefreshResult.Failed
					: _marketplaces.Any(marketplace => marketplace.IsConfigured) ? ToolCatalogRefreshResult.Success : ToolCatalogRefreshResult.Unavailable;
			return (refreshSummary, result);
		}

		async Task<MarketplacePollResult> PollMarketplaceAsync(IToolMarketplace marketplace, CancellationToken cancellationToken)
		{
			using ToolboxSentry.Operation? operation = _sentry.StartChild("marketplace.refresh");
			operation?.SetTag("source.kind", GetSourceKind(marketplace).ToString());
			ToolSourceInfo? source = (marketplace as IToolMarketplaceSource)?.Source;
			ToolSourceKind? sourceKind = source == null ? GetToolSourceKind(marketplace) : null;
			if (source != null)
			{
				lock (_workerThreadLockObject)
				{
					_marketplaceRefreshErrors.Remove(source);
				}
			}
			Stopwatch stopwatch = Stopwatch.StartNew();
			if (!marketplace.IsConfigured)
			{
				operation?.SetOutcome("not_configured");
				RecordCatalogRefresh(marketplace, success: true, GetElapsedMilliseconds(stopwatch), 0, ToolboxTelemetryErrorKind.None, isAuthoritative: true);
				return new MarketplacePollResult(Array.Empty<MarketplaceTool>(), true, ToolboxTelemetryErrorKind.None, source, sourceKind, true, ToolCatalogRefreshResult.Success);
			}

			try
			{
				IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(cancellationToken);
				bool isAuthoritative = IsAuthoritativeResult(marketplace);
				ToolCatalogRefreshResult refreshResult = marketplace is IToolMarketplaceRefreshState refreshState
					? refreshState.LastRefreshResult : ToolCatalogRefreshResult.Success;
				// A partial refresh returns normally, so its failures need the same capture and support message as a thrown one.
				IReadOnlyList<ToolMarketplaceException> partialFailures = (marketplace as IToolMarketplaceRefreshState)?.LastRefreshPartialFailures ?? Array.Empty<ToolMarketplaceException>();
				foreach (ToolMarketplaceException failure in partialFailures)
				{
					CaptureMarketplaceFailureOnce(marketplace, failure);
				}
				if (isAuthoritative && partialFailures.Count == 0)
				{
					lock (_workerThreadLockObject)
					{
						_capturedMarketplaceFailures.RemoveWhere(captured => captured.Marketplace == marketplace);
					}
				}
				if (source != null && partialFailures.Count > 0)
				{
					lock (_workerThreadLockObject)
					{
						_marketplaceRefreshErrors[source] = String.Join(Environment.NewLine, partialFailures.Select(failure => failure.Message).Distinct());
					}
				}
				operation?.SetTag("authoritative", isAuthoritative ? "true" : "false");
				operation?.SetOutcome(refreshResult.ToString(), refreshResult == ToolCatalogRefreshResult.Success && isAuthoritative ? Sentry.SpanStatus.Ok : Sentry.SpanStatus.InternalError);
				RecordCatalogRefresh(marketplace, success: true, GetElapsedMilliseconds(stopwatch), tools.Count, ToolboxTelemetryErrorKind.None, isAuthoritative, tools);

				return new MarketplacePollResult(tools, true, ToolboxTelemetryErrorKind.None, source, sourceKind, isAuthoritative, refreshResult, partialFailures);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				operation?.SetOutcome("cancelled", Sentry.SpanStatus.Cancelled);
				throw;
			}
			catch (Exception ex)
			{
				operation?.Fail(ex, capture: false);
				CaptureMarketplaceFailureOnce(marketplace, ex);
				ToolboxTelemetryErrorKind errorKind = ClassifyErrorKind(ex);
				operation?.SetOutcome(errorKind.ToString(), errorKind == ToolboxTelemetryErrorKind.Timeout ? Sentry.SpanStatus.DeadlineExceeded : Sentry.SpanStatus.InternalError);
				if (source != null && ex is ToolMarketplaceException)
				{
					lock (_workerThreadLockObject)
					{
						_marketplaceRefreshErrors[source] = ex.Message;
					}
				}
				_logger.LogWarning(ex, "Error polling marketplace: {Message}", ex.Message);
				RecordCatalogRefresh(marketplace, success: false, GetElapsedMilliseconds(stopwatch), 0, errorKind, isAuthoritative: false);
				ToolCatalogRefreshResult refreshResult = errorKind == ToolboxTelemetryErrorKind.Auth
					? ToolCatalogRefreshResult.AuthenticationRequired : ToolCatalogRefreshResult.Failed;
				return new MarketplacePollResult(Array.Empty<MarketplaceTool>(), false, errorKind, source, sourceKind, false, refreshResult);
			}
		}

		void CaptureMarketplaceFailureOnce(IToolMarketplace marketplace, Exception exception)
		{
			lock (_workerThreadLockObject)
			{
				if (!_capturedMarketplaceFailures.Add((marketplace, $"{exception.GetType().FullName}\n{exception.Message}")))
				{
					return;
				}
			}
			CaptureOperationFailure(exception, "marketplace.refresh");
		}

		static bool IsAuthoritativeResult(IToolMarketplace marketplace)
			=> marketplace is IToolMarketplaceRefreshState refreshState ? refreshState.LastRefreshWasAuthoritative : true;

		void RecordCatalogRefresh(IToolMarketplace marketplace, bool success, long durationMs, int returnedToolCount, ToolboxTelemetryErrorKind errorKind, bool isAuthoritative, IReadOnlyList<MarketplaceTool>? tools = null)
		{
			ToolboxTelemetrySourceKind sourceKind = GetSourceKind(marketplace);
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["sourceKind"] = sourceKind,
				["sourceConfigured"] = marketplace.IsConfigured,
				["isAuthoritative"] = isAuthoritative,
				["success"] = success,
				["durationMs"] = durationMs,
				["returnedToolCount"] = returnedToolCount,
				["errorKind"] = errorKind,
			};
			if (sourceKind == ToolboxTelemetrySourceKind.UnrealGameSync && isAuthoritative && tools != null)
			{
				properties["installedToolCount"] = tools.Count(tool => tool.CurrentDeployment != null);
			}

			_telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.CatalogRefreshCompleted, properties));
			if (!success)
			{
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		static long GetElapsedMilliseconds(Stopwatch stopwatch)
		{
			return Math.Max(0, stopwatch.ElapsedMilliseconds);
		}

		static ToolboxTelemetrySourceKind GetSourceKind(IToolMarketplace marketplace)
		{
			if (marketplace is IToolMarketplaceSource marketplaceSource)
			{
				return GetSourceKind(marketplaceSource.Source);
			}

			return marketplace switch
			{
				HordeToolMarketplace => ToolboxTelemetrySourceKind.Horde,
				GitHubToolMarketplace => ToolboxTelemetrySourceKind.GitHub,
				UnrealGameSyncMarketplace => ToolboxTelemetrySourceKind.UnrealGameSync,
				_ => ToolboxTelemetrySourceKind.Unknown,
			};
		}

		static ToolSourceKind? GetToolSourceKind(IToolMarketplace marketplace)
		{
			return marketplace switch
			{
				HordeToolMarketplace => ToolSourceKind.Horde,
				GitHubToolMarketplace => ToolSourceKind.GitHub,
				UnrealGameSyncMarketplace => ToolSourceKind.UnrealGameSync,
				_ => null,
			};
		}

		static ToolboxTelemetrySourceKind GetSourceKind(ToolSourceInfo? source)
		{
			return source?.Kind switch
			{
				ToolSourceKind.Horde => ToolboxTelemetrySourceKind.Horde,
				ToolSourceKind.GitHub => ToolboxTelemetrySourceKind.GitHub,
				ToolSourceKind.UnrealGameSync => ToolboxTelemetrySourceKind.UnrealGameSync,
				ToolSourceKind.External when String.Equals(source.Detail, "Roost", StringComparison.OrdinalIgnoreCase) => ToolboxTelemetrySourceKind.Roost,
				ToolSourceKind.External => ToolboxTelemetrySourceKind.External,
				_ => ToolboxTelemetrySourceKind.Unknown,
			};
		}

		internal void InjectLocalTools(IReadOnlyList<DirectoryReference>? localToolDirs = null)
		{
			localToolDirs ??= Program.LocalToolDirs;
			if (localToolDirs.Count == 0)
			{
				return;
			}

			lock (_workerThreadLockObject)
			{
				Dictionary<ToolId, Item> newItems = new Dictionary<ToolId, Item>(_items);
				foreach (DirectoryReference dir in localToolDirs)
				{
					ToolConfig config;
					try
					{
						config = LoadToolConfig(dir);
					}
					catch (InvalidDataException)
					{
						continue;
					}
					string name = dir.GetDirectoryName();
					if (!StringId.TryParse($"local-{name.ToUpperInvariant()}", out StringId stringId))
					{
						continue;
					}
					ToolId toolId = new ToolId(stringId);
					ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
					CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "local", dir, config);
					ItemState state = new ItemState(name, $"Local tool ({dir.FullName})", null, current, null);

					if (newItems.TryGetValue(toolId, out Item? existing))
					{
						existing._state = state with { IsPinned = existing._state.IsPinned, PinOrder = existing._state.PinOrder };
					}
					else
					{
						newItems[toolId] = new Item(this, toolId, state);
					}
				}
				_items = newItems;
			}
			PostMainThreadUpdate();
		}

		// internal so tests can drive the reverse-dependency mapping computed in UpdateMainThread()
		// without spinning up the background poll loop. Callers in production are still inside
		// the catalog (OnMarketplaceChange / UpdateAsync paths).
		internal void SetMarketplaceTools(IReadOnlyList<MarketplaceTool> marketplaceTools, IReadOnlySet<ToolSourceKind>? prunableSourceKinds = null)
			=> SetMarketplaceTools(marketplaceTools, null, prunableSourceKinds);

		internal void SetMarketplaceTools(IReadOnlyList<MarketplaceTool> marketplaceTools, IReadOnlySet<ToolSourceInfo> prunableSources)
			=> SetMarketplaceTools(marketplaceTools, prunableSources, null);

		void SetMarketplaceTools(IReadOnlyList<MarketplaceTool> marketplaceTools, IReadOnlySet<ToolSourceInfo>? prunableSources, IReadOnlySet<ToolSourceKind>? prunableSourceKinds, bool startAutomaticUpdates = true, IReadOnlyDictionary<(ToolSourceInfo? Source, ToolId Id), string>? toolRefreshErrors = null)
		{
			lock (_workerThreadLockObject)
			{
				foreach (Item externalItem in _items.Values.Where(candidate => candidate._state.ToolOwnedIntegration != null))
				{
					externalItem._state = externalItem._state with { ToolOwnedSourceAvailable = false };
				}
				List<MarketplaceTool> selectedTools = new List<MarketplaceTool>();
				HashSet<ToolId> ambiguousToolIds = new HashSet<ToolId>();
				HashSet<ToolId> rejectedToolIds = new HashSet<ToolId>();
				foreach (IGrouping<ToolId, MarketplaceTool> group in marketplaceTools.GroupBy(tool => tool.Id))
				{
					MarketplaceTool selectedTool;
					if (group.Count() == 1)
					{
						selectedTool = group.First();
					}
					else
					{
						List<MarketplaceTool> ownerCandidates;
						if (_items.TryGetValue(group.Key, out Item? existingItem)
							&& (existingItem._state.Current != null || existingItem._state.ToolOwnedIntegration != null)
							&& existingItem._state.MarketplaceSource != null)
						{
							ownerCandidates = group.Where(tool => Equals(tool.Source, existingItem._state.MarketplaceSource)).ToList();
						}
						else
						{
							ownerCandidates = group.Where(tool => tool.CurrentDeployment != null && tool.CurrentDeployment.Config.Installer == null).ToList();
						}

						if (ownerCandidates.Count != 1)
						{
							ambiguousToolIds.Add(group.Key);
							continue;
						}
						selectedTool = ownerCandidates[0];
					}

					// Validate the selected owner so another source cannot suppress its refresh.
					if (!selectedTool.HasValidLifecycleContract)
					{
						_logger.LogWarning("Ignoring marketplace tool {ToolId} because its lifecycle or descriptor source does not match the catalog entry", group.Key);
						rejectedToolIds.Add(group.Key);
						continue;
					}
					selectedTools.Add(selectedTool);
				}

				Dictionary<ToolId, string> toolIdToName = selectedTools.ToDictionary(tool => tool.Id, tool => tool.Name);
				Dictionary<ToolId, Item> newItems = new Dictionary<ToolId, Item>(_items);
				foreach (ToolId duplicateToolId in ambiguousToolIds)
				{
					_logger.LogWarning("Ignoring marketplace tool {ToolId} because more than one source returned that ID", duplicateToolId);
					_unavailableToolIds.Add(duplicateToolId);
					if (newItems.TryGetValue(duplicateToolId, out Item? duplicateItem))
					{
						duplicateItem._state = duplicateItem._state with { LatestMarketplace = null };
					}
				}

				HashSet<ToolId> marketplaceToolIds = selectedTools.Select(tool => tool.Id).ToHashSet();
				// Ambiguous installed tools are unavailable, but not absent from discovery.
				marketplaceToolIds.UnionWith(ambiguousToolIds);
				marketplaceToolIds.UnionWith(rejectedToolIds);
				foreach (MarketplaceTool tool in selectedTools)
				{
					MarketplaceToolDeployment? latestDeployment = tool.LatestDeployment;
					_unavailableToolIds.Remove(tool.Id);
					List<string>? depNames = null;
					if (tool.DependencyIds != null && tool.DependencyIds.Count > 0)
					{
						depNames = new List<string>();
						foreach (ToolId depId in tool.DependencyIds)
						{
							if (toolIdToName.TryGetValue(depId, out string? depName))
							{
								depNames.Add(depName);
							}
						}
					}

					IReadOnlyList<ToolId>? depIds = tool.DependencyIds;
					bool isPinned = false;
					int pinOrder = 0;

					if (newItems.TryGetValue(tool.Id, out Item? item))
					{
						if (item._state.InvalidToolOwnedState != null)
						{
							if (tool.ToolOwnedIntegration == null || !Equals(item._state.MarketplaceSource, tool.Source))
							{
								_logger.LogWarning("Ignoring marketplace tool {ToolId} from {Source} because its cached tool-owned state from {SavedSource} is invalid", tool.Id, tool.Source, item._state.MarketplaceSource);
								continue;
							}
							item._state = item._state with { InvalidToolOwnedState = null, LifecycleTransitionBlocked = false, LifecycleError = null };
						}
						if (item._state.Current != null && item._state.MarketplaceSource != null && tool.Source != null
							&& (!item._state.SourceIdentityUnverified || item._state.MarketplaceSource.Kind != tool.Source.Kind)
							&& !Equals(item._state.MarketplaceSource, tool.Source))
						{
							marketplaceToolIds.Remove(tool.Id);
							if (item._state.MarketplaceSource.Kind == ToolSourceKind.UnrealGameSync)
							{
								// Authoritative UGS removal can release this ID before the selected offer is processed.
								isPinned = item._state.IsPinned;
								pinOrder = item._state.PinOrder;
								PruneMissingMarketplaceTools(newItems, marketplaceToolIds, prunableSources, prunableSourceKinds, pruneInstalledUgs: true, onlyToolId: tool.Id);
								newItems.TryGetValue(tool.Id, out item);
							}
							if (item != null)
							{
								_logger.LogWarning("Ignoring marketplace tool {ToolId} from {Source} because the installed deployment belongs to {InstalledSource}", tool.Id, tool.Source, item._state.MarketplaceSource);
								continue;
							}
							marketplaceToolIds.Add(tool.Id);
						}
					}
					if (item != null)
					{
						bool hasManagedState = item._state.Current != null || item._state.Pending != null
							|| item._state.LatestMarketplace != null || item._state.MsiLifecycleIntent != null;
						if ((item._state.ToolOwnedIntegration != null && (tool.ToolOwnedIntegration == null || !Equals(item._state.MarketplaceSource, tool.Source)))
							|| (tool.ToolOwnedIntegration != null && (hasManagedState
								|| (item._state.MarketplaceSource != null && !Equals(item._state.MarketplaceSource, tool.Source)))))
						{
							_logger.LogWarning("Ignoring marketplace tool {ToolId} because changing its lifecycle owner or trusted source requires an explicit transition", tool.Id);
							if (item._state.MarketplaceSource != null && Equals(item._state.MarketplaceSource, tool.Source)
								&& (item._state.ToolOwnedIntegration != null) != (tool.ToolOwnedIntegration != null))
							{
								// Keep launch state separate from mutation authority. Another source cannot revoke the owner's authority.
								item._state = item._state with { LifecycleTransitionBlocked = true };
							}
							continue;
						}
						// Old installed IDs also name their directories. Preserve them only
						// when the same live source proves this is the identical artifact.
						if (latestDeployment is { IsCached: false, MatchesLegacyId: not null }
							&& item._state.Current is { } installed
							&& tool.Source != null && Equals(tool.Source, item._state.MarketplaceSource)
							&& latestDeployment.Id != installed.Id
							&& String.Equals(latestDeployment.Version, installed.Version, StringComparison.Ordinal)
							&& latestDeployment.MatchesLegacyId(installed.Id))
						{
							latestDeployment = latestDeployment with { Id = installed.Id };
						}

						if ((item._state.SaveRecovery != null || item._deploymentTask is { IsCompleted: false }) && !Equals(item._state.MarketplaceSource, tool.Source))
						{
							continue;
						}
						if (item._state.LifecycleTransitionBlocked && item._state.ToolOwnedIntegration is ToolOwnedIntegration originalOwner)
						{
							if (tool.ToolOwnedIntegration?.ProfileIdentity.SnapshotKey != originalOwner.ProfileIdentity.SnapshotKey || HasExternalMutation(item._state))
							{
								_logger.LogWarning("Ignoring changed integration for {ToolId} while its ownership transition is blocked", tool.Id);
								continue;
							}
							// A rejected owner offer must not permanently block the unchanged trusted owner.
							item._state = item._state with { LifecycleTransitionBlocked = false };
						}
						bool isUnrealGameSync = tool.Source?.Kind == ToolSourceKind.UnrealGameSync;
						string? msiProductId = isUnrealGameSync ? null : tool.MsiProductId;
						if (msiProductId == null && !item._state.IsManifestMsi && item._state.CurrentMsiProductCode != null)
						{
							msiProductId = item._state.MsiProductId;
						}
						string? managedToolsRoot = isUnrealGameSync ? null : item._state.ManagedToolsRoot;
						if (tool.Source != null && !isUnrealGameSync && managedToolsRoot == null && item._state.Current is { Dir: not null } current
							&& ManagedToolStorage.IsSamePath(GetToolDir(tool.Id, current.Id).FullName, current.Dir.FullName))
						{
							managedToolsRoot = _toolsDir.FullName;
						}
						ToolOwnedToolDescriptor? previousDescriptor = item._state.ToolOwnedIntegration?.ReadDescriptor();
						ToolOwnedToolDescriptor? nextDescriptor = tool.ToolOwnedIntegration?.ReadDescriptor();
						bool sameExternalIdentity = previousDescriptor != null && nextDescriptor != null
							&& previousDescriptor.ContractVersion == nextDescriptor.ContractVersion
							&& previousDescriptor.Platform == nextDescriptor.Platform
							&& (nextDescriptor.ContractVersion == 2
								? previousDescriptor.ExternalInstallation?.AdapterId == nextDescriptor.ExternalInstallation?.AdapterId
								: previousDescriptor.ExternalInstallation?.ExecutablePath == nextDescriptor.ExternalInstallation?.ExecutablePath);
						ToolSourceInfo? marketplaceSource = tool.Source ?? (item._state.SourceIdentityUnverified ? null : item._state.MarketplaceSource);
						item._state = item._state with
						{
							Name = tool.Name,
							Description = tool.Description,
							MsiProductId = msiProductId,
							LatestMarketplace = latestDeployment,
							MarketplaceRefreshError = latestDeployment?.IsCached == false || !Equals(marketplaceSource, item._state.MarketplaceSource) ? null : item._state.MarketplaceRefreshError,
							MarketplaceSource = marketplaceSource,
							SourceIdentityUnverified = item._state.SourceIdentityUnverified && tool.Source == null,
							DependencyNames = KeepIfEqual(item._state.DependencyNames, depNames),
							DependencyIds = KeepIfEqual(item._state.DependencyIds, depIds),
							MarketplaceIcon = KeepIfEqual(item._state.MarketplaceIcon, tool.IconData),
							// Unchanged polls must retain the immutable owner used by in-flight checks.
							ToolOwnedIntegration = item._state.ToolOwnedIntegration?.ProfileIdentity == tool.ToolOwnedIntegration?.ProfileIdentity
								? item._state.ToolOwnedIntegration : tool.ToolOwnedIntegration,
							ToolOwnedSourceAvailable = tool.ToolOwnedIntegration != null,
							// Evidence about one host must not vouch for a different installation identity.
							ExternalObservation = sameExternalIdentity ? item._state.ExternalObservation : null,
							ManagedToolsRoot = managedToolsRoot,
							CurrentMsiProductCode = isUnrealGameSync ? null : item._state.CurrentMsiProductCode,
							CurrentMsiUpgradeCode = isUnrealGameSync ? null : item._state.CurrentMsiUpgradeCode,
							CurrentMsiInstallContext = isUnrealGameSync ? null : item._state.CurrentMsiInstallContext,
							CurrentMsiUserSid = isUnrealGameSync ? null : item._state.CurrentMsiUserSid,
							CurrentMsiPackageSha256 = isUnrealGameSync ? null : item._state.CurrentMsiPackageSha256,
							CurrentMsiManualInstall = isUnrealGameSync ? false : item._state.CurrentMsiManualInstall,
							CurrentMsiRequiresElevation = isUnrealGameSync ? false : item._state.CurrentMsiRequiresElevation,
							ObservedVersion = isUnrealGameSync ? null : item._state.ObservedVersion,
							MsiLifecycleIntent = isUnrealGameSync ? null : item._state.MsiLifecycleIntent,
							MsiLifecycleBlocked = isUnrealGameSync ? false : item._state.MsiLifecycleBlocked,
							LifecycleError = isUnrealGameSync && item._state.SaveRecovery == null ? null : item._state.LifecycleError,
							IsManifestMsi = isUnrealGameSync ? false : item._state.IsManifestMsi,
						};
					}
					else
					{
						item = new Item(this, tool.Id, new ItemState(tool.Name, tool.Description, tool.MsiProductId, null, null, latestDeployment, tool.Source, IsPinned: isPinned, PinOrder: pinOrder, DependencyNames: depNames, DependencyIds: depIds, MarketplaceIcon: tool.IconData, ToolOwnedIntegration: tool.ToolOwnedIntegration, ToolOwnedSourceAvailable: tool.ToolOwnedIntegration != null));
						newItems[item.Id] = item;
					}

					// Discovery must not replace an operation result while its final state write is pending.
					if (item._state.SaveRecovery != null || item._deploymentTask is { IsCompleted: false })
					{
						continue;
					}

					// If the marketplace reports the tool is already installed externally and
					// the catalog doesn't have a current deployment, adopt the external state.
					if (item._state.Current == null && tool.CurrentDeployment != null && tool.CurrentDeployment.Config.Installer == null)
					{
						item._state = item._state with { Current = tool.CurrentDeployment };
					}

					if (item._state.IsManifestMsi
						&& item._state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync)
					{
						ReconcileManifestMsiRegistration(item);
					}
					else if (_isWindows() && item._state.Current != null && IsLegacyMsi(item._state))
					{
						MsiProductResolution resolution = ResolveLegacyMsiRegistration(item);
						ReconcileLegacyMsiResolution(item, resolution, clearWhenNotInstalled: true);
					}

					if (!IsMsiLifecycleBlocked(item._state))
					{
						item._state = item._state with { ObservedVersion = GetObservedVersion(item) };
					}
				}

				PruneMissingMarketplaceTools(newItems, marketplaceToolIds, prunableSources, prunableSourceKinds, pruneInstalledUgs: true);

				_items = newItems;

				ApplyRefreshErrorsAndStartAutomaticUpdates(toolRefreshErrors, startAutomaticUpdates);
			}
			PostMainThreadUpdate();
		}

		// Caller holds the worker lock because this writes item state and can queue update work.
		void ApplyRefreshErrorsAndStartAutomaticUpdates(IReadOnlyDictionary<(ToolSourceInfo? Source, ToolId Id), string>? toolRefreshErrors, bool startAutomaticUpdates)
		{
			// Unavailable locations require an explicit recheck so storage timeouts cannot stall refresh.
			foreach (Item item in _items.Values)
			{
				if (toolRefreshErrors != null)
				{
					toolRefreshErrors.TryGetValue((item._state.MarketplaceSource, item.Id), out string? refreshError);
					if (refreshError == null && item._state.SourceIdentityUnverified && item._state.MarketplaceSource is ToolSourceInfo unverifiedSource)
					{
						// Display a unique same-kind failure without claiming the legacy source identity is verified.
						KeyValuePair<(ToolSourceInfo? Source, ToolId Id), string>[] sourceErrors = toolRefreshErrors
							.Where(error => error.Key.Id == item.Id && error.Key.Source?.Kind == unverifiedSource.Kind).Take(2).ToArray();
						if (sourceErrors.Length == 1)
						{
							refreshError = sourceErrors[0].Value;
						}
					}
					if (refreshError != null)
					{
						item._state = item._state with { MarketplaceRefreshError = refreshError };
					}
				}
				if (startAutomaticUpdates && IsAutomaticUpdateEnabled(item) && item._state.Current != null && !item._state.LifecycleTransitionBlocked
					&& String.IsNullOrWhiteSpace(item._state.LifecycleError) && String.IsNullOrWhiteSpace(item._state.MarketplaceRefreshError) && !IsMsiLifecycleBlocked(item._state))
				{
					bool canAutomaticallyUpdate = item._state.IsManifestMsi
						? _isWindows() && !item._state.CurrentMsiManualInstall
						: !item._state.Current.Config.ManualInstall && String.IsNullOrEmpty(item._state.MsiProductId);
					if (canAutomaticallyUpdate
						&& item._state.LatestMarketplace != null
						&& !item._state.LatestMarketplace.IsCached
						&& item._state.LatestMarketplace.Id != item._state.Current.Id
						&& item._state.RefusedDeploymentId != item._state.LatestMarketplace.Id
						&& item._state.FailedDeploymentId != item._state.LatestMarketplace.Id
						&& !HasObservedLatestVersion(item._state))
					{
						UpdateMarketplaceDeployment(item, item._state.LatestMarketplace, isAutomaticUpdate: true);
					}
				}
			}
		}

		// Each poll returns new list and array instances, which compare by reference. Keeping the
		// existing instance for equal contents lets UpdateMainThread see an unchanged poll as unchanged.
		static IReadOnlyList<T>? KeepIfEqual<T>(IReadOnlyList<T>? existing, IReadOnlyList<T>? next)
			=> existing != null && next != null && existing.SequenceEqual(next) ? existing : next;

		static byte[]? KeepIfEqual(byte[]? existing, byte[]? next)
			=> existing != null && next != null && existing.AsSpan().SequenceEqual(next) ? existing : next;

		static bool HasObservedLatestVersion(ItemState state)
			=> state.ObservedVersion != null
				&& state.LatestMarketplace != null
				&& String.Equals(state.ObservedVersion, state.LatestMarketplace.Version, StringComparison.Ordinal);

		string? GetObservedVersion(Item item)
		{
			if (!String.IsNullOrWhiteSpace(item._state.LifecycleError) || IsMsiLifecycleBlocked(item._state))
			{
				return null;
			}
			if (!_isWindows())
			{
				return null;
			}
			if (item._state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync)
			{
				return null;
			}

			CurrentToolDeploymentInfo? current = item._state.Current;
			if (current == null)
			{
				return null;
			}

			ToolInstalledVersionConfig? installedVersion = current.Config.InstalledVersion;
			void LogObservationFailure(Exception exception)
			{
				_logger.LogWarning(exception, "Unable to observe installed version for tool {ToolId}", item.Id);
			}
			return installedVersion switch
			{
				{ WindowsProductVersionPath: not null } => WindowsInstalledVersion.ReadPeProductVersion(current.Dir, installedVersion.WindowsProductVersionPath, LogObservationFailure),
				{ WindowsFileVersionPath: not null } => _peFileVersionReader == null
					? WindowsInstalledVersion.ReadPeFileVersion(current.Dir, installedVersion.WindowsFileVersionPath, LogObservationFailure)
					: WindowsInstalledVersion.ReadPeFileVersion(true, current.Dir, installedVersion.WindowsFileVersionPath, _peFileVersionReader, LogObservationFailure),
				{ WindowsArpDisplayVersion: not null } => WindowsInstalledVersion.ReadArpDisplayVersion(installedVersion.WindowsArpDisplayVersion, LogObservationFailure),
				{ WindowsMsiProductVersion: true } when item._state.CurrentMsiProductCode != null && item._state.CurrentMsiInstallContext.HasValue
					=> WindowsInstalledVersion.ReadMsiProductVersion(true, new MsiProductInstance(item._state.CurrentMsiProductCode, item._state.CurrentMsiInstallContext.Value, item._state.CurrentMsiUserSid), _msiProductVersionReader, LogObservationFailure),
				_ => null,
			};
		}

		bool PruneMissingMarketplaceTools(Dictionary<ToolId, Item> items, IReadOnlySet<ToolId> marketplaceToolIds, IReadOnlySet<ToolSourceInfo>? prunableSources, IReadOnlySet<ToolSourceKind>? prunableSourceKinds, bool pruneInstalledUgs = false, ToolId? onlyToolId = null)
		{
			if ((prunableSources == null || prunableSources.Count == 0)
				&& (prunableSourceKinds == null || prunableSourceKinds.Count == 0))
			{
				return false;
			}

			bool changed = false;
			foreach ((ToolId id, Item item) in items.ToArray())
			{
				if (onlyToolId is ToolId selectedId && id != selectedId)
				{
					continue;
				}
				ToolSourceInfo? source = item._state.MarketplaceSource;
				bool sourceIsPrunable = source != null
					&& ((prunableSources?.Contains(source) ?? false)
						|| (prunableSourceKinds?.Contains(source.Kind) ?? false));
				if (sourceIsPrunable && !marketplaceToolIds.Contains(id))
				{
					bool availabilityChanged = _unavailableToolIds.Add(id);
					// Only authoritative discovery may discard UGS-owned installed state. Disabling the source retains it.
					if ((item._state.Current == null || (pruneInstalledUgs && source?.Kind == ToolSourceKind.UnrealGameSync))
						&& item._state.ToolOwnedIntegration == null
						&& item._state.InvalidToolOwnedState == null
						&& item._state.ManagedToolsRoot == null
						&& !item._state.AutoUpdateOverride.HasValue
						&& !_preferenceSaveTargets.ContainsKey(id)
						&& item._state.SaveRecovery == null
						&& item._state.MsiLifecycleIntent == null
						&& !item._state.MsiLifecycleBlocked
						&& (item._deploymentTask == null || item._deploymentTask.IsCompleted))
					{
						items.Remove(id);
						_unavailableToolIds.Remove(id);
						changed = true;
					}
					else if (item._state.LatestMarketplace != null || item._state.MarketplaceRefreshError != null)
					{
						// The source no longer offers this tool, so an earlier failure to check its update no longer applies.
						item._state = item._state with { LatestMarketplace = null, MarketplaceRefreshError = null };
						changed = true;
					}
					else if (availabilityChanged)
					{
						changed = true;
					}
				}
			}
			return changed;
		}

		#endregion
	}
}
