// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	// App-owned so closing the Tools view cannot abandon the removal-to-install handoff.
	partial class ToolMigrationCoordinator : ObservableObject, IDisposable
	{
		readonly IToolCatalog _catalog;
		readonly Func<IReadOnlyList<ToolMigrationEntry>?> _getMappings;
		readonly Func<IReadOnlySet<ToolId>?> _getInstalledUgsIds;
		readonly JsonConfig<ToolMigrationState> _state;
		readonly ILogger<ToolMigrationCoordinator> _logger;
		readonly Dictionary<ToolId, MigrationItemViewModel> _items = new Dictionary<ToolId, MigrationItemViewModel>();
		readonly HashSet<string> _loggedConflicts = new HashSet<string>(StringComparer.Ordinal);
		List<ToolMigrationAttempt> _pending = new List<ToolMigrationAttempt>();
		IReadOnlyList<ToolMigrationEntry> _configured = Array.Empty<ToolMigrationEntry>();
		readonly bool _stateAvailable = true;
		bool _refreshing;
		bool _disposed;

		/// <summary>Raised after mappings, items, or migration states change.</summary>
		public event Action? OnChanged;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasError))]
		string _errorMessage = String.Empty;

		public bool HasError => !String.IsNullOrEmpty(ErrorMessage);

		public ToolMigrationCoordinator(IToolCatalog catalog, Func<IReadOnlyList<ToolMigrationEntry>?> getMappings, Func<IReadOnlySet<ToolId>?> getInstalledUgsIds, FileReference stateFile, ILogger<ToolMigrationCoordinator> logger)
		{
			_catalog = catalog;
			_getMappings = getMappings;
			_getInstalledUgsIds = getInstalledUgsIds;
			_logger = logger;
			_state = new JsonConfig<ToolMigrationState>(stateFile);
			try
			{
				if (!_state.LoadSettings(throwOnError: true) && FileReference.Exists(stateFile))
				{
					throw new InvalidDataException("Saved migration state must be a JSON object.");
				}
				_pending = NormalizeAttempts(_state.Current.Pending);
			}
			catch (Exception exception)
			{
				_stateAvailable = false;
				ErrorMessage = "Saved migration recovery state could not be loaded. Check the log and correct it before restarting Toolbox. No migration will start.";
				_logger.LogWarning(exception, "Unable to load tool migration recovery state");
			}
			_catalog.OnItemsChanged += RefreshItems;
			RefreshItems();
		}

		/// <summary>Why no migration can start right now, for reasons outside any single tool.</summary>
		public string? BlockReason => !_stateAvailable ? ErrorMessage
			: _items.Values.Any(item => item.IsBusy) ? "Another tool is migrating. Wait for it to finish." : null;

		/// <summary>The migration for a UGS-installed tool, if its definition declares a Toolbox replacement or it has an unfinished attempt.</summary>
		public MigrationItemViewModel? GetItem(ToolId ugsToolId) => _items.GetValueOrDefault(ugsToolId);

		/// <summary>
		/// True when the item is the declared replacement, not yet installed, for a tool that UGS still has installed, according to its last
		/// successful discovery and its UGS card. Unknown UGS state never hides anything.
		/// </summary>
		public bool IsHiddenReplacement(IToolCatalogItem item) => FindHidingEntry(item) != null;

		/// <summary>The mapping whose installed UGS copy stands in for the item, if any.</summary>
		public ToolMigrationEntry? FindHidingEntry(IToolCatalogItem item)
		{
			IReadOnlySet<ToolId>? installed = _getInstalledUgsIds();
			// An installed replacement keeps its card, which has no Install action that could add a second copy
			if (installed == null || item.Source?.Kind == ToolSourceKind.UnrealGameSync || item.Current != null)
			{
				return null;
			}
			// A verified removal clears the UGS card before the next discovery, and the replacement must not vanish with it
			return _configured.FirstOrDefault(entry => installed.Contains(entry.UgsToolId) && entry.MatchesTarget(item.Id, item.Source)
				&& _catalog.Items.Any(candidate => candidate.Id == entry.UgsToolId && candidate.Source?.Kind == ToolSourceKind.UnrealGameSync && candidate.Current != null));
		}

		static List<ToolMigrationAttempt> NormalizeAttempts(IReadOnlyList<ToolMigrationAttempt>? attempts)
		{
			if (attempts == null)
			{
				throw new InvalidDataException("Saved migration attempts must be an array.");
			}
			List<ToolMigrationAttempt> result = new List<ToolMigrationAttempt>();
			foreach (ToolMigrationAttempt attempt in attempts)
			{
				ToolMigrationEntry entry = (attempt?.Entry ?? throw new InvalidDataException("Saved migration attempts must name their mapping.")).Normalize();
				if (result.Any(existing => existing.Entry.UgsToolId == entry.UgsToolId))
				{
					throw new InvalidDataException("Each UGS tool can have only one unfinished migration.");
				}
				result.Add(new ToolMigrationAttempt { Entry = entry });
			}
			return result;
		}

		// Tool definitions are edited independently, so a conflicting declaration disables only the tools involved.
		List<ToolMigrationEntry> SelectUsableMappings(IReadOnlyList<ToolMigrationEntry> mappings)
		{
			List<ToolMigrationEntry> normalized = new List<ToolMigrationEntry>();
			foreach (ToolMigrationEntry mapping in mappings)
			{
				try
				{
					normalized.Add(mapping.Normalize());
				}
				catch (InvalidDataException exception)
				{
					if (_loggedConflicts.Add($"invalid:{mapping.UgsToolId}"))
					{
						_logger.LogWarning("Ignoring the Toolbox migration mapping for UGS tool {UgsToolId}: {Reason}", mapping.UgsToolId, exception.Message);
					}
				}
			}
			List<ToolMigrationEntry> usable = new List<ToolMigrationEntry>();
			foreach (ToolMigrationEntry entry in normalized)
			{
				bool conflicts = normalized.Any(other => !ReferenceEquals(other, entry)
					&& (other.UgsToolId == entry.UgsToolId || other.TargetToolId == entry.TargetToolId || other.UgsToolId == entry.TargetToolId || other.TargetToolId == entry.UgsToolId));
				if (conflicts)
				{
					if (_loggedConflicts.Add($"conflict:{entry.UgsToolId}:{entry.TargetToolId}"))
					{
						_logger.LogWarning("Ignoring the Toolbox migration mapping for UGS tool {UgsToolId}: another tool declares an overlapping replacement. Neither can migrate until the definitions are corrected.", entry.UgsToolId);
					}
				}
				else
				{
					usable.Add(entry);
				}
			}
			return usable;
		}

		string? TrySavePending(ToolMigrationEntry entry, bool pending)
		{
			if (!_stateAvailable || _disposed)
			{
				return "Migration recovery state is unavailable. No new operation started.";
			}
			List<ToolMigrationAttempt> attempts = _pending.Where(attempt => !attempt.Entry.SameMapping(entry)).ToList();
			if (pending)
			{
				attempts.Add(new ToolMigrationAttempt { Entry = entry });
			}

			try
			{
				// Commit intent before removal. Keep it until both stages have completed.
				_state.UpdateSettings(new ToolMigrationState { Pending = attempts });
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to save migration state for {UgsToolId} to {TargetToolId}", entry.UgsToolId, entry.TargetToolId);
				return pending
					? "Migration recovery state could not be saved, so the UGS copy was not removed. Restore access to the Toolbox data directory, then retry."
					: $"The {entry.TargetSourceLabel} version is installed, but recovery state could not be cleared. Restore access to the Toolbox data directory, then retry.";
			}
			_pending = attempts;
			return null;
		}

		// An attempt whose mapping is gone, for a tool UGS still has installed, removed nothing, so there is nothing to recover. Keeping it
		// would leave the UGS card stuck on "Mapping unavailable" with no way to discard it.
		void DiscardAttemptsThatRemovedNothing(IReadOnlySet<ToolId>? installed)
		{
			if (installed == null)
			{
				return;
			}
			foreach (ToolMigrationAttempt attempt in _pending.ToArray())
			{
				ToolId ugsToolId = attempt.Entry.UgsToolId;
				bool configured = _configured.Any(entry => entry.SameMapping(attempt.Entry));
				bool busy = _items.TryGetValue(ugsToolId, out MigrationItemViewModel? item) && item.IsBusy;
				bool ugsInstalled = installed.Contains(ugsToolId)
					&& _catalog.Items.Any(candidate => candidate.Id == ugsToolId && candidate.Source?.Kind == ToolSourceKind.UnrealGameSync && candidate.Current != null);
				// The save failure itself is already logged, and its user-facing text describes a finished install, not a discard
				if (!configured && !busy && ugsInstalled && TrySavePending(attempt.Entry, false) != null && _loggedConflicts.Add($"discard:{ugsToolId}"))
				{
					_logger.LogWarning("Unable to discard the unfinished migration of UGS tool {UgsToolId}, because its recovery record could not be saved", ugsToolId);
				}
			}
		}

		void RefreshItems()
		{
			if (_disposed)
			{
				return;
			}
			_refreshing = true;
			try
			{
				// Unknown mappings are not removed mappings, so keep the last known set until discovery succeeds.
				IReadOnlyList<ToolMigrationEntry>? mappings = _getMappings();
				if (mappings != null)
				{
					_configured = SelectUsableMappings(mappings);
				}
				IReadOnlySet<ToolId>? installed = _getInstalledUgsIds();
				DiscardAttemptsThatRemovedNothing(installed);
				ReconcileItems();
				foreach (MigrationItemViewModel item in _items.Values)
				{
					IToolCatalogItem? ugs = _catalog.Items.FirstOrDefault(candidate => candidate.Id == item.Entry.UgsToolId && candidate.Source?.Kind == ToolSourceKind.UnrealGameSync);
					IToolCatalogItem? target = _catalog.Items.FirstOrDefault(candidate => item.Entry.MatchesTarget(candidate.Id, candidate.Source));
					item.UpdateCatalogItems(ugs, target, installed?.Contains(item.Entry.UgsToolId));
				}
			}
			finally
			{
				_refreshing = false;
			}
			OnItemChanged();
		}

		void ReconcileItems()
		{
			Dictionary<ToolId, (ToolMigrationEntry Entry, bool Configured, bool Pending)> wanted = new Dictionary<ToolId, (ToolMigrationEntry, bool, bool)>();
			foreach (ToolMigrationEntry entry in _configured)
			{
				wanted[entry.UgsToolId] = (entry, true, _pending.Any(attempt => attempt.Entry.SameMapping(entry)));
			}
			foreach (ToolMigrationAttempt attempt in _pending)
			{
				// An unfinished attempt keeps its original target even if the mapping changed or disappeared.
				if (!wanted.TryGetValue(attempt.Entry.UgsToolId, out (ToolMigrationEntry Entry, bool Configured, bool Pending) current) || !current.Entry.SameMapping(attempt.Entry))
				{
					wanted[attempt.Entry.UgsToolId] = (attempt.Entry, false, true);
				}
			}

			foreach ((ToolId id, MigrationItemViewModel item) in _items.ToArray())
			{
				bool keep = wanted.TryGetValue(id, out (ToolMigrationEntry Entry, bool Configured, bool Pending) desired) && item.Entry.SameMapping(desired.Entry) && item.IsConfigured == desired.Configured;
				if (!keep && !item.IsBusy)
				{
					item.OnMigrationChanged -= OnItemChanged;
					item.Dispose();
					_items.Remove(id);
				}
			}
			foreach ((ToolId id, (ToolMigrationEntry entry, bool configured, bool pending)) in wanted)
			{
				if (!_items.ContainsKey(id))
				{
					// Reads the mappings live, since an item kept through a busy migration can outlive its mapping
					bool CanStart() => !_disposed && _stateAvailable && _configured.Any(configuredEntry => configuredEntry.SameMapping(entry)) && !_items.Values.Any(other => other.IsBusy);
					MigrationItemViewModel item = new MigrationItemViewModel(entry, null, null, pending, value => TrySavePending(entry, value), CanStart, _logger, configured);
					item.OnMigrationChanged += OnItemChanged;
					_items.Add(id, item);
				}
			}
		}

		void OnItemChanged()
		{
			if (_disposed || _refreshing)
			{
				return;
			}
			// One migration at a time, because UGS removals share UGS state.
			foreach (MigrationItemViewModel item in _items.Values)
			{
				item.RefreshCanMigrate();
			}
			OnChanged?.Invoke();
		}

		public void Dispose()
		{
			_disposed = true;
			_catalog.OnItemsChanged -= RefreshItems;
			foreach (MigrationItemViewModel item in _items.Values)
			{
				item.OnMigrationChanged -= OnItemChanged;
				item.Dispose();
			}
			_items.Clear();
		}
	}
}
