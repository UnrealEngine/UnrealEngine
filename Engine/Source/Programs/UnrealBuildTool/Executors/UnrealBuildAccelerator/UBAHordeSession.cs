// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Common;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Compute.Clients;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Bundles;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using OpenTelemetry.Trace;

namespace UnrealBuildTool
{
	// statusRow, statusColumn, statusText, statusType, statusLink
	using StatusUpdateAction = Action<uint, uint, string, EpicGames.UBA.LogEntryType, string?>;

	internal class UBAHordeSession : IAsyncDisposable
	{
		/// <summary>
		/// ID for this Horde session
		/// </summary>
		readonly Guid _id = Guid.NewGuid();
		readonly IComputeClient _client;

		// Horde keys demand by session id, so each session reports through a client of its own rather than the process-wide one
		readonly IComputeClient _demandClient;

		// Demand contract shared with UbaCoordinatorHorde: cores needed now, held by connected helpers, leased but not yet connected, and all remote-capable work left
		internal const string ResourceLogicalCores = "LogicalCores";
		internal const string ResourceLogicalCoresActive = "LogicalCoresActive";
		internal const string ResourceLogicalCoresQueued = "LogicalCoresQueued";
		internal const string ResourceLogicalCoresRemaining = "LogicalCoresRemaining";
		static readonly TimeSpan s_demandHeartbeat = TimeSpan.FromSeconds(30);
		ClusterId? _clusterId;

		readonly bool _strict;
		readonly ConnectionMode? _connectionMode;
		readonly Encryption? _encryption;
		readonly CancellationTokenSource _cancellationTokenSource = new();
		readonly ILogger _logger;

		readonly UnrealBuildAcceleratorConfig _config;
		readonly UnrealBuildAcceleratorHordeConfig _hordeConfig;
		internal StatusUpdateAction? _updateStatus;
		internal IUbaAgentCoordinatorScheduler? _scheduler;

		readonly BundleStorageNamespace _storage = BundleStorageNamespace.CreateInMemory(NullLogger.Instance);
		BlobLocator _ubaAgentLocator;

		readonly string _crypto;

		OSPlatform _targetWorkerPlatform;
		Architecture _targetWorkerArchitecture;

		public class Worker
		{
			public string? Name { get; init; }
			public Stopwatch? StartTime { get; init; }
			public string? Ip { get; init; }
			public ConnectionMetadataPort? Port { get; init; }
			public ConnectionMetadataPort? ProxyPort { get; init; }

			public int NumLogicalCores { get; set; }
			public bool Active { get; set; }
			public Task? BackgroundTask { get; set; }
		}

		readonly List<Worker> _workers = new();

		public UBAHordeSession(UnrealBuildAcceleratorConfig config, UnrealBuildAcceleratorHordeConfig hordeConfig, IComputeClient client, string crypto, bool strict, ConnectionMode? connectionMode, Encryption? encryption, ILogger logger, Func<string, IComputeClient>? createDemandClient = null)
		{
			_config = config;
			_hordeConfig = hordeConfig;
			_client = client;
			_demandClient = createDemandClient?.Invoke(_id.ToString()) ?? client;
			_strict = strict;
			_connectionMode = connectionMode;
			_encryption = encryption;
			_logger = logger;
			_crypto = crypto;

			if (connectionMode == ConnectionMode.Relay && String.IsNullOrEmpty(_crypto))
			{
				_crypto = UBAExecutor.CreateCrypto();
				_encryption = Encryption.Ssl;
			}
		}

		public OSPlatform WorkerPlatform => _targetWorkerPlatform;

		public Architecture WorkerArchitecture => _targetWorkerArchitecture;

		public async ValueTask DisposeAsync()
		{
			if (_workers.Count > 0) // Should handle double-dispose, prevent cancelling twice
			{
				await _cancellationTokenSource.CancelAsync();

				for (int idx = _workers.Count - 1; idx >= 0; idx--)
				{
					await _workers[idx].BackgroundTask!;
					lock (_workers)
					{
						_workers.RemoveAt(idx);
					}
				}
			}

			// Set demand to zero (will also expire on the server if not updated)
			await UpdateDemandAsync(0, 0, 0, 0, final: true);
			if (!ReferenceEquals(_demandClient, _client))
			{
				(_demandClient as IDisposable)?.Dispose();
			}
			// A report still running past the final zero releases the lock itself later, so it is disposed only when free
			if (_demandLock.Wait(0))
			{
				_demandLock.Dispose();
			}

			_cancellationTokenSource.Dispose();
		}

		public async Task InitAsync(bool useSentry, CancellationToken cancellationToken)
		{
			Condition? condition = String.IsNullOrWhiteSpace(_hordeConfig.HordeCondition) ? null : Condition.Parse(_hordeConfig.HordeCondition);

			(_targetWorkerPlatform, _targetWorkerArchitecture) = InferTargetWorkerFromCondition(condition);

			WarnIfConditionExcludesWorker(condition);

			DirectoryReference ubaDir = UBAExecutor.GetUbaBinariesDir(_targetWorkerPlatform, _targetWorkerArchitecture);

			List<string> agentFiles = [];

			if (_targetWorkerPlatform == OSPlatform.Windows)
			{
				agentFiles.Add("UbaAgent.exe");
				//agentFiles.Add("UbaAgent.pdb");
				// Non-x64 builds depend on a private side-by-side assembly, without which native Windows fails to start them (14001)
				DirectoryReference assemblyDir = DirectoryReference.Combine(ubaDir, ubaDir.GetDirectoryName());
				if (DirectoryReference.Exists(assemblyDir))
				{
					agentFiles.AddRange(DirectoryReference.EnumerateFiles(assemblyDir).Select(x => x.MakeRelativeTo(ubaDir)));
				}
				if (FileReference.Exists(FileReference.Combine(ubaDir, "UbaWine.dll.so")))
				{
					agentFiles.Add("UbaWine.dll.so"); // Not needed but used by linux/wine helpers for more detailed logging or optimizations
				}
				if (useSentry && FileReference.Exists(FileReference.Combine(ubaDir, "crashpad_handler.exe")) && FileReference.Exists(FileReference.Combine(ubaDir, "sentry.dll")))
				{
					agentFiles.Add("crashpad_handler.exe");
					agentFiles.Add("sentry.dll");
				}
			}
			else if (_targetWorkerPlatform == OSPlatform.Linux)
			{
				agentFiles.Add("UbaAgent");
				bool bIsDebug = false;
				if (bIsDebug)
				{
					agentFiles.Add("UbaAgent.debug");
					agentFiles.Add("UbaAgent.sym");
					agentFiles.Add("libclang_rt.tsan.so"); // Needs to be copied from autosdk
					agentFiles.Add("llvm-symbolizer"); // Needs to be copied from autosdk
				}
			}
			else if (_targetWorkerPlatform == OSPlatform.OSX)
			{
				agentFiles.Add("UbaAgent");
			}
			else
			{
				throw new PlatformNotSupportedException();
			}

			_ubaAgentLocator = await CreateToolAsync(ubaDir, agentFiles.Select(x => FileReference.Combine(ubaDir, x)), cancellationToken);
			_logger.LogInformation("Created tool bundle with locator {UbaAgentLocator}", _ubaAgentLocator.ToString());
		}

		public UnrealBuildAcceleratorCacheConfig? RequestCacheServer(int desiredConnectionCount, CancellationToken cancellationToken)
		{
			ClusterId clusterId = new(UnrealBuildAcceleratorHordeConfig.ClusterDefault);
			using TelemetrySpan timelineEvent = UbtTracer.StartActiveSpan("HordeGetCache");
			UbaConfig ubaConfig;
			try
			{
				ubaConfig = _client.AllocateUbaCacheServerAsync(clusterId, cancellationToken).GetAwaiter().GetResult();
			}
			catch (OperationCanceledException)
			{
				// Might get cancelled if the actions finish faster than the call to allocate a cache server. This is fine.
				return null;
			}
			timelineEvent.End();
			if (String.IsNullOrEmpty(ubaConfig.CacheEndpoint))
			{
				return null;
			}
			bool writeAccess = ubaConfig.WriteAccess;
			return new UnrealBuildAcceleratorCacheConfig() { CacheServer = ubaConfig.CacheEndpoint, bRequireVfs = true, WriteCache = writeAccess.ToString(), Crypto = ubaConfig.CacheSessionKey, DesiredConnectionCount = desiredConnectionCount };
		}

		async Task<BlobLocator> CreateToolAsync(DirectoryReference baseDir, IEnumerable<FileReference> files, CancellationToken cancellationToken)
		{
			using TelemetrySpan __ = UbtTracer.StartActiveSpan("HordeCreateTool");

			// TODO: should drive this off API version reported by server
			BlobSerializerOptions serializerOptions = BlobSerializerOptions.Create(HordeApiVersion.Initial);

			await using IBlobWriter writer = _storage.CreateBlobWriter(serializerOptions: serializerOptions, cancellationToken: cancellationToken);
			DirectoryNode sandbox = new();
			await sandbox.AddFilesAsync(baseDir, files, writer, cancellationToken: cancellationToken);

			// If host is windows and we want to use non-windows helper, then UbaAgent does not have executable flag so we have to add it
			if (_targetWorkerPlatform != OSPlatform.Windows && UBAExecutor.GetHostPlatform() == OSPlatform.Windows)
			{
				sandbox.GetFileEntry("UbaAgent").Flags |= FileEntryFlags.Executable;
			}

			IHashedBlobRef <DirectoryNode> handle = await writer.WriteBlobAsync(sandbox, cancellationToken);
			await writer.FlushAsync(cancellationToken);
			return handle.GetLocator();
		}

		public async void RemoveCompleteWorkersAsync()
		{
			for (int idx = 0; idx < _workers.Count; idx++)
			{
				Worker worker = _workers[idx];
				if (worker.BackgroundTask!.IsCompleted)
				{
					await worker.BackgroundTask;
					lock (_workers)
					{
						_workers.RemoveAt(idx--);
					}
				}
			}
		}

		public void GetCoreCount(out int active, out int queued, out int activeAgents, out int queuedAgents)
		{
			active = 0;
			queued = 0;
			activeAgents = 0;
			queuedAgents = 0;
			lock (_workers)
			{
				foreach (Worker worker in _workers)
				{
					if (worker.NumLogicalCores == 0)
					{
						continue;
					}
					if (worker.Active)
					{
						++activeAgents;
						active += worker.NumLogicalCores;
					}
					else
					{
						++queuedAgents;
						queued += worker.NumLogicalCores;
					}
				}
			}
		}

		int _workerId = 0;

		static readonly HashSet<StringView> s_logProperties = new()
			{
				"ComputeIp",
				"CPU",
				"RAM",
				"DiskFreeSpace",
				"PhysicalCores",
				"LogicalCores",
				"EC2",
				"LeaseId",
				"aws-instance-type",
			};

		// Values Horde agents report for OSFamily and OsArch, which differ from UBT's platform names. AgentPlatform and AgentArchitecture use them too.
		const string OsFamilyWindows = "Windows";
		const string OsFamilyLinux = "Linux";
		const string OsFamilyMacOS = "MacOS";
		const string OsArchX64 = "x64";
		const string OsArchArm64 = "arm64";

		private static string GetOsFamilyName(OSPlatform platform) => platform == OSPlatform.Windows ? OsFamilyWindows : platform == OSPlatform.OSX ? OsFamilyMacOS : OsFamilyLinux;

		private static string GetArchitectureName(Architecture architecture) => architecture == Architecture.Arm64 ? OsArchArm64 : OsArchX64;

		private bool ConditionNames(string propertyName)
		{
			return !String.IsNullOrWhiteSpace(_hordeConfig.HordeCondition) && _hordeConfig.HordeCondition.Contains(propertyName, StringComparison.OrdinalIgnoreCase);
		}

		private string GetPlatformCondition()
		{
			if (_targetWorkerPlatform == OSPlatform.Windows)
			{
				return $"({KnownPropertyNames.OsFamily} == '{OsFamilyWindows}' || {KnownPropertyNames.WineEnabled} == 'true')";
			}
			return $"{KnownPropertyNames.OsFamily} == '{GetOsFamilyName(_targetWorkerPlatform)}'";
		}

		// InitAsync uploaded an architecture specific UbaAgent, so the lease has to match it
		private string GetArchitectureCondition()
		{
			// Mach-O binaries are universal, so either Mac architecture can run the agent and the host's tools
			if (_targetWorkerPlatform == OSPlatform.OSX)
			{
				return String.Empty;
			}

			return $"{KnownPropertyNames.OsArch} == '{GetArchitectureName(_targetWorkerArchitecture)}'";
		}

		static readonly OSPlatform[] s_knownWorkerPlatforms = [OSPlatform.Windows, OSPlatform.Linux, OSPlatform.OSX];

		private (OSPlatform Platform, Architecture Architecture) InferTargetWorkerFromCondition(Condition? condition)
		{
			OSPlatform? agentPlatform = String.IsNullOrEmpty(_hordeConfig.AgentPlatform) ? null : GetTargetWorkerPlatform(_hordeConfig.AgentPlatform);
			OSPlatform defaultPlatform = agentPlatform ?? UBAExecutor.GetHostPlatform();
			if (condition == null || (agentPlatform != null && !String.IsNullOrEmpty(_hordeConfig.AgentArchitecture)))
			{
				return (defaultPlatform, GetTargetWorkerArchitecture(_hordeConfig.AgentArchitecture, defaultPlatform));
			}

			IEnumerable<OSPlatform> candidatePlatforms = agentPlatform != null ? [agentPlatform.Value] : s_knownWorkerPlatforms.Prepend(defaultPlatform).Distinct();
			foreach (OSPlatform platform in candidatePlatforms)
			{
				foreach (Architecture architecture in GetCandidateArchitectures(platform))
				{
					if (condition.Evaluate(name => ProbeAgentProperty(name, platform, architecture)))
					{
						return (platform, architecture);
					}
				}
			}

			// A property the probe cannot answer (Pool, WineEnabled, ...) makes every evaluation false
			OSPlatform namedPlatform = agentPlatform ?? GetTargetWorkerPlatform(_hordeConfig.HordeCondition);
			string? namedArchitecture = String.IsNullOrEmpty(_hordeConfig.AgentArchitecture) ? _hordeConfig.HordeCondition : _hordeConfig.AgentArchitecture;
			Architecture assumedArchitecture = GetTargetWorkerArchitecture(namedArchitecture, namedPlatform);
			string unsetSettings = agentPlatform == null ? "AgentPlatform and AgentArchitecture" : "AgentArchitecture";
			_logger.LogWarning("Horde condition '{Condition}' cannot be evaluated from OSFamily and OsArch alone, so {Platform} {Architecture} agents are assumed. Set {Settings} to choose explicitly.", _hordeConfig.HordeCondition, UBAExecutor.GetPlatformName(namedPlatform), GetArchitectureName(assumedArchitecture), unsetSettings);
			return (namedPlatform, assumedArchitecture);
		}

		private IEnumerable<Architecture> GetCandidateArchitectures(OSPlatform platform)
		{
			Architecture defaultArchitecture = GetTargetWorkerArchitecture(_hordeConfig.AgentArchitecture, platform);
			yield return defaultArchitecture;
			if (String.IsNullOrEmpty(_hordeConfig.AgentArchitecture))
			{
				yield return defaultArchitecture == Architecture.Arm64 ? Architecture.X64 : Architecture.Arm64;
			}
		}

		private void WarnIfConditionExcludesWorker(Condition? condition)
		{
			if (condition == null)
			{
				return;
			}

			foreach (OSPlatform platform in s_knownWorkerPlatforms)
			{
				if (platform != _targetWorkerPlatform && ConditionPrefers(condition, platform, _targetWorkerArchitecture))
				{
					_logger.LogWarning("Horde condition '{Condition}' asks for {ConditionPlatform} agents, but {WorkerPlatform} UbaAgent binaries will be uploaded. Set AgentPlatform to match the condition.", _hordeConfig.HordeCondition, UBAExecutor.GetPlatformName(platform), UBAExecutor.GetPlatformName(_targetWorkerPlatform));
					return;
				}
			}

			// The Mac UbaAgent is universal
			if (_targetWorkerPlatform == OSPlatform.OSX)
			{
				return;
			}

			Architecture otherArchitecture = _targetWorkerArchitecture == Architecture.Arm64 ? Architecture.X64 : Architecture.Arm64;
			if (ConditionPrefers(condition, _targetWorkerPlatform, otherArchitecture))
			{
				_logger.LogWarning("Horde condition '{Condition}' asks for {ConditionArchitecture} agents, but {WorkerArchitecture} UbaAgent binaries will be uploaded. Set AgentArchitecture to match the condition.", _hordeConfig.HordeCondition, GetArchitectureName(otherArchitecture), GetArchitectureName(_targetWorkerArchitecture));
			}
		}

		private bool ConditionPrefers(Condition condition, OSPlatform platform, Architecture architecture)
		{
			return !condition.Evaluate(name => ProbeAgentProperty(name, _targetWorkerPlatform, _targetWorkerArchitecture))
				&& condition.Evaluate(name => ProbeAgentProperty(name, platform, architecture));
		}

		private static IEnumerable<string> ProbeAgentProperty(string propertyName, OSPlatform platform, Architecture architecture)
		{
			if (propertyName.Equals(KnownPropertyNames.OsFamily, StringComparison.OrdinalIgnoreCase))
			{
				return [GetOsFamilyName(platform)];
			}
			if (propertyName.Equals(KnownPropertyNames.OsArch, StringComparison.OrdinalIgnoreCase))
			{
				return [GetArchitectureName(architecture)];
			}
			return [];
		}

		private Requirements GetRequirements()
		{
			Requirements requirements = new() { Exclusive = true };

			List<string> conditions = [];

			if (String.IsNullOrWhiteSpace(_hordeConfig.HordeCluster) && !String.IsNullOrWhiteSpace(_hordeConfig.HordePool))
			{
				requirements.Pool = _hordeConfig.HordePool;
			}

			if (!String.IsNullOrWhiteSpace(_hordeConfig.HordeCondition))
			{
				conditions.Add(_hordeConfig.HordeCondition);
			}

			// Anding onto a condition that already names the operating system can only contradict it
			if (!ConditionNames(KnownPropertyNames.OsFamily))
			{
				conditions.Add(GetPlatformCondition());
			}
			conditions.Add(GetArchitectureCondition());

			conditions.RemoveAll(String.IsNullOrWhiteSpace);
			if (conditions.Count == 1)
			{
				requirements.Condition = Condition.Parse(conditions[0]!);
			}
			else if (conditions.Count > 1)
			{
				requirements.Condition = Condition.Parse(String.Join(" && ", conditions.Select(x => $"({x})")));
			}

			return requirements;
		}

		public async Task<bool> AddWorkerAsync(CancellationToken cancellationToken)
		{
			if (_client == null)
			{
				throw new InvalidOperationException($"Session not initialized. Call {nameof(InitAsync)} first");
			}

			int workerId = _workerId;

			string agentNamePrefix = _targetWorkerPlatform != UBAExecutor.GetHostPlatform() ? UBAExecutor.GetPlatformName(_targetWorkerPlatform) : "";
			PrefixLogger workerLogger = new($"[{agentNamePrefix}Worker{workerId}]", _logger);

			const string UbaPortName = "UbaPort";
			const string UbaProxyPortName = "UbaProxyPort";
			const int UbaPort = 7001;
			const int UbaProxyPort = 7002;

			// Request ID that is unique per attempt to acquire the same compute lease/worker
			// Primarily for tracking worker demand on Horde server as UBAExecutor will repeatedly try adding a new worker
			string requestId = $"{_id}-worker-{workerId}";
			IComputeLease? lease = null;
			try
			{
				Stopwatch stopwatch = Stopwatch.StartNew();
				ConnectionMetadataRequest cmr = new()
				{
					ModePreference = _connectionMode,
					Encryption = _encryption,
					Ports = { { UbaPortName, UbaPort } },
					InactivityTimeoutMs = 90000
				};

				Requirements requirements = GetRequirements();

				await ResolveClusterIdAsync(requirements, requestId, cmr, workerLogger, cancellationToken);
				lease = await _client.TryAssignWorkerAsync(_clusterId, requirements, requestId, cmr, false, workerLogger, cancellationToken);
				if (lease == null)
				{
					_logger.LogDebug("Unable to assign a remote worker");
					return false;
				}

				++_workerId;

				workerLogger.LogDebug("Agent properties:");

				string agentName = String.Empty;
				int numLogicalCores = 24; // Assume 24 if something goes wrong here and property is not found
				string computeIp = String.Empty;
				string leaseId = String.Empty;
				string instanceType = String.Empty;
				foreach (string property in lease.Properties)
				{
					int equalsIdx = property.IndexOf('=', StringComparison.OrdinalIgnoreCase);
					StringView propertyName = new(property, 0, equalsIdx);
					if (s_logProperties.Contains(propertyName))
					{
						_logger.LogDebug("  {Property}", property);

						if (propertyName == ResourceLogicalCores && Int32.TryParse(property.AsSpan(equalsIdx + 1), out int value))
						{
							numLogicalCores = value;
						}
						else if (propertyName == "ComputeIp")
						{
							computeIp = property[(equalsIdx + 1)..];
						}
						else if (propertyName == "EC2")
						{
							agentName = $"{agentNamePrefix}Worker{workerId}";
						}
						else if (propertyName == "LeaseId")
						{
							leaseId = property[(equalsIdx + 1)..];
						}
						else if (propertyName == "aws-instance-type")
						{
							instanceType = property[(equalsIdx + 1)..];
						}
					}
				}

				string desc = instanceType;
				if (!String.IsNullOrEmpty(leaseId))
				{
					string link = $" {_hordeConfig.HordeServer!.TrimEnd('/')}/lease/{leaseId}";
					desc += link;
				}
				// When using relay connection mode, the IP will be relay server's IP
				string ip = String.IsNullOrEmpty(lease.Ip) ? computeIp : lease.Ip;

				if (!lease.Ports.TryGetValue(UbaPortName, out ConnectionMetadataPort? ubaPort))
				{
					ubaPort = new ConnectionMetadataPort(UbaPort, UbaPort);
				}

				if (!lease.Ports.TryGetValue(UbaProxyPortName, out ConnectionMetadataPort? ubaProxyPort))
				{
					ubaProxyPort = new ConnectionMetadataPort(UbaProxyPort, UbaProxyPort);
				}

				Worker worker = new()
				{
					Name = agentName,
					StartTime = stopwatch,
					NumLogicalCores = numLogicalCores,
					Ip = ip,
					Port = ubaPort,
					ProxyPort = ubaProxyPort,
				};
				worker.BackgroundTask = RunWorkerAsync(worker, lease, workerLogger, agentName, desc, _cancellationTokenSource.Token);
				lock (_workers)
				{
					_workers.Add(worker);
				}
				UpdateHordeStatus(null);
				lease = null; // Will be disposed by RunWorkerAsync

				return true;
			}
			finally
			{
				if (lease != null)
				{
					await lease.DisposeAsync();
				}
			}
		}

		// One report at a time, so the final zero can wait out a report still in flight instead of being overtaken by it
		readonly SemaphoreSlim _demandLock = new(1, 1);
		internal TimeSpan FinalDemandWait { get; set; } = TimeSpan.FromSeconds(10);
		internal TimeSpan FinalDemandCancelWait { get; set; } = TimeSpan.FromSeconds(5); // For a cancelled report to unwind
		internal TimeSpan FinalDemandSendTimeout { get; set; } = TimeSpan.FromSeconds(5); // Horde expires a zero that never lands, so closing need not wait longer
		CancellationTokenSource? _demandInFlight; // Cancels a stalled report so the final zero need not wait it out
		bool _demandClosed;
		bool _demandFailing;
		int _sentCoresNeeded;
		bool _sentAnyDemand;
		bool _sentDemandIsZero;
		// Whether Horde may hold non-zero demand for this session: set when a non-zero report is attempted, since a failed one may still have
		// landed, and cleared only when an all-zero report is accepted. The final zero is sent whenever it is set.
		bool _demandMayBeHeld;
		// The last report failed or was cancelled, so whether Horde stored it is unknown; cleared when one is accepted
		bool _lastDemandUncertain;
		// A non-zero report was given up on since the last accepted zero, so a server that does not order reports may still write it
		bool _lateDemandWritePossible;
		long _demandSentTimestamp;
		internal TimeProvider Time { get; set; } = TimeProvider.System;

		/// <summary>
		/// Cores this session needs: held plus leased helpers, plus ready remote work that is past the request threshold, capped at MaxCores.
		/// At the worker limit no more helpers are leased, so ready work beyond what is held is not demand.
		/// </summary>
		internal static int GetCoresNeeded(int activeCores, int queuedCores, double unservedWeight, double queueThreshold, int maxCores, bool atWorkerLimit = false)
		{
			int extra = !atWorkerLimit && unservedWeight > queueThreshold ? (int)Math.Ceiling(unservedWeight) : 0;
			return Math.Clamp(activeCores + queuedCores + extra, 0, Math.Max(0, maxCores));
		}

		/// <summary>
		/// A zero report goes whenever Horde may hold non-zero demand for the session, including after a report whose outcome is unknown; once one
		/// was accepted, only again on the heartbeat. A non-zero one goes when nothing non-zero was accepted since the last accepted zero, after any report whose outcome is unknown
		/// (Horde may hold that one instead of the last accepted), on a 10% change in cores needed, or on a heartbeat.
		/// </summary>
		internal static bool ShouldSendDemand(int coresNeeded, int sentCoresNeeded, bool sentAnyDemand, bool sentDemandIsZero, bool demandMayBeHeld, bool lastDemandUncertain, TimeSpan sinceSent, bool demandIsZero)
		{
			if (demandIsZero)
			{
				return demandMayBeHeld && (!sentDemandIsZero || lastDemandUncertain || sinceSent >= s_demandHeartbeat);
			}
			if (!sentAnyDemand || sentDemandIsZero || lastDemandUncertain)
			{
				return true;
			}
			if (coresNeeded != sentCoresNeeded && (coresNeeded == 0 || sentCoresNeeded == 0 || Math.Abs(coresNeeded - sentCoresNeeded) * 10 >= sentCoresNeeded))
			{
				return true;
			}
			return sinceSent >= s_demandHeartbeat;
		}

		/// <summary>
		/// Reports this session's demand to Horde. Called every coordinator tick; only sends when <see cref="ShouldSendDemand"/> says so
		/// </summary>
		/// <param name="coresNeeded">Cores needed now</param>
		/// <param name="activeCores">Cores on connected helpers</param>
		/// <param name="queuedCores">Cores on leased helpers that have not connected yet</param>
		/// <param name="remainingCores">All remote-capable work left, including work blocked on dependencies, or null if unknown</param>
		/// <param name="final">Whether the session is ending</param>
		/// <param name="cancellationToken">Cancellation token</param>
		internal async Task UpdateDemandAsync(int coresNeeded, int activeCores, int queuedCores, int? remainingCores, bool final = false, CancellationToken cancellationToken = default)
		{
			if (_clusterId == null)
			{
				return;
			}

			bool ownsLock = true;
			if (final)
			{
				if (_demandClosed)
				{
					return; // Already sent, or given up on; the lock may be disposed
				}
				_demandClosed = true;
				if (!await _demandLock.WaitAsync(FinalDemandWait, CancellationToken.None))
				{
					// Against a server without sequence numbers the zero is never sent alongside another report, since that server keeps whichever lands last
					try
					{
						await (Volatile.Read(ref _demandInFlight)?.CancelAsync() ?? Task.CompletedTask);
					}
					catch (ObjectDisposedException)
					{
					}
					if (!await _demandLock.WaitAsync(FinalDemandCancelWait, CancellationToken.None))
					{
						if (_demandClient is not IResourceNeedsOrdering { ServerOrdersResourceNeeds: true })
						{
							_logger.LogDebug("Demand report still running {Wait} after cancelling it; not sending the final zero, which Horde expires", FinalDemandCancelWait);
							return;
						}
						// This server ignores the stalled report if it lands later, since the zero is numbered after it. The stalled report still holds the lock.
						ownsLock = false;
					}
				}
			}
			else if (_demandClosed || !await _demandLock.WaitAsync(0, cancellationToken))
			{
				return; // A report is in flight; the next tick reports again
			}

			try
			{
				bool demandIsZero = coresNeeded == 0 && activeCores == 0 && queuedCores == 0 && (remainingCores ?? 0) == 0;
				// Checked under the lock: a report that started before the session closed must not land after the final zero
				if (final ? !_demandMayBeHeld : (_demandClosed || !ShouldSendDemand(coresNeeded, _sentCoresNeeded, _sentAnyDemand, _sentDemandIsZero, _demandMayBeHeld, _lastDemandUncertain, Time.GetElapsedTime(_demandSentTimestamp), demandIsZero)))
				{
					return;
				}

				using CancellationTokenSource inFlight = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				Volatile.Write(ref _demandInFlight, inFlight);
				try
				{
					using CancellationTokenSource? finalTimeout = final ? new CancellationTokenSource(FinalDemandSendTimeout, Time) : null;
					await SendDemandAsync(coresNeeded, activeCores, queuedCores, remainingCores, demandIsZero, finalTimeout?.Token ?? inFlight.Token);
				}
				finally
				{
					Volatile.Write(ref _demandInFlight, null);
				}
			}
			finally
			{
				if (ownsLock)
				{
					_demandLock.Release();
				}
			}
		}

		async Task SendDemandAsync(int coresNeeded, int activeCores, int queuedCores, int? remainingCores, bool demandIsZero, CancellationToken cancellationToken)
		{
			_logger.LogDebug("Reporting demand: {CoresNeeded} cores needed, {ActiveCores} active, {QueuedCores} queued, {RemainingCores} remaining", coresNeeded, activeCores, queuedCores, remainingCores?.ToString() ?? "unknown");
			Dictionary<string, int> resourceNeeds = new()
			{
				{ ResourceLogicalCores, coresNeeded },
				{ ResourceLogicalCoresActive, activeCores },
				{ ResourceLogicalCoresQueued, queuedCores },
			};
			if (remainingCores != null)
			{
				resourceNeeds[ResourceLogicalCoresRemaining] = remainingCores.Value;
			}
			if (!demandIsZero)
			{
				_demandMayBeHeld = true; // Even if this call fails: the server may have stored it before the response was lost
			}
			// A server that does not order reports may still write an earlier non-zero report this client gave up on, after this zero
			bool mayBeOvertaken = demandIsZero && _lateDemandWritePossible && !(_demandClient is IResourceNeedsOrdering { ServerOrdersResourceNeeds: true });
			bool closedAtStart = _demandClosed;
			try
			{
				await _demandClient.DeclareResourceNeedsAsync(_clusterId!.Value, _hordeConfig.HordePool ?? "", resourceNeeds, cancellationToken);
				_sentCoresNeeded = coresNeeded;
				_sentAnyDemand = true;
				_sentDemandIsZero = demandIsZero;
				_demandSentTimestamp = Time.GetTimestamp();
				_demandFailing = false;
				_lastDemandUncertain = false;
				if (demandIsZero)
				{
					if (!mayBeOvertaken)
					{
						_demandMayBeHeld = false; // Otherwise the zero goes again on the heartbeat, after any late write of the earlier report
					}
					_lateDemandWritePossible = false;
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				_lastDemandUncertain = true;
				_lateDemandWritePossible |= !demandIsZero;
				_logger.LogDebug("Demand report of {CoresNeeded} cores cancelled", coresNeeded); // The build finished, or the final zero replaced it
			}
			catch (Exception e)
			{
				_lastDemandUncertain = true;
				_lateDemandWritePossible |= !demandIsZero;
				// Every later report retries; only the first failure of a run is an error, so a server that keeps failing logs it once
				// A report the session closed under may fail on its disposed client; that is part of closing, not a failure
				bool closedSince = _demandClosed && !closedAtStart;
				_logger.Log(_strict && !_demandFailing && !closedSince ? LogLevel.Error : LogLevel.Debug, KnownLogEvents.Systemic_Horde_Compute, e, "Failed reporting demand of {CoresNeeded} cores", coresNeeded);
				_demandFailing = true;
			}
		}

		private async Task ResolveClusterIdAsync(Requirements requirements, string requestId, ConnectionMetadataRequest cmr, ILogger logger, CancellationToken cancellationToken = default)
		{
			if (_client == null)
			{
				throw new InvalidOperationException($"Session not initialized. Call {nameof(InitAsync)} first");
			}

			if (_clusterId == null)
			{
				if (_hordeConfig.HordeCluster == UnrealBuildAcceleratorHordeConfig.ClusterAuto)
				{
					_clusterId = await _client.GetClusterAsync(requirements, requestId, cmr, logger, cancellationToken);
				}
				else if (!String.IsNullOrEmpty(_hordeConfig.HordeCluster))
				{
					_clusterId = new ClusterId(_hordeConfig.HordeCluster);
				}
				else
				{
					_clusterId = new ClusterId(UnrealBuildAcceleratorHordeConfig.ClusterDefault);
				}
				_logger.LogInformation("Horde cluster resolved as '{ClusterId}'", _clusterId.ToString());
			}
		}

		public static async Task<(UBAHordeSession?, string)> TryCreateHordeSessionAsync(UnrealBuildAcceleratorConfig ubaConfig, UnrealBuildAcceleratorHordeConfig hordeConfig, IComputeClient client, string crypto, bool bStrictErrors, ILogger logger, Func<string, IComputeClient>? createDemandClient = null, CancellationToken cancellationToken = default)
		{
			using TelemetrySpan hordeCreateTimlineEvent = UbtTracer.StartActiveSpan("HordeCreate");

			if (hordeConfig.bDisableHorde)
			{
				logger.LogInformation("Horde disabled via command line option.");
				return (null, "Disabled via command line");
			}

			if (String.IsNullOrEmpty(hordeConfig.HordeServer) && HordeOptions.GetServerUrlFromEnvironment() == null && HordeOptions.GetDefaultServerUrl() == null)
			{
				logger.LogInformation("Horde disabled. Url not set.");
				return (null, "No server url set");
			}

			Uri? server = (hordeConfig.HordeServer == null) ? null : new Uri(hordeConfig.HordeServer);
			string? token = hordeConfig.HordeToken;

			ConnectionMode? connectionMode = Enum.TryParse(hordeConfig.HordeConnectionMode, true, out ConnectionMode cm) ? cm : null;
			Encryption? encryption = Enum.TryParse(hordeConfig.HordeEncryption, true, out Encryption enc) ? enc : null;

			// Default to SSL encryption for relay mode if unset
			if (connectionMode == ConnectionMode.Relay && encryption == null)
			{
				encryption = Encryption.Ssl;
			}

			logger.LogInformation("Horde URL: {Server}, Pool: {Pool}, Cluster: {Cluster}, Condition: {Condition}, Connection: {Connection}, Encryption: {Encryption}, MaxCores: {MaxCores}, MaxWorkers: {MaxWorkers}, MaxIdle: {MaxIdle}s",
				server, hordeConfig.HordePool ?? "(none)", hordeConfig.HordeCluster ?? "(none)", hordeConfig.HordeCondition ?? "(none)", connectionMode?.ToString() ?? "(none)", encryption?.ToString() ?? "(none)",
				hordeConfig.HordeMaxCores, hordeConfig.HordeMaxWorkers, hordeConfig.HordeMaxIdle);
			UBAHordeSession? failed = null;
			try
			{
				UBAHordeSession session = new(ubaConfig, hordeConfig, client, crypto, bStrictErrors, connectionMode, encryption, logger, createDemandClient);
				failed = session;
				hordeCreateTimlineEvent.Dispose();
				await session.InitAsync(useSentry: !String.IsNullOrEmpty(hordeConfig.UBASentryUrl), cancellationToken);
				failed = null;
				return (session, "Ready");
			}
			catch (TaskCanceledException)
			{
				return (null, "Cancelled");
			}
			catch (ConditionException ex)
			{
				logger.Log(bStrictErrors ? LogLevel.Error : LogLevel.Warning, "Invalid Horde condition '{Condition}': {Message}", hordeConfig.HordeCondition, ex.Message);
				return (null, ex.Message);
			}
			catch (Exception ex)
			{
				logger.Log(bStrictErrors ? LogLevel.Error : LogLevel.Information, ex, "Unable to create Horde session: {Message}", ex.Message);
				return (null, ex.Message);
			}
			finally
			{
				if (failed != null)
				{
					await failed.DisposeAsync(); // Its demand client came from the factory, and nothing else disposes it
				}
			}
		}

		async Task RunWorkerAsync(Worker self, IComputeLease lease, ILogger logger, string agentName, string desc, CancellationToken cancellationToken)
		{
			logger.LogDebug("Running worker task...");
			try
			{
				await using (_ = lease)
				{
					// Create a message channel on channel id 0. The Horde Agent always listens on this channel for requests.
					const int PrimaryChannelId = 0;
					using (AgentMessageChannel channel = lease.Socket.CreateAgentMessageChannel(PrimaryChannelId, 4 * 1024 * 1024))
					{
						logger.LogDebug("Waiting for attach...");

						TimeSpan attachTimeout = TimeSpan.FromSeconds(20.0);
						try
						{
							Task attachTask = channel.WaitForAttachAsync(cancellationToken).AsTask();
							await attachTask.WaitAsync(attachTimeout, cancellationToken);
						}
						catch (TimeoutException)
						{
							logger.Log(_strict ? LogLevel.Error : LogLevel.Debug, KnownLogEvents.Systemic_Horde_Compute, "Waited {Time}s on attach message. Giving up", (int)attachTimeout.TotalSeconds);
							throw;
						}

						logger.LogDebug("Uploading files...");
						await channel.UploadFilesAsync("", _ubaAgentLocator, _storage.Backend, cancellationToken);

						string hordeHost = _config.Host;
						if (!String.IsNullOrEmpty(_hordeConfig.HordeHost))
						{
							hordeHost = _hordeConfig.HordeHost;
						}

						bool useListen = !String.IsNullOrEmpty(_hordeConfig.HordeHost);
						List<string> arguments = new();

						if (!String.IsNullOrEmpty(agentName))
						{
							arguments.Add($"-name={agentName}");
						}

						if (useListen)
						{
							arguments.Add($"-Host={hordeHost}:{_config.Port}");
						}
						else
						{
							arguments.Add($"-Listen={self.Port!.AgentPort}");
							arguments.Add("-ListenTimeout=10");
						}

						if (!String.IsNullOrEmpty(_crypto))
						{
							arguments.Add($"-crypto={_crypto}");
						}

						arguments.Add("-NoPoll");
						arguments.Add("-Quiet");
						if (!String.IsNullOrEmpty(_hordeConfig.UBASentryUrl))
						{
							arguments.Add($"-Sentry=\"{_hordeConfig.UBASentryUrl}\"");
						}
						arguments.Add("-ProxyPort=" + self.ProxyPort!.AgentPort);
						if (_config.bUseQuic)
						{
							arguments.Add("-quic");
						}
						//arguments.Add("-NoStore");
						//arguments.Add("-KillRandom"); // For debugging

						if (_targetWorkerPlatform == OSPlatform.OSX)
						{
							// we need to populate the cas with all known xcodes so we can serve all the ones we have installed
							string xcodeVersion = Utils.RunLocalProcessAndReturnStdOut("/bin/sh", "-c '/usr/bin/defaults read $(xcode-select -p)/../version.plist ProductBuildVersion");
							arguments.Add($"-populateCasFromXcodeVersion={xcodeVersion}");
							arguments.Add("-killtcphogs");
						}

						arguments.Add($"-Dir=%{HordeEnvKeys.SharedDirPath}%/Uba");
						arguments.Add($"-Eventfile=%{HordeEnvKeys.TerminationSignalFile}%");
						arguments.Add($"-MaxCpu=%{HordeEnvKeys.CpuCount}%");
						arguments.Add($"-MulCpu=%{HordeEnvKeys.CpuMultiplier}%");
						arguments.Add("-MaxCon=8");
						arguments.Add($"-MaxIdle={_hordeConfig.HordeMaxIdle}");
						arguments.Add("-UseCrawler");
						// arguments.Add("-ProxyUseLocalStorage"); // If set then agent's cas storage will be used by proxy. [honk] This is disabled because we suspect a hang in this feature
						//arguments.Add("-UseIocp=4");
						//arguments.Add("-NoStore"); // This means that no cas files will be written to disk.. so no state is stored between runs

						if (!String.IsNullOrEmpty(desc))
						{
							arguments.Add($"-Description=\"{desc}\"");
						}

						if (_config.bLogEnabled)
						{
							arguments.Add("-Log");
						}

						LogLevel logLevel = _config.bDetailedLog ? LogLevel.Information : LogLevel.Debug;

						string executable = _targetWorkerPlatform == OSPlatform.Windows ? "UbaAgent.exe" : "UbaAgent";
						logger.Log(logLevel, "Executing child process: {Executable} {Arguments}", executable, CommandLineArguments.Join(arguments));

						bool allowWine = _hordeConfig.bHordeAllowWine && _targetWorkerPlatform == OSPlatform.Windows;
						ExecuteProcessFlags execFlags = allowWine ? ExecuteProcessFlags.UseWine : ExecuteProcessFlags.None;
						await using AgentManagedProcess process = await channel.ExecuteAsync(executable, arguments, null, null, execFlags, cancellationToken);
						bool shouldConnect = !useListen;
						string? line;

						while ((line = await process.ReadLineAsync(cancellationToken)) != null)
						{
							logger.Log(logLevel, "{Line}", line);

							if (shouldConnect && line.Contains("Listening on", StringComparison.OrdinalIgnoreCase)) // This log entry means that the agent is ready for connections.
							{
								long totalMs = self.StartTime!.ElapsedMilliseconds;
								logger.LogInformation("Connecting to UbaAgent on {Ip}:{Port} (local agent port {AgentPort}) {Seconds}.{Milliseconds} seconds after assigned",
									self.Ip, self.Port!.Port, self.Port.AgentPort, totalMs / 1000, totalMs % 1000);

								if (!_scheduler!.AddClient(self.Ip!, self.Port.Port, _crypto))
								{
									break;
								}
								shouldConnect = false;
							}

							// Active only once the agent's session with this host is up; until then its cores are still queued
							if (!self.Active && IsAgentSessionStartedLine(line))
							{
								self.Active = true;
								UpdateHordeStatus(null);
							}
						}
						self.NumLogicalCores = 0;
						UpdateHordeStatus(null);
						logger.LogDebug("Shutting down process");
						int ExitCode = await process.WaitForExitAsync(cancellationToken);
						if (ExitCode != 0)
						{
							logger.LogInformation("UbaAgent exited with exit code: {ExitCode}", ExitCode);
						}
					}

					logger.LogDebug("Closing channel");
					await lease.CloseAsync(cancellationToken);
				}
			}
			catch (TimeoutException)
			{
				self.NumLogicalCores = 0;
				UpdateHordeStatus(null);
			}
			catch (ComputeExecutionCancelledException ex)
			{
				// Cancellations are expected to happen due to spot instance interruptions or unscheduled maintenance of agents
				self.NumLogicalCores = 0;
				UpdateHordeStatus(null);

				if (!cancellationToken.IsCancellationRequested)
				{
					logger.Log(_strict ? LogLevel.Information : LogLevel.Debug, KnownLogEvents.Systemic_Horde_Compute, ex, "Compute lease cancelled");
				}
			}
			catch (Exception ex)
			{
				self.NumLogicalCores = 0;
				UpdateHordeStatus(null);

				if (!cancellationToken.IsCancellationRequested)
				{
					logger.Log(_strict ? LogLevel.Error : LogLevel.Debug, KnownLogEvents.Systemic_Horde_Compute, ex, "Exception in worker task: {Ex}", ex.ToString());

					// Add additional properties to aid debugging
					logger.Log(_strict ? LogLevel.Information : LogLevel.Debug, KnownLogEvents.Systemic_Horde_Compute, ex, "UBA agent locator {UBAAgentLocator}", _ubaAgentLocator.ToString());
				}
			}
		}

		string _additionalStatus = "";
		string _lastStatus = "";

		/// <summary>
		/// Whether a line of UbaAgent output is the one it logs once connected to the host and its session has started, in either connection direction
		/// </summary>
		internal static bool IsAgentSessionStartedLine(string line)
			=> line.Contains("ession ", StringComparison.Ordinal) && line.Contains(" started", StringComparison.Ordinal)
				&& (line.Contains("Client session ", StringComparison.Ordinal) || line.Contains("- Session ", StringComparison.Ordinal));

		internal bool DisableRemoteExecutionOnAgent()
		{
			lock (_workers)
			{
				for (int i = _workers.Count - 1; i >= 0; i--)
				{
					Worker worker = _workers[i];
					if (!worker.Active)
					{
						continue;
					}
					_scheduler?.DisableRemoteExecutionOnAgent(worker.Name!);
					return true;
				}
			}
			return false;
		}

		internal void UpdateHordeStatus(string? additionalStatus)
		{
			if (additionalStatus != null)
			{
				_additionalStatus = additionalStatus;
			}

			if (_updateStatus == null)
			{
				return;
			}

			int activeCores;
			int queuedCores;
			int activeAgents;
			int queuedAgents;
			GetCoreCount(out activeCores, out queuedCores, out activeAgents, out queuedAgents);
			string status = $"Running. {activeAgents} agent{(activeAgents != 1 ? "s" : "")} ({activeCores} cores){_additionalStatus} {(queuedAgents != 0 ? $"(Preparing {queuedAgents} agent{(queuedAgents != 1 ? "s" : "")})" : "")}";
			if (_lastStatus != status)
			{
				_lastStatus = status;
				_updateStatus(0, 6, status, EpicGames.UBA.LogEntryType.Info, null);
			}
		}

		static OSPlatform GetTargetWorkerPlatform(string? agentPlatform)
		{
			if (!String.IsNullOrEmpty(agentPlatform))
			{
				if (agentPlatform.Contains(OsFamilyLinux, StringComparison.OrdinalIgnoreCase))
				{
					return OSPlatform.Linux;
				}
				if (agentPlatform.Contains(OsFamilyWindows, StringComparison.OrdinalIgnoreCase))
				{
					return OSPlatform.Windows;
				}
				if (agentPlatform.Contains(OsFamilyMacOS, StringComparison.OrdinalIgnoreCase))
				{
					return OSPlatform.OSX;
				}
			}

			return UBAExecutor.GetHostPlatform();
		}

		static Architecture GetTargetWorkerArchitecture(string? agentArchitecture, OSPlatform workerPlatform)
		{
			if (!String.IsNullOrEmpty(agentArchitecture))
			{
				if (agentArchitecture.Contains(OsArchArm64, StringComparison.OrdinalIgnoreCase))
				{
					return Architecture.Arm64;
				}
				if (agentArchitecture.Contains(OsArchX64, StringComparison.OrdinalIgnoreCase))
				{
					return Architecture.X64;
				}
			}

			// Every toolchain registered for another operating system is x64
			return workerPlatform == UBAExecutor.GetHostPlatform() ? RuntimeInformation.ProcessArchitecture : Architecture.X64;
		}
	}
}
