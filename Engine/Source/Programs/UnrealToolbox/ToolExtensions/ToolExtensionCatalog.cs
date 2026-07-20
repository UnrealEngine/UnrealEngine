// Copyright Epic Games, Inc. All Rights Reserved.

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
		readonly object _lockObject = new object();
		readonly TaskCompletionSource _initialRefreshCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		IReadOnlyList<ToolExtensionInfo> _items = Array.Empty<ToolExtensionInfo>();
		Task? _refreshTask;
		Task? _periodicRefreshTask;
		bool _refreshAgain;
		bool _started;

		public ToolExtensionCatalog(ToolExtensionsDeploySettings settings, ToolExtensionHostRegistry hostRegistry, ILoggerFactory loggerFactory)
			: this(CreateSources(settings, hostRegistry, loggerFactory), loggerFactory.CreateLogger<ToolExtensionCatalog>())
		{
		}

		public ToolExtensionCatalog(IEnumerable<IToolExtensionSource> sources, ILogger<ToolExtensionCatalog> logger)
		{
			_sources = sources.ToArray();
			_logger = logger;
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
				IReadOnlyList<ToolExtensionInfo> sourceItems = await source.GetToolExtensionsAsync(CancellationToken.None);
				items.AddRange(sourceItems);
			}

			SetItems(items);
			OnItemsChanged?.Invoke();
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
