// Copyright Epic Games, Inc. All Rights Reserved.

using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Compute.Clients;
using EpicGames.Horde.Server;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	// statusRow, statusColumn, statusText, statusType, statusLink
	using StatusUpdateAction = Action<uint, uint, string, EpicGames.UBA.LogEntryType, string?>;

	internal class UBAAgentCoordinatorHorde : IUBAAgentCoordinator, IDisposable
	{
		public static string ProviderPrefix = "Uba.Provider.Horde";

		public static UnrealBuildAcceleratorHordeConfig CreateHordeConfig(string provider, CommandLineArguments? additionalArguments = null, DirectoryReference? projectDir = null)
		{
			UnrealBuildAcceleratorHordeConfig config = new();

			ConfigHierarchy engineIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectDir, BuildHostPlatform.Current.Platform);
			config.LoadConfigProvider(engineIni, provider);

			if (provider == ProviderPrefix)
			{
				XmlConfig.ApplyTo(config);
			}

			if (Unreal.IsBuildMachine())
			{
				string? hordeUrl = HordeEnvVars.HordeUrl?.ToString();
				if (!String.IsNullOrEmpty(hordeUrl))
				{
					config.HordeServer = hordeUrl;
				}
			}

			if (config.HordeEnabled?.Equals("False", StringComparison.OrdinalIgnoreCase) == true || (config.HordeEnabled?.Equals("BuildMachineOnly", StringComparison.OrdinalIgnoreCase) == true && !Unreal.IsBuildMachine()))
			{
				config.bDisableHorde = true;
			}

			additionalArguments?.ApplyTo(config);

			// Sentry is currently unsupported for non-Windows and non-x64
			if (!OperatingSystem.IsWindows() || RuntimeInformation.ProcessArchitecture != Architecture.X64)
			{
				config.UBASentryUrl = null;
			}

			// Normalize URLs
#pragma warning disable CA1308 // Normalize strings to uppercase - URLs are conventionally lowercased
			config.HordeServer = config.HordeServer?.TrimEnd('/').ToLowerInvariant();
			config.UBASentryUrl = config.UBASentryUrl?.TrimEnd('/').ToLowerInvariant();
#pragma warning restore CA1308

			return config;
		}

		public static IEnumerable<IUBAAgentCoordinator> Init(ILogger logger, IEnumerable<TargetDescriptor> targetDescriptors, UnrealBuildAcceleratorConfig ubaConfig, ref string remoteConnectionMode)
		{
			IEnumerable<string> providers = Unreal.IsBuildMachine()
				? [.. ubaConfig.BuildMachineProviders, .. ubaConfig.IniBuildMachineProviders]
				: [.. ubaConfig.Providers, .. ubaConfig.IniProviders];
			providers = providers.Distinct().Where(x => !String.IsNullOrEmpty(x) && x.StartsWith(ProviderPrefix, StringComparison.Ordinal));

			if (!providers.Any())
			{
				providers = [ProviderPrefix];
			}

			// We group configs based on hordeserver/token to be able to have only one connection for configs having matching server/token.

			List<IGrouping<string, UnrealBuildAcceleratorHordeConfig>> configGroups = [.. providers
				.SelectMany(provider => targetDescriptors.Select(targetDescriptor => CreateHordeConfig(provider, targetDescriptor.AdditionalArguments, targetDescriptor.ProjectFile?.Directory)))
				.Where(x => !x.bDisableHorde && !String.IsNullOrWhiteSpace(x.HordeServer))
				.DistinctBy(x => HashCode.Combine(x.HordeServer, x.HordeCondition, x.HordeCluster, x.HordePool, x.HordeConnectionMode, x.AgentPlatform, x.AgentArchitecture))
				.GroupBy(x => String.Join(";", x.HordeServer, x.HordeToken))];

			List<UBAAgentCoordinatorHorde> coordinators = [];
			foreach (IGrouping<string, UnrealBuildAcceleratorHordeConfig> configGroup in configGroups)
			{
				coordinators.Add(new UBAAgentCoordinatorHorde(logger, ubaConfig, configGroup));
			}

			remoteConnectionMode = ConnectionMode.Direct.ToString();
			if (configGroups.Count > 0)
			{
				remoteConnectionMode = (Enum.TryParse(configGroups[0].First().HordeConnectionMode, true, out ConnectionMode cm) ? cm : ConnectionMode.Direct).ToString();
			}
			return coordinators;
		}

		public UBAAgentCoordinatorHorde(ILogger logger, UnrealBuildAcceleratorConfig ubaConfig, IEnumerable<UnrealBuildAcceleratorHordeConfig> hordeConfigs)
		{
			_logger = logger;
			_title = "Horde";
			_ubaConfig = ubaConfig;
			_hordeConfigs = hordeConfigs.ToArray();
			_timers = new Timer?[_hordeConfigs.Length];
			_demandTimers = new Timer?[_hordeConfigs.Length];
		}

		public DirectoryReference? GetUBARootDir()
		{
			DirectoryReference? hordeSharedDir = DirectoryReference.FromString(HordeEnvVars.SharedDirPath);
			if (hordeSharedDir != null)
			{
				return DirectoryReference.Combine(hordeSharedDir, "UbaHost");
			}
			return null;
		}

		public async Task InitAsync(UBAExecutor executor, StatusUpdateAction updateStatus, CancellationToken cancellationToken)
		{
			_updateStatus = updateStatus;
			_cancellationToken = cancellationToken;

			try
			{
				if (_ubaConfig.bDisableRemote)
				{
					return;
				}

				// All configs have the same server/token
				UnrealBuildAcceleratorHordeConfig firstConfig = _hordeConfigs.First()!;
				Uri? serverUrl = (firstConfig.HordeServer == null) ? null : new Uri(firstConfig.HordeServer);
				string? accessToken = firstConfig.HordeToken;

				ServiceCollection services = new();
				services.AddLogging(builder =>
				{
					builder.AddEpicDefault();
					if (firstConfig.VerboseAuthLogging)
					{
						builder.AddFilter("EpicGames.OIDC", LogLevel.Debug);
						builder.AddFilter("EpicGames.Horde.Auth", LogLevel.Debug);
					}
				});
				services.AddHorde(options =>
				{
					options.ServerUrl = serverUrl;
					options.AccessToken = accessToken;
				});
				_serviceProvider = services.BuildServiceProvider();

				IHordeClient hordeClient;
				using (UbtTracer.StartActiveSpan("HordeGetService"))
				{
					hordeClient = _serviceProvider.GetRequiredService<IHordeClient>();
				}

				IComputeClient computeClient = hordeClient.Compute;
				using (HordeHttpClient httpClient = hordeClient.CreateHttpClient())
				using (UbtTracer.StartActiveSpan("HordeConnect"))
				{
					GetServerInfoResponse serverInfo = await httpClient.GetServerInfoAsync(cancellationToken);
					_logger.LogInformation("Horde server: {ServerVersion}, agent: {AgentVersion}", serverInfo.ServerVersion, serverInfo.AgentVersion);
				}

				List<Task<(UBAHordeSession?, string)>> sessionTasks = [];
				// One client for every session's demand reports, disposed once the sessions are
				_demandHttpClient = hordeClient.CreateHttpClient();
				HttpClient demandHttpClient = _demandHttpClient.HttpClient;

				for (uint i = 0; i != _hordeConfigs.Length; ++i)
				{
					UnrealBuildAcceleratorHordeConfig hordeConfig = _hordeConfigs[i];
					string? link = null;
					if (hordeConfig.HordeServer != null)
					{
						link = $"{hordeConfig.HordeServer!.TrimEnd('/')}/agents";
						if (!String.IsNullOrEmpty(hordeConfig.HordePool))
						{
							link += $"?agent={hordeConfig.HordePool}";
						}
					}
					_updateStatus(i, 1, _title, EpicGames.UBA.LogEntryType.Info, link);
					_updateStatus!(i, 6, "Connecting", EpicGames.UBA.LogEntryType.Info, null);

					sessionTasks.Add(UBAHordeSession.TryCreateHordeSessionAsync(_ubaConfig, hordeConfig, computeClient, executor.Crypto, _ubaConfig.bStrict, _logger,
						sessionId => new ServerComputeClient(demandHttpClient, sessionId, _logger), cancellationToken));
				}
				_hordeSessionTasks = sessionTasks.ToArray();

				for (uint i = 0; i != _hordeSessionTasks.Length; ++i)
				{
					(UBAHordeSession? session, string status) = await _hordeSessionTasks[i];
					_updateStatus!(i, 6, status, EpicGames.UBA.LogEntryType.Info, null);
					executor.AgentCoordinatorInitialized(_hordeSessionTasks[i].IsCompletedSuccessfully && session is not null);
				}
			}
			finally
			{
				_initDoneEvent.Set();
			}
			lock (_startLock)
			{
				_initDone = true;
				if (_scheduler != null)
				{
					StartTimer();
				}
			}
		}

		public UnrealBuildAcceleratorCacheConfig? RequestCacheServer(CancellationToken cancellationToken)
		{
			for (uint i = 0; i != _hordeConfigs.Length; ++i)
			{
				UnrealBuildAcceleratorHordeConfig hordeConfig = _hordeConfigs[i];
				if (!hordeConfig.bCacheEnabled)
				{
					continue;
				}

				try
				{
					_initDoneEvent.Wait(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					return null;
				}
				if (i >= _hordeSessionTasks.Length)
				{
					return null;
				}

				(UBAHordeSession? hordeSession, string reason) = _hordeSessionTasks[i].Result;
				_updateStatus!(0, 6, reason, EpicGames.UBA.LogEntryType.Info, null);
				if (hordeSession == null)
				{
					continue;
				}

				return hordeSession.RequestCacheServer(hordeConfig.CacheDesiredConnectionCount, cancellationToken);
			}
			return null;
		}

		public void Start(IUbaAgentCoordinatorScheduler scheduler, Func<LinkedAction, bool> canRunRemotely)
		{
			lock (_startLock)
			{
				_scheduler = scheduler;
				if (_initDone)
				{
					StartTimer();
				}
			}
		}
		private void StartTimer()
		{
			for (uint i2 = 0; i2 != _hordeConfigs.Length; ++i2)
			{
				uint i = i2;
				UnrealBuildAcceleratorHordeConfig hordeConfig = _hordeConfigs[i];

				if (!hordeConfig.bAgentsEnabled)
				{
					continue;
				}

				int timerPeriod = 5000;
				bool shownNoAgentsFoundMessage = false;

				(UBAHordeSession? hordeSession, string reason) = _hordeSessionTasks[i].Result;

				if (hordeSession == null)
				{
					if (_updateStatus != null)
					{
						_updateStatus(0, 6, reason, EpicGames.UBA.LogEntryType.Info, null);
					}
					continue;
				}

				hordeSession._scheduler = _scheduler;
				hordeSession._updateStatus = (sr, sc, st, t, sl) => _updateStatus!(sr + i, sc, st, t, sl);
				hordeSession.UpdateHordeStatus(null);

				int requestCounter = 0;
				Timer timer = new(async (_) =>
				{
					_timers[i]?.Change(Timeout.Infinite, Timeout.Infinite);

					if (_hordeSessionTasks[i] == null)
					{
						return;
					}

					(UBAHordeSession? hordeSession, string? reason) = await _hordeSessionTasks[i];

					if (hordeSession == null)
					{
						return;
					}

					// We are assuming all active logical cores are already being used.. so queueWeight is essentially work that could be executed but can't because of bandwidth
					double queueThreshold = _ubaConfig.bForceBuildAllRemote ? 0 : 5;

					if (_scheduler!.IsEmpty || _cancellationToken.IsCancellationRequested)
					{
						hordeSession.UpdateHordeStatus(" - Requests stopped");
						return;
					}
					LogLevel logLevel = _ubaConfig.bStrict ? LogLevel.Warning : LogLevel.Information;

					try
					{
						while (true)
						{
							if (_cancellationToken.IsCancellationRequested)
							{
								hordeSession.UpdateHordeStatus(" - Requests stopped");
								return;
							}

							hordeSession.RemoveCompleteWorkersAsync();

							double queueWeight = GetUnservedWeight(hordeSession, out int activeCores, out int queuedCores, out int activeAgents, out int queuedAgents);

							bool isSatisfied = queueWeight <= queueThreshold
								|| (activeCores + queuedCores) >= hordeConfig.HordeMaxCores
								|| (activeAgents + queuedAgents) >= hordeConfig.HordeMaxWorkers
								|| _cancellationToken.IsCancellationRequested;

							hordeSession.UpdateHordeStatus(isSatisfied ? " - Requests paused" : $" - Requesting agent{("...."[..(requestCounter++ % 4)])}");

							if (isSatisfied)
							{
								break;
							}

							if (!await hordeSession.AddWorkerAsync(_cancellationToken))
							{
								await Task.Delay(500); // Sleep a little bit to make sure previous horde status is visible
								string status = (queuedAgents + activeAgents) == 0 ? " - No agents available" : " - No additional agents available";
								hordeSession.UpdateHordeStatus(status);
								_logger.LogDebug("{HordeStatus}", status);
								break;
							}
						}
					}
					catch (NoComputeAgentsFoundException ex)
					{
						if (!shownNoAgentsFoundMessage)
						{
							_logger.Log(logLevel, KnownLogEvents.Systemic_Horde_Compute, ex, "No agents found matching requirements (cluster: {ClusterId}, requirements: {Requirements})", ex.ClusterId, ex.Requirements);
							shownNoAgentsFoundMessage = true;
						}
					}
					catch (ComputeClientException cce)
					{
						_logger.Log(logLevel, KnownLogEvents.Systemic_Horde_Compute, cce, "{ErrorMessage}", cce.Message);
					}
					catch (Exception ex)
					{
						if (!_cancellationToken.IsCancellationRequested)
						{
							hordeSession.UpdateHordeStatus(" - " + ex.Message);
							_logger.Log(logLevel, KnownLogEvents.Systemic_Horde_Compute, ex, "Unable to get worker: {Ex}", ex.Message);
						}
					}

					_timers[i]?.Change(timerPeriod, Timeout.Infinite);
				}, null, Timeout.Infinite, Timeout.Infinite);

				_timers[i] = timer;
				timer.Change(hordeConfig.HordeDelay * 1000, timerPeriod);

				// Demand reports on its own tick, so a slow lease never delays a jump in demand or a heartbeat. Overlapping ticks are skipped by the session.
				_demandTimers[i] = new Timer(async (_) =>
				{
					try
					{
						await ReportDemandAsync(hordeSession, hordeConfig, _ubaConfig.bForceBuildAllRemote ? 0 : 5);
					}
					catch (Exception ex)
					{
						_logger.LogDebug(ex, "Failed to report demand: {Message}", ex.Message);
					}
				}, null, hordeConfig.HordeDelay * 1000, DemandPeriodMs);
			}
		}

		// Demand is the work this session's own kind of helper could pick up, not the whole backlog
		static double SelectWeightForSession(UBAHordeSession hordeSession, double totalWeight, double crossArchitecture, double crossPlatform, double crossArchAndPlatform)
		{
			bool isCrossPlatform = hordeSession.WorkerPlatform != UBAExecutor.GetHostPlatform();
			// Mac helpers of either architecture run the host's universal binaries
			bool isCrossArchitecture = hordeSession.WorkerArchitecture != RuntimeInformation.ProcessArchitecture && !(hordeSession.WorkerPlatform == OSPlatform.OSX && !isCrossPlatform);

			if (isCrossPlatform && isCrossArchitecture)
			{
				return crossArchAndPlatform;
			}
			else if (isCrossPlatform)
			{
				return crossPlatform;
			}
			else if (isCrossArchitecture)
			{
				return crossArchitecture;
			}
			return totalWeight;
		}

		// Remote-runnable work this session's kind of helper could pick up that its leased-but-unconnected helpers won't absorb
		double GetUnservedWeight(UBAHordeSession hordeSession, out int activeCores, out int queuedCores, out int activeAgents, out int queuedAgents)
		{
			_scheduler!.GetProcessWeightThatCanRunRemotelyNow(out double totalWeight, out double crossArchitecture, out double crossPlatform, out double crossArchAndPlatform);
			double queueWeight = SelectWeightForSession(hordeSession, totalWeight, crossArchitecture, crossPlatform, crossArchAndPlatform);

			hordeSession.GetCoreCount(out activeCores, out queuedCores, out activeAgents, out queuedAgents);
			return queueWeight - queuedCores;
		}

		// All remote-capable work this session's kind of helper could still pick up, including work blocked on dependencies. Null if UBA cannot report it.
		int? GetRemainingCores(UBAHordeSession hordeSession, UnrealBuildAcceleratorHordeConfig hordeConfig)
		{
			if (!_scheduler!.TryGetProcessWeightRemainingRemotely(out double totalWeight, out double crossArchitecture, out double crossPlatform, out double crossArchAndPlatform))
			{
				return null;
			}
			double remaining = SelectWeightForSession(hordeSession, totalWeight, crossArchitecture, crossPlatform, crossArchAndPlatform);
			return Math.Clamp((int)Math.Ceiling(remaining), 0, Math.Max(0, hordeConfig.HordeMaxCores));
		}

		internal async Task ReportDemandAsync(UBAHordeSession hordeSession, UnrealBuildAcceleratorHordeConfig hordeConfig, double queueThreshold)
		{
			if (_cancellationToken.IsCancellationRequested)
			{
				return; // The session sends zero demand when it is disposed
			}
			double unservedWeight = GetUnservedWeight(hordeSession, out int activeCores, out int queuedCores, out int activeAgents, out int queuedAgents);
			bool atWorkerLimit = (activeAgents + queuedAgents) >= hordeConfig.HordeMaxWorkers; // The lease loop stops here too
			int coresNeeded = UBAHordeSession.GetCoresNeeded(activeCores, queuedCores, unservedWeight, queueThreshold, hordeConfig.HordeMaxCores, atWorkerLimit);
			await hordeSession.UpdateDemandAsync(coresNeeded, activeCores, queuedCores, GetRemainingCores(hordeSession, hordeConfig), cancellationToken: _cancellationToken);
		}

		public void Stop()
		{
			// Check for whether we can be cancelled, as if remote execution is disabled, then we'll have a default CancellationToken.
			if (!_cancellationToken.IsCancellationRequested && _cancellationToken.CanBeCanceled)
			{
				_logger.LogWarning("Cancellation should have been set");
			}
		}

		// The abort path waits on a first call for a short while, then makes another: both wait on the one close, so neither disposes what the other still uses
		public Task CloseAsync()
		{
			lock (_closeLock)
			{
				return _closeTask ??= CloseOnceAsync();
			}
		}

		async Task CloseOnceAsync()
		{
			// No more reports once the sessions start sending their final ones
			for (uint i = 0; i != _demandTimers.Length; ++i)
			{
				await (_demandTimers[i]?.DisposeAsync() ?? ValueTask.CompletedTask);
				_demandTimers[i] = null;
			}

			// Check for whether we can be cancelled, as if remote execution is disabled, then we'll have a default CancellationToken.
			if (!_cancellationToken.IsCancellationRequested && _cancellationToken.CanBeCanceled)
			{
				_logger.LogWarning("Cancellation should have been set");
			}

			List<Task> closing = [];
			for (uint i = 0; i != _hordeSessionTasks.Length; ++i)
			{
				if (_hordeSessionTasks[i] == null)
				{
					return;
				}

				Task<(UBAHordeSession?, string)> sessionTask = _hordeSessionTasks[i];
				_hordeSessionTasks[i] = Task.FromResult(((UBAHordeSession?)null, ""));
				closing.Add(DisposeSessionAsync(sessionTask));
			}
			// Together, so each session's final demand report does not wait on the others'
			await Task.WhenAll(closing);

			_demandHttpClient?.Dispose();
			_demandHttpClient = null;

			if (_serviceProvider != null)
			{
				await _serviceProvider.DisposeAsync();
			}
		}

		public void Done()
		{
			if (_updateStatus != null)
			{
				for (uint i = 0; i != _hordeSessionTasks?.Length; ++i)
				{
					_updateStatus(i, 6, "Done", EpicGames.UBA.LogEntryType.Info, null);
				}
			}
		}

		public void Dispose()
		{
			Stop();
			CloseAsync().Wait();
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		static async Task DisposeSessionAsync(Task<(UBAHordeSession?, string)> sessionTask)
		{
			(UBAHordeSession? hordeSession, _) = await sessionTask;
			if (hordeSession != null)
			{
				await hordeSession.DisposeAsync();
			}
		}

		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
				_initDoneEvent.Dispose();

				for (uint i = 0; i != _timers.Length; ++i)
				{
					_timers[i]?.Dispose();
					_timers[i] = null;
					_demandTimers[i]?.Dispose();
					_demandTimers[i] = null;
				}
			}
		}
		
		readonly ILogger _logger;
		readonly string _title;
		readonly UnrealBuildAcceleratorConfig _ubaConfig;
		readonly UnrealBuildAcceleratorHordeConfig[] _hordeConfigs;
		internal Task<(UBAHordeSession?, string)>[] _hordeSessionTasks = [];
		readonly Lock _closeLock = new();
		Task? _closeTask;
		readonly Timer?[] _timers = [];
		readonly Timer?[] _demandTimers = [];
		HordeHttpClient? _demandHttpClient;
		const int DemandPeriodMs = 1000;
		readonly ManualResetEventSlim _initDoneEvent = new();

		bool _initDone;
		readonly Lock _startLock = new();
		internal IUbaAgentCoordinatorScheduler? _scheduler;

		ServiceProvider? _serviceProvider;
		internal CancellationToken _cancellationToken;
		StatusUpdateAction? _updateStatus;
	}
}
