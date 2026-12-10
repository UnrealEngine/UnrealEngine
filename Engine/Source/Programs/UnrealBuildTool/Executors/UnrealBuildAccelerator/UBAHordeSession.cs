// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Common;
using EpicGames.Horde.Compute;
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

		const string ResourceLogicalCores = "LogicalCores";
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

		readonly List<Worker> _workers = [];

		public UBAHordeSession(UnrealBuildAcceleratorConfig config, UnrealBuildAcceleratorHordeConfig hordeConfig, IComputeClient client, string crypto, bool strict, ConnectionMode? connectionMode, Encryption? encryption, ILogger logger)
		{
			_config = config;
			_hordeConfig = hordeConfig;
			_client = client;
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

			// Set CPU resource need to zero (will also expire on the server if not updated)
			await UpdateCpuCoreNeedAsync(0);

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
				bool isDebug = false;
				if (isDebug)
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
			return new UnrealBuildAcceleratorCacheConfig() { CacheServer = ubaConfig.CacheEndpoint, RequireVfs = true, WriteCache = writeAccess.ToString(), Crypto = ubaConfig.CacheSessionKey, DesiredConnectionCount = desiredConnectionCount };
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

		static readonly HashSet<StringView> s_logProperties =
		[
			"ComputeIp",
			"CPU",
			"RAM",
			"DiskFreeSpace",
			"PhysicalCores",
			"LogicalCores",
			"EC2",
			"LeaseId",
			"aws-instance-type",
		];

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

		public async Task<bool> AddWorkerAsync(int activeCores, CancellationToken cancellationToken)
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

					int missingNumCores = Math.Max(0, _hordeConfig.HordeMaxCores - activeCores);
					await UpdateCpuCoreNeedAsync(missingNumCores, cancellationToken);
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

		int _targetCoreCount;

		async Task UpdateCpuCoreNeedAsync(int targetCoreCount, CancellationToken cancellationToken = default)
		{
			string? pool = _hordeConfig.HordePool;
			if (_client != null && pool != null && _clusterId != null && targetCoreCount != _targetCoreCount)
			{
				_targetCoreCount = targetCoreCount;

				_logger.LogDebug("Setting CPU core need to {TargetCoreCount}", targetCoreCount);
				Dictionary<string, int> resourceNeeds = new() { { ResourceLogicalCores, targetCoreCount } };
				try
				{
					await _client.DeclareResourceNeedsAsync(_clusterId.Value, pool, resourceNeeds, cancellationToken);
				}
				catch (Exception e)
				{
					_logger.Log(_strict ? LogLevel.Error : LogLevel.Debug, KnownLogEvents.Systemic_Horde_Compute, e, "Failed updating resource need to {TargetCoreCount} cores", targetCoreCount);
				}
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

		public static async Task<(UBAHordeSession?, string)> TryCreateHordeSessionAsync(UnrealBuildAcceleratorConfig ubaConfig, UnrealBuildAcceleratorHordeConfig hordeConfig, IComputeClient client, string crypto, bool strictErrors, ILogger logger, CancellationToken cancellationToken = default)
		{
			using TelemetrySpan hordeCreateTimlineEvent = UbtTracer.StartActiveSpan("HordeCreate");

			if (hordeConfig.DisableHorde)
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
			UBAHordeSession? session = null;
			try
			{
				session = new(ubaConfig, hordeConfig, client, crypto, strictErrors, connectionMode, encryption, logger);
				hordeCreateTimlineEvent.Dispose();
				await session.InitAsync(useSentry: !String.IsNullOrEmpty(hordeConfig.UBASentryUrl), cancellationToken);
				// The caller owns the session from here, so the finally block mustn't dispose it
				UBAHordeSession readySession = session;
				session = null;
				return (readySession, "Ready");
			}
			catch (TaskCanceledException)
			{
				return (null, "Cancelled");
			}
			catch (ConditionException ex)
			{
				logger.Log(strictErrors ? LogLevel.Error : LogLevel.Warning, "Invalid Horde condition '{Condition}': {Message}", hordeConfig.HordeCondition, ex.Message);
				return (null, ex.Message);
			}
			catch (Exception ex)
			{
				logger.Log(strictErrors ? LogLevel.Error : LogLevel.Information, ex, "Unable to create Horde session: {Message}", ex.Message);
				return (null, ex.Message);
			}
			finally
			{
				if (session != null)
				{
					await session.DisposeAsync();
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
						List<string> arguments = [];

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
						if (_config.UseQuic)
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

						if (_config.LogEnabled)
						{
							arguments.Add("-Log");
						}

						LogLevel logLevel = _config.DetailedLog ? LogLevel.Information : LogLevel.Debug;

						string executable = _targetWorkerPlatform == OSPlatform.Windows ? "UbaAgent.exe" : "UbaAgent";
						logger.Log(logLevel, "Executing child process: {Executable} {Arguments}", executable, CommandLineArguments.Join(arguments));

						bool allowWine = _hordeConfig.HordeAllowWine && _targetWorkerPlatform == OSPlatform.Windows;
						ExecuteProcessFlags execFlags = allowWine ? ExecuteProcessFlags.UseWine : ExecuteProcessFlags.None;
						await using AgentManagedProcess process = await channel.ExecuteAsync(executable, arguments, null, null, execFlags, cancellationToken);
						bool shouldConnect = !useListen;
						bool isFirstRead = true;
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

							if (isFirstRead)
							{
								isFirstRead = false;
								self.Active = true;
								UpdateHordeStatus(null);
							}
						}
						self.NumLogicalCores = 0;
						UpdateHordeStatus(null);
						logger.LogDebug("Shutting down process");
						int exitCode = await process.WaitForExitAsync(cancellationToken);
						if (exitCode != 0)
						{
							logger.LogInformation("UbaAgent exited with exit code: {ExitCode}", exitCode);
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
