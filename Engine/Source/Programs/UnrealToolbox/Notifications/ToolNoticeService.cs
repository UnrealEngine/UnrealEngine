// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Polls once per source, only while that source has installed tools. Notice state never changes deployments.
	/// </summary>
	sealed class ToolNoticeService : IAsyncDisposable
	{
		sealed record class NoticeKey(ToolSourceInfo Source, ToolId ToolId)
		{
			public string SettingsKey => $"{Source.Kind}:{Source.Detail}:{ToolId}";
		}

		sealed class PollState
		{
			public DateTimeOffset NextPoll { get; set; }
			public int Failures { get; set; }
		}

		readonly IToolCatalog _catalog;
		readonly Dictionary<IToolNoticeSource, PollState> _sources;
		readonly JsonConfig<ToolNoticeSettings> _settings;
		readonly Dictionary<string, ToolNotice> _displayedNotices;
		readonly Func<string, string, ToolNotice, Action, Task<bool>> _showNoticeAsync;
		readonly Action<string> _invalidateNotice;
		readonly ILogger<ToolNoticeService> _logger;
		readonly TimeProvider _timeProvider;
		readonly SynchronizationContext? _synchronizationContext;
		readonly BackgroundTask _backgroundTask;
		readonly AsyncEvent _refreshEvent = new AsyncEvent();
		readonly object _lockObject = new object();
		Dictionary<NoticeKey, string> _installedTools = new Dictionary<NoticeKey, string>();
		readonly Dictionary<NoticeKey, ToolNotice> _notices = new Dictionary<NoticeKey, ToolNotice>();
		readonly HashSet<(NoticeKey Key, ToolNotice Notice)> _failedNotices = new HashSet<(NoticeKey Key, ToolNotice Notice)>();
		bool _refreshRequested = true;
		bool _settingsDirty;
		bool _disposed;
		bool _acceptDisplayFailures = true;

		public event Action? OnNoticesChanged;

		public ToolNoticeService(IToolCatalog catalog, IEnumerable<IToolNoticeSource> sources, JsonConfig<ToolNoticeSettings> settings, ToolboxNotificationManager notificationManager, ILogger<ToolNoticeService> logger)
			: this(catalog, sources, settings, notificationManager.ShowToolNoticeAsync, notificationManager.InvalidateToolNotice, logger, TimeProvider.System)
		{
		}

		internal ToolNoticeService(IToolCatalog catalog, IEnumerable<IToolNoticeSource> sources, JsonConfig<ToolNoticeSettings> settings, Func<string, ToolNotice, Task<bool>> showNoticeAsync, ILogger<ToolNoticeService> logger, TimeProvider timeProvider)
			: this(catalog, sources, settings, (_, name, notice, _) => showNoticeAsync(name, notice), _ => { }, logger, timeProvider)
		{
		}

		internal ToolNoticeService(IToolCatalog catalog, IEnumerable<IToolNoticeSource> sources, JsonConfig<ToolNoticeSettings> settings, Func<string, string, ToolNotice, Action, Task<bool>> showNoticeAsync, Action<string> invalidateNotice, ILogger<ToolNoticeService> logger, TimeProvider timeProvider)
		{
			_catalog = catalog;
			_sources = sources.ToDictionary(source => source, _ => new PollState());
			_settings = settings;
			_showNoticeAsync = showNoticeAsync;
			_invalidateNotice = invalidateNotice;
			_logger = logger;
			_timeProvider = timeProvider;
			_synchronizationContext = SynchronizationContext.Current;
			_backgroundTask = new BackgroundTask(PollAsync);
			try
			{
				_settings.LoadSettings(throwOnError: true);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to load displayed tool notices");
			}
			_displayedNotices = new Dictionary<string, ToolNotice>(_settings.Current.DisplayedNotices ?? new Dictionary<string, ToolNotice>(), StringComparer.Ordinal);
			_catalog.OnItemsChanged += CaptureInstalledTools;
			foreach (IToolNoticeSource source in _sources.Keys)
			{
				source.OnStateChanged += RequestRefresh;
			}
			CaptureInstalledTools();
		}

		public void Start() => _backgroundTask.Start();

		public async ValueTask DisposeAsync()
		{
			NoticeKey[] installedTools;
			lock (_lockObject)
			{
				_disposed = true;
				installedTools = _installedTools.Keys.ToArray();
			}
			_catalog.OnItemsChanged -= CaptureInstalledTools;
			foreach (IToolNoticeSource source in _sources.Keys)
			{
				source.OnStateChanged -= RequestRefresh;
			}
			await _backgroundTask.DisposeAsync();
			foreach (NoticeKey key in installedTools)
			{
				_invalidateNotice(key.SettingsKey);
			}
			lock (_lockObject)
			{
				_acceptDisplayFailures = false;
			}
			ApplyFailedDisplays();
			SaveDisplayedNotices();
		}

		public ToolNotice? GetNotice(IToolCatalogItem item)
		{
			lock (_lockObject)
			{
				return item.IsNoticeEligible && item.Source != null && _notices.TryGetValue(new NoticeKey(item.Source, item.Id), out ToolNotice? notice) ? notice : null;
			}
		}

		// Catalog.Items is a UI-thread snapshot. Copy just installed identities before any background work.
		void CaptureInstalledTools()
		{
			Dictionary<NoticeKey, string> installedTools = new Dictionary<NoticeKey, string>();
			foreach (IToolCatalogItem item in _catalog.Items)
			{
				if (item.IsNoticeEligible && item.Source != null)
				{
					installedTools[new NoticeKey(item.Source, item.Id)] = item.Name;
				}
			}
			bool changed;
			bool removedNotices = false;
			NoticeKey[] removedTools;
			lock (_lockObject)
			{
				changed = !_installedTools.Keys.ToHashSet().SetEquals(installedTools.Keys);
				removedTools = _installedTools.Keys.Where(key => !installedTools.ContainsKey(key)).ToArray();
				_installedTools = installedTools;
				foreach (NoticeKey key in removedTools)
				{
					removedNotices |= _notices.Remove(key);
				}
			}
			foreach (NoticeKey key in removedTools)
			{
				_invalidateNotice(key.SettingsKey);
			}
			if (changed)
			{
				RequestRefresh();
			}
			if (removedNotices)
			{
				PublishNoticesChanged();
			}
		}

		void RequestRefresh()
		{
			lock (_lockObject)
			{
				_refreshRequested = true;
			}
			_refreshEvent.Pulse();
		}

		async Task PollAsync(CancellationToken cancellationToken)
		{
			for (; ; )
			{
				Task refreshTask = _refreshEvent.Task;
				await RefreshDueAsync(cancellationToken);
				DateTimeOffset now = _timeProvider.GetUtcNow();
				TimeSpan delay = TimeSpan.FromMinutes(5);
				lock (_lockObject)
				{
					foreach ((IToolNoticeSource source, PollState state) in _sources)
					{
						if (source.IsConfigured && _installedTools.Keys.Any(key => key.Source == source.Source))
						{
							delay = TimeSpan.FromTicks(Math.Min(delay.Ticks, Math.Max(0, (state.NextPoll - now).Ticks)));
						}
					}
				}
				using CancellationTokenSource delayCancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				await Task.WhenAny(refreshTask, Task.Delay(delay, _timeProvider, delayCancellation.Token));
				await delayCancellation.CancelAsync();
				cancellationToken.ThrowIfCancellationRequested();
			}
		}

		// The worker awaits this method so requests and persisted acknowledgements cannot overlap.
		internal async Task RefreshDueAsync(CancellationToken cancellationToken)
		{
			bool forceRefresh;
			lock (_lockObject)
			{
				forceRefresh = _refreshRequested;
				_refreshRequested = false;
			}
			ApplyFailedDisplays();
			SaveDisplayedNotices();
			foreach ((IToolNoticeSource source, PollState state) in _sources)
			{
				cancellationToken.ThrowIfCancellationRequested();
				lock (_lockObject)
				{
					if (_disposed || !source.IsConfigured || !_installedTools.Keys.Any(key => key.Source == source.Source)
						|| (!forceRefresh && state.NextPoll > _timeProvider.GetUtcNow()))
					{
						continue;
					}
				}
				try
				{
					IReadOnlyDictionary<ToolId, ToolNotice>? notices = await source.GetNoticesAsync(cancellationToken);
					cancellationToken.ThrowIfCancellationRequested();
					if (notices != null)
					{
						await ApplyNoticesAsync(source.Source, notices, cancellationToken);
						state.Failures = 0;
					}
					else
					{
						state.Failures = Math.Min(state.Failures + 1, 4);
					}
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					state.Failures = Math.Min(state.Failures + 1, 4);
					_logger.LogWarning(ex, "Unable to refresh tool notices from {Source}", source.Source.Detail);
				}
				state.NextPoll = _timeProvider.GetUtcNow() + GetPollDelay(state.Failures, Random.Shared.NextDouble());
			}
		}

		internal static TimeSpan GetPollDelay(int failures, double jitter)
		{
			double seconds = Math.Min(300, 30 * Math.Pow(2, Math.Clamp(failures, 0, 4)));
			return TimeSpan.FromSeconds(Math.Min(300, seconds * (0.9 + (0.2 * jitter))));
		}

		async Task ApplyNoticesAsync(ToolSourceInfo source, IReadOnlyDictionary<ToolId, ToolNotice> notices, CancellationToken cancellationToken)
		{
			Dictionary<NoticeKey, string> installedTools;
			bool changed = false;
			lock (_lockObject)
			{
				installedTools = _installedTools.Where(pair => pair.Key.Source == source).ToDictionary();
				foreach (NoticeKey key in installedTools.Keys)
				{
					if (notices.TryGetValue(key.ToolId, out ToolNotice? notice))
					{
						changed |= !_notices.TryGetValue(key, out ToolNotice? previous) || previous != notice;
						_notices[key] = notice;
					}
					else
					{
						changed |= _notices.Remove(key);
					}
				}
			}
			if (changed)
			{
				PublishNoticesChanged();
			}
			try
			{
				foreach ((NoticeKey key, string name) in installedTools)
				{
					cancellationToken.ThrowIfCancellationRequested();
					lock (_lockObject)
					{
						if (_disposed || !_installedTools.ContainsKey(key))
						{
							continue;
						}
					}
					if (!notices.TryGetValue(key.ToolId, out ToolNotice? notice))
					{
						// An authoritative clear allows the same message to be posted again later.
						_invalidateNotice(key.SettingsKey);
						_settingsDirty |= _displayedNotices.Remove(key.SettingsKey);
					}
					else if (!_displayedNotices.TryGetValue(key.SettingsKey, out ToolNotice? displayed) || displayed != notice)
					{
						// A replacement retires the previous native route even when its own display fails.
						_settingsDirty |= _displayedNotices.Remove(key.SettingsKey);
						bool submitted = await _showNoticeAsync(key.SettingsKey, name, notice, () => RecordDisplayFailure(key, notice));
						bool invalidate;
						lock (_lockObject)
						{
							invalidate = _disposed || !_installedTools.ContainsKey(key) || !_notices.TryGetValue(key, out ToolNotice? current) || current != notice;
							if (submitted && !invalidate && !_failedNotices.Contains((key, notice)))
							{
								_displayedNotices[key.SettingsKey] = notice;
								_settingsDirty = true;
							}
						}
						if (invalidate)
						{
							_invalidateNotice(key.SettingsKey);
						}
					}
				}
			}
			finally
			{
				// Preserve successful displays even if shutdown interrupts the remaining notifications.
				SaveDisplayedNotices();
			}
		}

		void RecordDisplayFailure(NoticeKey key, ToolNotice notice)
		{
			lock (_lockObject)
			{
				if (!_acceptDisplayFailures)
				{
					return;
				}
				_failedNotices.Add((key, notice));
			}
			_refreshEvent.Pulse();
		}

		// Native callbacks queue failures. Only the polling worker changes persisted acknowledgements.
		void ApplyFailedDisplays()
		{
			(NoticeKey Key, ToolNotice Notice)[] failedNotices;
			lock (_lockObject)
			{
				failedNotices = _failedNotices.ToArray();
				_failedNotices.Clear();
			}
			foreach ((NoticeKey key, ToolNotice notice) in failedNotices)
			{
				if (_displayedNotices.TryGetValue(key.SettingsKey, out ToolNotice? displayed) && displayed == notice)
				{
					_displayedNotices.Remove(key.SettingsKey);
					_settingsDirty = true;
				}
			}
		}

		void SaveDisplayedNotices()
		{
			if (_settingsDirty)
			{
				try
				{
					_settings.UpdateSettings(new ToolNoticeSettings { DisplayedNotices = new Dictionary<string, ToolNotice>(_displayedNotices, StringComparer.Ordinal) });
					_settingsDirty = false;
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to save displayed tool notices");
				}
			}
		}

		void PublishNoticesChanged()
		{
			void Notify()
			{
				Action? handlers;
				lock (_lockObject)
				{
					handlers = _disposed ? null : OnNoticesChanged;
				}
				if (handlers == null)
				{
					return;
				}
				foreach (Action handler in handlers.GetInvocationList().Cast<Action>())
				{
					try
					{
						handler();
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to update a tool notice view");
					}
				}
			}
			if (_synchronizationContext == null)
			{
				Notify();
			}
			else
			{
				_synchronizationContext.Post(_ => Notify(), null);
			}
		}
	}
}
