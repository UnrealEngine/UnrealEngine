// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Aggregates remote Tool Extension sources.
	/// </summary>
	class ToolExtensionCatalog : IToolExtensionCatalog
	{
		static readonly TimeSpan s_refreshInterval = TimeSpan.FromMinutes(5.0);

		readonly IReadOnlyList<IToolExtensionSource> _sources;
		readonly ILogger _logger;
		readonly IToolboxTelemetry? _telemetry;
		readonly ToolboxTelemetryEventBuilder? _telemetryEventBuilder;
		readonly object _lockObject = new object();
		readonly TaskCompletionSource _initialRefreshCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		IReadOnlyList<ToolExtensionInfo> _items = Array.Empty<ToolExtensionInfo>();
		Task? _refreshTask;
		Task? _periodicRefreshTask;
		bool _refreshAgain;
		bool _started;

		public ToolExtensionCatalog(ToolExtensionsDeploySettings settings, ToolExtensionHostRegistry hostRegistry, ILoggerFactory loggerFactory,
			IToolboxTelemetry? telemetry = null, ToolboxTelemetryEventBuilder? telemetryEventBuilder = null)
			: this(CreateSources(settings, hostRegistry, loggerFactory), loggerFactory.CreateLogger<ToolExtensionCatalog>(), telemetry, telemetryEventBuilder)
		{
		}

		public ToolExtensionCatalog(IEnumerable<IToolExtensionSource> sources, ILogger<ToolExtensionCatalog> logger,
			IToolboxTelemetry? telemetry = null, ToolboxTelemetryEventBuilder? telemetryEventBuilder = null)
		{
			_sources = sources.ToArray();
			_logger = logger;
			_telemetry = telemetry;
			_telemetryEventBuilder = telemetryEventBuilder;
		}

		public IReadOnlyList<ToolExtensionInfo> Items
		{
			get
			{
				lock (_lockObject)
				{
					return _items;
				}
			}
		}

		public Task InitialRefreshCompletedTask => _initialRefreshCompletion.Task;

		public event Action? OnItemsChanged;

		public void Start()
		{
			lock (_lockObject)
			{
				if (_started)
				{
					return;
				}
				_started = true;
			}

			LoadCachedItems();
			RequestUpdate();

			lock (_lockObject)
			{
				_periodicRefreshTask ??= Task.Run(PeriodicRefreshLoopAsync);
			}
		}

		public void RequestUpdate()
		{
			lock (_lockObject)
			{
				if (_refreshTask == null || _refreshTask.IsCompleted)
				{
					_refreshTask = Task.Run(RefreshLoopAsync);
				}
				else
				{
					_refreshAgain = true;
				}
			}
		}

		async Task RefreshLoopAsync()
		{
			bool firstRefreshCompleted = false;
			try
			{
				for (;;)
				{
					await RefreshOnceAsync();
					if (!firstRefreshCompleted)
					{
						firstRefreshCompleted = true;
						_initialRefreshCompletion.TrySetResult();
					}

					lock (_lockObject)
					{
						if (!_refreshAgain)
						{
							_refreshTask = null;
							return;
						}
						_refreshAgain = false;
					}
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Tool Extension catalog refresh failed: {ExceptionType}: {Message}", ex.GetType().Name, ex.Message);
				_initialRefreshCompletion.TrySetResult();
				lock (_lockObject)
				{
					_refreshTask = null;
				}
			}
		}

		async Task PeriodicRefreshLoopAsync()
		{
			for (;;)
			{
				await Task.Delay(s_refreshInterval);
				RequestUpdate();
			}
		}

		async Task RefreshOnceAsync()
		{
			List<ToolExtensionInfo> items = new List<ToolExtensionInfo>();
			foreach (IToolExtensionSource source in _sources)
			{
				Stopwatch stopwatch = Stopwatch.StartNew();
				try
				{
					IReadOnlyList<ToolExtensionInfo> sourceItems = await source.GetToolExtensionsAsync(CancellationToken.None);
					items.AddRange(sourceItems);
					IToolExtensionSourceRefreshState? refreshState = source as IToolExtensionSourceRefreshState;
					RecordRefreshTelemetry(source, refreshState?.LastRefreshSucceeded ?? true, stopwatch.ElapsedMilliseconds,
						sourceItems.Count, refreshState?.LastRefreshUsedCachedResult ?? false, refreshState?.LastRefreshErrorKind ?? ToolboxTelemetryErrorKind.None);
				}
				catch (Exception ex)
				{
					RecordRefreshTelemetry(source, false, stopwatch.ElapsedMilliseconds, 0, false,
						ex is TaskCanceledException ? ToolboxTelemetryErrorKind.Timeout
							: ex is OperationCanceledException ? ToolboxTelemetryErrorKind.Cancelled
							: ToolCatalog.ClassifyErrorKind(ex));
					throw;
				}
			}

			SetItems(items);
			OnItemsChanged?.Invoke();
		}

		void RecordRefreshTelemetry(IToolExtensionSource source, bool success, long durationMs, int extensionCount, bool usedCachedResult,
			ToolboxTelemetryErrorKind errorKind)
		{
			if (_telemetry == null || _telemetryEventBuilder == null)
			{
				return;
			}

			IToolExtensionSourceRefreshState? refreshState = source as IToolExtensionSourceRefreshState;
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["sourceKind"] = refreshState?.SourceKind ?? ToolboxTelemetrySourceKind.Unknown,
				["success"] = success,
				["durationMs"] = Math.Max(0, durationMs),
				["returnedExtensionCount"] = extensionCount,
				["usedCachedResult"] = usedCachedResult,
				["errorKind"] = errorKind,
			};
			if (refreshState != null)
			{
				properties["extensionHost"] = refreshState.ExtensionHost;
			}

			_telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.ToolExtensionCatalogRefreshCompleted, properties));
			if (!success)
			{
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		void LoadCachedItems()
		{
			List<ToolExtensionInfo> items = new List<ToolExtensionInfo>();
			foreach (IToolExtensionSource source in _sources)
			{
				IReadOnlyList<ToolExtensionInfo> sourceItems = source.GetCachedToolExtensions();
				items.AddRange(sourceItems);
			}
			if (items.Count == 0)
			{
				return;
			}

			SetItems(items);
			OnItemsChanged?.Invoke();
		}

		void SetItems(List<ToolExtensionInfo> items)
		{
			items.Sort((a, b) =>
			{
				int sourceCompare = StringComparer.OrdinalIgnoreCase.Compare(a.SourceName, b.SourceName);
				if (sourceCompare != 0)
				{
					return sourceCompare;
				}
				return StringComparer.OrdinalIgnoreCase.Compare(a.DisplayName, b.DisplayName);
			});

			lock (_lockObject)
			{
				_items = items;
			}
		}

		static IReadOnlyList<IToolExtensionSource> CreateSources(ToolExtensionsDeploySettings settings, ToolExtensionHostRegistry hostRegistry, ILoggerFactory loggerFactory)
		{
			List<IToolExtensionSource> sources = new List<IToolExtensionSource>();
			foreach (ToolExtensionSourceDeploySettings sourceSettings in settings.Sources)
			{
				if (!sourceSettings.Enabled)
				{
					continue;
				}
				if (String.Equals(sourceSettings.Type, "pluginMarketplaceJson", StringComparison.OrdinalIgnoreCase))
				{
					sources.Add(new PluginMarketplaceJsonToolExtensionSource(
						sourceSettings,
						hostRegistry,
						new HttpClient(),
						loggerFactory.CreateLogger<PluginMarketplaceJsonToolExtensionSource>(),
						GetSourceCacheFile(sourceSettings)));
				}
			}
			return sources;
		}

		static FileReference GetSourceCacheFile(ToolExtensionSourceDeploySettings sourceSettings)
			=> FileReference.Combine(Program.DataDir, "ToolExtensionSources", $"{SanitizeCacheFileName(sourceSettings.Name)}.json");

		static string SanitizeCacheFileName(string value)
		{
			char[] invalidChars = Path.GetInvalidFileNameChars();
			char[] chars = value.Select(x => invalidChars.Contains(x) ? '-' : x).ToArray();
			string sanitized = new string(chars).Trim();
			return String.IsNullOrWhiteSpace(sanitized) ? "source" : sanitized;
		}
	}
}
