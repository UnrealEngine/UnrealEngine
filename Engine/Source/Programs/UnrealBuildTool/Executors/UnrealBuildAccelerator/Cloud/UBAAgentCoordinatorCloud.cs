// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	// statusRow, statusColumn, statusText, statusType, statusLink
	using StatusUpdateAction = Action<uint, uint, string, EpicGames.UBA.LogEntryType, string?>;

	/// <summary>
	/// UBA Cloud: a Horde-less coordinator that starts helpers in the
	/// user's own cloud account (or on this machine: the loopback provider) when the scheduler has remote-able work, within
	/// the caps of <see cref="UbaCloudBudget"/>, calls AddClient for each helper's listening agent (the workstation connects
	/// out, so it works behind NAT), and terminates every helper when the build ends. Enabled by
	/// `[UbaController] +Providers=Uba.Provider.Cloud` and a `[Uba.Provider.Cloud]` section, or -UBACloudProvider=.
	/// </summary>
	internal sealed class UBAAgentCoordinatorCloud : IUBAAgentCoordinator, IAsyncDisposable
	{
		/// <summary>Provider names this coordinator handles.</summary>
		public const string ProviderPrefix = UbaCloudConfig.ProviderPrefix;

		const int TimerPeriodMs = 5000;
		const int MaxConnectAttempts = 24; // two minutes of 5 s polls for an agent to come up
		const int MaxPendingMinutes = 15;  // R5: a helper that never got an address by then is given up (terminated)
		static readonly TimeSpan CloseTickWait = TimeSpan.FromMinutes(5);

		readonly ILogger _logger;
		readonly UnrealBuildAcceleratorConfig _ubaConfig;
		readonly UbaCloudConfig _config;
		readonly UbaCloudBudget _budget;
		readonly UbaCloudSecret _sessionCrypto;
		readonly List<UbaCloudHelper> _helpers = [];
		readonly Lock _lock = new();
		readonly DateTime _sessionStartUtc = DateTime.UtcNow;
		IUbaCloudProvider? _provider;
		IUbaAgentCoordinatorScheduler? _scheduler;
		StatusUpdateAction? _updateStatus;
		CancellationToken _cancellationToken;
		Timer? _timer;
		bool _ready;
		bool _closed;
		string _refusal = String.Empty;
		// R5: one tick at a time, and CloseAsync waits for the running one, so a LaunchAsync in flight when the build ends
		// has its helpers recorded (and terminated) instead of leaking them until the dead-man timer
		readonly SemaphoreSlim _tickGate = new(1, 1);
		Task? _closeTask;
		bool _budgetStopped;
		// Helpers given up in a row since the last one that connected (under _lock); at MaxHelpers no more are launched
		// this session. _givenUpIds keeps a helper whose termination failed from being counted again on the next tick.
		int _givenUpInARow;
		readonly HashSet<string> _givenUpIds = new(StringComparer.Ordinal);
		// Set under _lock as soon as the count reaches the stop rule, so a later connection cannot undo the stop
		bool _unreachableLatched;
		bool _unreachableStopped;

		/// <summary>
		/// Coordinators for every enabled `Uba.Provider.Cloud*` provider (usually zero or one). Never throws: a config error
		/// disables the cloud provider with a log line and the build goes on.
		/// </summary>
		public static IEnumerable<IUBAAgentCoordinator> Init(ILogger logger, IEnumerable<TargetDescriptor> targetDescriptors, UnrealBuildAcceleratorConfig ubaConfig)
		{
			List<IUBAAgentCoordinator> result = [];
			if (ubaConfig.bDisableRemote)
			{
				return result;
			}
			try
			{
				IEnumerable<string> providers = (Unreal.IsBuildMachine()
					? ubaConfig.BuildMachineProviders.Concat(ubaConfig.IniBuildMachineProviders)
					: ubaConfig.Providers.Concat(ubaConfig.IniProviders))
					.Where(x => !String.IsNullOrEmpty(x) && x.StartsWith(ProviderPrefix, StringComparison.Ordinal)).Distinct();
				CommandLineArguments? arguments = targetDescriptors.FirstOrDefault()?.AdditionalArguments;
				string? commandLineProvider = arguments?.GetStringOrDefault("-UBACloudProvider=", null);
				if (!providers.Any() && !String.IsNullOrEmpty(commandLineProvider))
				{
					providers = [ProviderPrefix];
				}
				foreach (string provider in providers)
				{
					ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, targetDescriptors.FirstOrDefault()?.ProjectFile?.Directory, BuildHostPlatform.Current.Platform);
					UbaCloudConfig config = UbaCloudConfig.Load(ini, provider, arguments);
					if (config.Enabled && config.MaxHelpers > 0)
					{
						result.Add(new UBAAgentCoordinatorCloud(logger, ubaConfig, config));
					}
				}
			}
			catch (Exception ex)
			{
				logger.LogWarning("UbaCloud: disabled ({Message})", UbaCloudRedactor.Redact(ex.Message));
			}
			return result;
		}

		UBAAgentCoordinatorCloud(ILogger logger, UnrealBuildAcceleratorConfig ubaConfig, UbaCloudConfig config, UbaCloudSecret? sessionCrypto = null)
		{
			_logger = logger;
			_ubaConfig = ubaConfig;
			_config = config;
			_budget = new UbaCloudBudget(config);
			_sessionCrypto = sessionCrypto ?? new UbaCloudSecret(UBAExecutor.CreateCrypto()); // per session; registered with the redactor
		}

		/// <summary>
		/// A coordinator for another UBA host (the editor's UbaController, through `-Mode=UbaCloudHelpers`): the host
		/// owns the session key and its own AddClient; this one only provisions helpers.
		/// </summary>
		internal static UBAAgentCoordinatorCloud CreateForHost(ILogger logger, UnrealBuildAcceleratorConfig ubaConfig, UbaCloudConfig config, UbaCloudSecret sessionCrypto)
			=> new(logger, ubaConfig, config, sessionCrypto) { _demandIsTotal = true };

		// R5 (UbaCloudHelpersMode.cs:55): a host's demand (`target <cores>`) is its whole remote demand, including the work
		// its connected helpers already run, so their cores come off it; before, every tick launched more helpers, up to
		// MaxHelpers/MaxCores
		bool _demandIsTotal;

		/// <summary>The host reports that its AddClient to this helper succeeded (`added ip port`): only then is it Connected.</summary>
		internal void HostAdded(string address, int port)
		{
			lock (_lock)
			{
				foreach (UbaCloudHelper helper in _helpers.Where(h => h.Address == address && h.Port == port && h.State != UbaCloudHelperState.Terminated))
				{
					if (!helper.Connected)
					{
						helper.Connected = true;
						_givenUpInARow = 0;
						_logger.LogInformation("UbaCloud: helper {Helper} connected (host)", helper);
					}
				}
			}
		}

		IUbaCloudProvider CreateProvider()
		{
			string root = Path.Combine(_ubaConfig.RootDir ?? Path.Combine(Path.GetTempPath(), "UnrealBuildAccelerator"), "Cloud");
			return _config.Provider.ToUpperInvariant() switch
			{
				"LOOPBACK" => new UbaCloudLoopbackProvider(_config, root, _logger),
				"AWS" => new UbaCloudAwsProvider(_config, _logger),
				"GCP" => new UbaCloudGcpProvider(_config, _logger),
				"AZURE" => new UbaCloudAzureProvider(_config, _logger),
				_ => throw new NotSupportedException($"UbaCloud provider '{_config.Provider}' (Aws, Gcp, Azure, Loopback)"),
			};
		}

		/// <inheritdoc/>
		public DirectoryReference? GetUBARootDir() => null;

		/// <inheritdoc/>
		public Task InitAsync(UBAExecutor executor, StatusUpdateAction updateStatus, CancellationToken cancellationToken)
			=> InitCoreAsync(executor.AgentCoordinatorInitialized, updateStatus, cancellationToken);

		/// <summary>InitAsync without a UBA executor (the helper mode reports through `initialized`).</summary>
		internal async Task InitCoreAsync(Action<bool> initialized, StatusUpdateAction updateStatus, CancellationToken cancellationToken)
		{
			_updateStatus = updateStatus;
			_cancellationToken = cancellationToken;
			bool ok = false;
			try
			{
				_updateStatus(0, 1, $"UbaCloud ({_config.Provider})", EpicGames.UBA.LogEntryType.Info, null);
				string? budget = _budget.BudgetRefusal(DateTime.UtcNow);
				if (budget != null)
				{
					_refusal = budget;
					return;
				}
				_provider = CreateProvider();
				(bool initOk, string reason) = await _provider.InitAsync(cancellationToken);
				if (!initOk)
				{
					_refusal = reason;
					return;
				}
				int swept = await _provider.SweepOrphansAsync(cancellationToken);
				if (swept > 0)
				{
					_logger.LogInformation("UbaCloud: terminated {Count} helper(s) an earlier session left behind", swept);
				}
				ok = true;
			}
			catch (Exception ex)
			{
				_refusal = UbaCloudRedactor.Redact(ex.Message);
			}
			finally
			{
				if (!ok)
				{
					_logger.LogInformation("UbaCloud: not used this build ({Reason})", _refusal);
					_updateStatus?.Invoke(0, 6, $"Not used: {_refusal}", EpicGames.UBA.LogEntryType.Info, null);
				}
				else
				{
					_updateStatus?.Invoke(0, 6, "Ready", EpicGames.UBA.LogEntryType.Info, null);
				}
				initialized(ok);
				lock (_lock)
				{
					_ready = ok;
					if (_ready && _scheduler != null)
					{
						StartTimer();
					}
				}
			}
		}

		/// <summary>Why the coordinator is not used (empty when it is).</summary>
		internal string Refusal => _refusal;

		/// <inheritdoc/>
		public UnrealBuildAcceleratorCacheConfig? RequestCacheServer(CancellationToken cancellationToken) => null; // (Won't now)

		/// <inheritdoc/>
		public void Start(IUbaAgentCoordinatorScheduler scheduler, Func<LinkedAction, bool> canRunRemotely)
		{
			lock (_lock)
			{
				_scheduler = scheduler;
				if (_ready)
				{
					StartTimer();
				}
			}
		}

		void StartTimer()
		{
			_timer ??= new Timer(_ => _ = TickAsync(), null, 0, Timeout.Infinite);
		}

		/// <summary>
		/// Adds the most the just-launched helpers can cost to the ledger: they power off after MaxSessionMinutes and their
		/// expiry tag is 10 minutes later.
		/// </summary>
		/// <param name="launched">The helpers just launched</param>
		void ReserveInLedger(IReadOnlyList<UbaCloudHelper> launched)
		{
			if (String.Equals(_config.Provider, "Loopback", StringComparison.OrdinalIgnoreCase)) // loopback helpers cost nothing
			{
				return;
			}
			try
			{
				_budget.Reserve([.. launched], TimeSpan.FromMinutes(_config.MaxSessionMinutes + 10), DateTime.UtcNow, _config.Provider);
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogWarning("UbaCloud: cost ledger not written, so these helpers are not counted against MonthlyBudgetUsd until the session closes ({Message})", ex.Message);
			}
		}

		async Task TickAsync()
		{
			if (!await _tickGate.WaitAsync(0))
			{
				return;
			}
			try
			{
				if (_provider == null || _scheduler == null || _closed)
				{
					return;
				}
				List<UbaCloudHelper> snapshot;
				lock (_lock)
				{
					snapshot = [.. _helpers];
				}
				await _provider.RefreshAsync(snapshot, _cancellationToken);
				ConnectReadyHelpers(snapshot);
				await GiveUpUnreachableAsync(snapshot);
				if (_closed)
				{
					return;
				}

				bool sessionOver = (DateTime.UtcNow - _sessionStartUtc).TotalMinutes > _config.MaxSessionMinutes;
				if (_scheduler.IsEmpty || _cancellationToken.IsCancellationRequested || sessionOver)
				{
					return;
				}
				_scheduler.GetProcessWeightThatCanRunRemotelyNow(out double totalWeight, out double _, out double _);
				int pendingCores = snapshot.Where(h => h.State != UbaCloudHelperState.Terminated && !h.Connected).Sum(h => Math.Max(h.Cores, CoresEach()));
				int connectedCores = _demandIsTotal ? snapshot.Where(h => h.State != UbaCloudHelperState.Terminated && h.Connected).Sum(h => Math.Max(h.Cores, CoresEach())) : 0;
				double unmet = totalWeight - pendingCores - connectedCores;
				double threshold = _ubaConfig.bForceBuildAllRemote ? 0 : _config.QueueThreshold;
				if (unmet <= threshold)
				{
					return;
				}
				int wanted = (int)Math.Ceiling(unmet / CoresEach());
				int allowed = Math.Min(wanted, _budget.HelpersAllowed(snapshot, CoresEach()));
				if (allowed <= 0)
				{
					return;
				}
				// R5: the month's budget with this session's running estimate, every tick (no new helpers past it)
				bool unreachableLatched;
				lock (_lock)
				{
					unreachableLatched = _unreachableLatched;
				}
				if (unreachableLatched)
				{
					if (!_unreachableStopped)
					{
						_unreachableStopped = true;
						_logger.LogWarning("UbaCloud: no more helpers this session: {Count} helper(s) in a row never answered. If this workstation's public IP changed since setup, run -Mode=UbaCloud -Setup again to allow the new one", Math.Max(1, _config.MaxHelpers));
					}
					return;
				}
				string? overBudget = String.Equals(_config.Provider, "Loopback", StringComparison.OrdinalIgnoreCase) ? null
					: _budget.BudgetRefusal(DateTime.UtcNow, _budget.EstimateUsd(snapshot, DateTime.UtcNow));
				if (overBudget != null)
				{
					if (!_budgetStopped)
					{
						_budgetStopped = true;
						_logger.LogWarning("UbaCloud: no more helpers this session: {Reason}", overBudget);
					}
					return;
				}
				IReadOnlyList<UbaCloudHelper> launched = await _provider.LaunchAsync(allowed, _sessionCrypto, _cancellationToken);
				if (launched.Count > 0)
				{
					ReserveInLedger(launched);
					lock (_lock)
					{
						_helpers.AddRange(launched);
					}
					_logger.LogInformation("UbaCloud: requested {Count} helper(s) ({Provider}; queue weight {Weight:F0}; {Live} live)", launched.Count, _provider.Name, totalWeight, snapshot.Count + launched.Count);
					ConnectReadyHelpers(launched);
				}
				UpdateStatus();
			}
			catch (Exception ex)
			{
				if (!_cancellationToken.IsCancellationRequested)
				{
					_logger.LogInformation("UbaCloud: {Message}", UbaCloudRedactor.Redact(ex.Message));
				}
			}
			finally
			{
				_tickGate.Release();
				if (!_closed)
				{
					try
					{
						_timer?.Change(TimerPeriodMs, Timeout.Infinite);
					}
					catch (ObjectDisposedException)
					{
					}
				}
			}
		}

		/// <summary>
		/// R5 (UBAAgentCoordinatorCloud.cs:228): a helper past MaxConnectAttempts, or still without an address after
		/// MaxPendingMinutes, is terminated now: it billed for the whole session and counted as pending cores for ever,
		/// which also blocked new launches.
		/// </summary>
		async Task GiveUpUnreachableAsync(IReadOnlyList<UbaCloudHelper> snapshot)
		{
			DateTime now = DateTime.UtcNow;
			List<UbaCloudHelper> stale = snapshot.Where(h => !h.Connected && h.State != UbaCloudHelperState.Terminated
				&& (h.ConnectAttempts >= MaxConnectAttempts || (h.State == UbaCloudHelperState.Pending && (now - h.LaunchedUtc).TotalMinutes > MaxPendingMinutes))).ToList();
			if (stale.Count == 0 || _provider == null)
			{
				return;
			}
			lock (_lock)
			{
				// checked again under the lock that HostAdded takes, and counted now, before the await, so a helper that
				// connects meanwhile resets the count after these failures; each helper is counted once
				stale = [.. stale.Where(h => !h.Connected)];
				_givenUpInARow += stale.Count(h => _givenUpIds.Add(h.Id));
				_unreachableLatched |= IsUnreachableStop(_givenUpInARow, _config.MaxHelpers);
			}
			if (stale.Count == 0)
			{
				return;
			}
			_logger.LogWarning("UbaCloud: giving up {Count} helper(s) whose agent never answered: {Helpers}", stale.Count, String.Join(", ", stale.Select(h => h.Id)));
			try
			{
				await _provider.TerminateAsync(stale, _cancellationToken);
			}
			catch (Exception ex)
			{
				_logger.LogError("UbaCloud: terminating unreachable helpers failed ({Message}); CloseAsync retries", UbaCloudRedactor.Redact(ex.Message));
				return;
			}
			foreach (UbaCloudHelper helper in stale)
			{
				helper.State = UbaCloudHelperState.Terminated;
				helper.EndedUtc ??= now;
			}
		}

		/// <summary>
		/// Whether launching stops for the rest of the session: as many helpers as MaxHelpers were given up in a row without
		/// one connecting, for example because the workstation's public IP is no longer the one the firewall allows.
		/// </summary>
		/// <param name="givenUpInARow">Helpers given up since the last one that connected</param>
		/// <param name="maxHelpers">The session's MaxHelpers</param>
		/// <returns>True when no more helpers are launched</returns>
		internal static bool IsUnreachableStop(int givenUpInARow, int maxHelpers) => givenUpInARow >= Math.Max(1, maxHelpers);

		int CoresEach() => String.Equals(_config.Provider, "Loopback", StringComparison.OrdinalIgnoreCase) ? _config.LoopbackCores : _config.CoresPerHelper;

		void ConnectReadyHelpers(IEnumerable<UbaCloudHelper> helpers)
		{
			IUbaAgentCoordinatorScheduler? scheduler = _scheduler;
			if (scheduler == null)
			{
				return;
			}
			foreach (UbaCloudHelper helper in helpers)
			{
				if (helper.Connected || helper.State != UbaCloudHelperState.Running || helper.Address == null || helper.ConnectAttempts >= MaxConnectAttempts)
				{
					continue;
				}
				helper.ConnectAttempts++;
				if (scheduler.AddClient(helper.Address, helper.Port, _sessionCrypto.Reveal()))
				{
					helper.Connected = true;
					lock (_lock)
					{
						_givenUpInARow = 0;
					}
					_logger.LogInformation("UbaCloud: helper {Helper} connected", helper);
				}
			}
		}

		void UpdateStatus()
		{
			int live, connected;
			lock (_lock)
			{
				live = _helpers.Count(h => h.State != UbaCloudHelperState.Terminated);
				connected = _helpers.Count(h => h.Connected && h.State != UbaCloudHelperState.Terminated);
			}
			_updateStatus?.Invoke(0, 6, $"{connected}/{live} helper(s)", EpicGames.UBA.LogEntryType.Info, null);
		}

		/// <inheritdoc/>
		public void Stop()
		{
			lock (_lock)
			{
				_closed = true;
			}
		}

		/// <inheritdoc/>
		public void Done()
		{
			lock (_lock)
			{
				_closed = true;
			}
		}

		/// <inheritdoc/>
		public Task CloseAsync()
		{
			// R5 (UBAAgentCoordinatorCloud.cs:372): once only; UBAExecutor calls it several times (and from finally), which
			// recorded the ledger twice and ran terminates concurrently
			lock (_lock)
			{
				_closed = true;
				_closeTask ??= CloseCoreAsync();
				return _closeTask;
			}
		}

		async Task CloseCoreAsync()
		{
			await Task.Yield();
			if (_timer != null)
			{
				await _timer.DisposeAsync();
				_timer = null;
			}
			// R5 (UBAAgentCoordinatorCloud.cs:340): wait for a tick in flight (its LaunchAsync may still be creating helpers)
			bool gotGate = await _tickGate.WaitAsync(CloseTickWait);
			if (!gotGate)
			{
				_logger.LogError("UbaCloud: a helper launch was still running after {Minutes} min at the end of the build; helpers it creates are removed by the next session's sweep or their dead-man timer", CloseTickWait.TotalMinutes);
			}
			List<UbaCloudHelper> helpers;
			lock (_lock)
			{
				helpers = [.. _helpers];
			}
			if (_provider != null)
			{
				try
				{
					using CancellationTokenSource timeout = new(TimeSpan.FromMinutes(2));
					await _provider.TerminateAsync(helpers.Where(h => h.State != UbaCloudHelperState.Terminated).ToList(), timeout.Token);
				}
				catch (Exception ex)
				{
					_logger.LogError("UbaCloud: terminating helpers failed ({Message}); the next session's sweep and the helpers' dead-man timer remove them", UbaCloudRedactor.Redact(ex.Message));
				}
				await _provider.DisposeAsync();
				_provider = null;
			}
			if (helpers.Count > 0)
			{
				DateTime now = DateTime.UtcNow;
				foreach (UbaCloudHelper helper in helpers)
				{
					helper.EndedUtc ??= now;
				}
				_logger.LogInformation("UbaCloud: {Count} helper(s), {Connected} connected, {CoreHours:F2} core-hours, estimated ${Usd:F2} ({Provider})",
					helpers.Count, helpers.Count(h => h.Connected), UbaCloudBudget.CoreHours(helpers, now), _budget.EstimateUsd(helpers, now), _config.Provider);
				try
				{
					if (!String.Equals(_config.Provider, "Loopback", StringComparison.OrdinalIgnoreCase)) // loopback helpers cost nothing
					{
						_budget.Record(helpers, now, _config.Provider);
					}
				}
				catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
				{
					_logger.LogWarning("UbaCloud: cost ledger not written, so this session's spend is not counted against MonthlyBudgetUsd ({Message})", ex.Message);
				}
			}
			if (gotGate)
			{
				_tickGate.Release();
			}
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			await CloseAsync();
			// A tick still running after CloseTickWait releases the gate itself later; dispose the gate only when it is free
			if (_tickGate.CurrentCount > 0)
			{
				_tickGate.Dispose();
			}
		}
	}
}
