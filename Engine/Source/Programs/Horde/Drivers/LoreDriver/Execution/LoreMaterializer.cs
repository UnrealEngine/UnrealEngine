// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Specialized;
using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using System.Web;
using EpicGames.Core;
using HordeCommon.Rpc.Messages;
using JobDriver.Execution;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace LoreDriver.Execution;

/// <summary>
/// Options for <see cref="LoreMaterializer" />
/// </summary>
/// <param name="DirPath">Base directory for this workspace</param>
/// <param name="AgentWorkspace">Workspace options</param>
/// <param name="HostName">Optional hostname override</param>
/// <param name="EnvVars">Optional environment variables to specify</param>
/// <param name="MaxFileConcurrency">Maximum number of concurrent file system operations</param>
/// <param name="MaxFileScanConcurrency">Maximum number of concurrent file system scanning operations</param>
/// <param name="LoreExecutablePath">Path to Lore binary (optional, defaults to discovery)</param>
/// <param name="Repository">Lore repository name (e.g., "MyRepo"). Passed via Method query string from the server.</param>
/// <param name="Branch">Lore branch name to sync from (e.g., "main"). If not specified, derived from stream name.</param>
/// <param name="MaxConnections">Cap on parallel connections during transfers (CLI --max-connections). Null leaves the CLI default. The Lore counterpart of the Perforce syncThreads knob.</param>
/// <param name="FileCountLimit">Cap on files open in parallel (CLI --file-count-limit). Null leaves the CLI default.</param>
/// <param name="FileSizeLimit">Cap on total bytes open in parallel (CLI --file-size-limit). Null leaves the CLI default.</param>
/// <param name="CompressLimit">Cap on parallel compress operations (CLI --compress-limit). Null leaves the CLI default.</param>
/// <param name="UseSharedStore">Back clones with the machine-wide shared immutable store instead of a per-workspace store (CLI --use-shared-store). Content then survives workspace wipes, so the clone fallback stops costing a full re-download.</param>
/// <param name="SharedStorePath">Shared store location override (CLI --shared-store-path). Null uses the system default. Only meaningful with <paramref name="UseSharedStore"/>.</param>
/// <param name="CacheFragments">Cache fragment payloads fetched from remote in the local store (CLI --cache), trading disk for faster re-syncs.</param>
/// <param name="Vfs">Raw vfs value from the workspace method: "swfs" asks for the SWFS virtual filesystem, absent or "none" for files on disk. Strictly opt-in: the materializer checks the machine first and falls back to files on disk when SWFS is unavailable (see <see cref="LoreVfsPreflight"/>).</param>
public record LoreMaterializerOptions(
	string DirPath,
	RpcAgentWorkspace AgentWorkspace,
	string? HostName,
	IReadOnlyDictionary<string, string>? EnvVars,
	int MaxFileConcurrency,
	int MaxFileScanConcurrency,
	string? LoreExecutablePath = null,
	string? Repository = null,
	string? Branch = null,
	int? MaxConnections = null,
	int? FileCountLimit = null,
	long? FileSizeLimit = null,
	int? CompressLimit = null,
	bool UseSharedStore = false,
	string? SharedStorePath = null,
	bool CacheFragments = false,
	string? Vfs = null)
{
	/// <inheritdoc cref="LoreMaterializerOptions(String, RpcAgentWorkspace, String, IReadOnlyDictionary{String, String}, Int32, Int32, String, String, String, Nullable{Int32}, Nullable{Int32}, Nullable{Int64}, Nullable{Int32}, Boolean, String, Boolean, String)"/>
	public LoreMaterializerOptions(string dirPath, RpcAgentWorkspace agentWorkspace, string? hostName = null, IReadOnlyDictionary<string, string>? envVars = null, int? maxFileConcurrency = null, int? maxFileScanConcurrency = null, string? loreExecutablePath = null, string? repository = null, string? branch = null)
		: this(
			  dirPath,
			  agentWorkspace,
			  hostName,
			  envVars,
			  maxFileConcurrency ?? GetDefaultThreadCount(4),
			  maxFileScanConcurrency ?? GetDefaultThreadCount(4),
			  loreExecutablePath,
			  repository,
			  branch)
	{ }

	static int GetDefaultThreadCount(int defaultValue)
		=> Math.Min(defaultValue, Math.Max(Environment.ProcessorCount - 1, 1));

	/// <summary>
	/// Gets the Lore executable path, trying multiple locations:
	/// 1. Explicit path from configuration (if set)
	/// 2. Tools/{platform}/lore relative to LoreDriver assembly location
	/// 3. "lore" on system PATH (fallback)
	/// </summary>
	public string GetLoreExecutable()
	{
		if (!String.IsNullOrEmpty(LoreExecutablePath))
		{
			return LoreExecutablePath;
		}

		// Use AppContext.BaseDirectory - Assembly.Location returns "" in single-file publish mode
		string assemblyDir = AppContext.BaseDirectory.TrimEnd(Path.DirectorySeparatorChar);
		if (!String.IsNullOrEmpty(assemblyDir))
		{
			string binaryName = OperatingSystem.IsWindows() ? "lore.exe" : "lore";

			// Check Tools/{platform}/lore (source tree layout)
			string platformDir = GetRuntimePlatformDirectory();
			string platformPath = Path.Combine(assemblyDir, "Tools", platformDir, binaryName);
			if (File.Exists(platformPath))
			{
				return platformPath;
			}

			// Check Tools/lore (build output layout)
			string flatPath = Path.Combine(assemblyDir, "Tools", binaryName);
			if (File.Exists(flatPath))
			{
				return flatPath;
			}
		}

		// Fallback to PATH
		return "lore";
	}

	/// <summary>
	/// Whether the executable is given by location (absolute or relative path) rather than as a bare name to be found on PATH.
	/// </summary>
	internal static bool IsExplicitLocation(string executable)
		=> Path.IsPathRooted(executable) || executable.Contains('/', StringComparison.Ordinal) || executable.Contains(Path.DirectorySeparatorChar, StringComparison.Ordinal);

	/// <summary>
	/// Gets the directory holding the Lore executable. A bare name is looked up on the given PATH value, as the process start would;
	/// null when it is not found there.
	/// </summary>
	internal static string? GetLoreDirectory(string executable, string? path)
	{
		if (IsExplicitLocation(executable))
		{
			return Path.GetDirectoryName(Path.GetFullPath(executable));
		}

		string fileName = OperatingSystem.IsWindows() && !executable.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) ? executable + ".exe" : executable;
		foreach (string dir in (path ?? String.Empty).Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
		{
			// A relative entry is relative to the driver's working directory, so steps need it as a full path
			string fullDir = Path.GetFullPath(dir);
			if (File.Exists(Path.Combine(fullDir, fileName)))
			{
				return fullDir;
			}
		}
		return null;
	}

	/// <summary>
	/// Global CLI options appended to every materializing lore invocation (clone, sync, reset).
	/// Always includes --non-interactive and --no-pager: a prompt or a pager on an agent hangs
	/// the lease until the timeout kills it. The parallelism caps and --cache are appended only
	/// when configured, leaving the CLI defaults otherwise.
	/// </summary>
	public string GetGlobalCliArguments()
	{
		List<string> args = new List<string> { "--non-interactive", "--no-pager" };
		if (MaxConnections is int maxConnections)
		{
			args.Add("--max-connections");
			args.Add(maxConnections.ToString(CultureInfo.InvariantCulture));
		}
		if (FileCountLimit is int fileCountLimit)
		{
			args.Add("--file-count-limit");
			args.Add(fileCountLimit.ToString(CultureInfo.InvariantCulture));
		}
		if (FileSizeLimit is long fileSizeLimit)
		{
			args.Add("--file-size-limit");
			args.Add(fileSizeLimit.ToString(CultureInfo.InvariantCulture));
		}
		if (CompressLimit is int compressLimit)
		{
			args.Add("--compress-limit");
			args.Add(compressLimit.ToString(CultureInfo.InvariantCulture));
		}
		if (CacheFragments)
		{
			args.Add("--cache");
		}
		return String.Join(" ", args);
	}

	/// <summary>
	/// Gets the runtime platform directory name (e.g., "win-x64", "linux-x64", "osx-arm64")
	/// </summary>
	private static string GetRuntimePlatformDirectory()
	{
		string os;
		if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
		{
			os = "win";
		}
		else if (RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
		{
			os = "linux";
		}
		else if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
		{
			os = "osx";
		}
		else
		{
			os = "unknown";
		}

		string arch = RuntimeInformation.ProcessArchitecture switch
		{
			Architecture.X64 => "x64",
			Architecture.Arm64 => "arm64",
			Architecture.X86 => "x86",
			Architecture.Arm => "arm",
			_ => "unknown"
		};

		return $"{os}-{arch}";
	}

	/// <summary>
	/// Parse options from <see cref="RpcAgentWorkspace.Method" /> as HTTP query string.
	/// Supported parameters:
	/// - name: Materializer name (required, must be "Lore")
	/// - repository: Lore repository name (e.g., "MyRepo")
	/// - branch: Lore branch name to sync from (e.g., "main")
	/// - maxConnections, fileCountLimit, fileSizeLimit, compressLimit: transfer parallelism caps,
	///   forwarded as the matching lore global flags. Unset leaves the CLI defaults. These are the
	///   Lore counterparts of the Perforce syncThreads/syncBatch/syncBatchSize knobs.
	/// - useSharedStore (true/false), sharedStorePath: back clones with the machine-wide shared
	///   immutable store, so content survives workspace wipes.
	/// - cache (true/false): cache fragment payloads fetched from remote in the local store,
	///   trading disk for faster re-syncs.
	/// - vfs (swfs/none): materialize through the SWFS virtual filesystem where the machine
	///   supports it, files on disk otherwise. Kept raw so an unsupported value can be logged.
	/// </summary>
	/// <param name="dirPath">Base directory for this workspace</param>
	/// <param name="agentWorkspace">Workspace options</param>
	public static LoreMaterializerOptions FromMethodString(string dirPath, RpcAgentWorkspace agentWorkspace)
	{
		if (String.IsNullOrEmpty(agentWorkspace.Method))
		{
			return new LoreMaterializerOptions(dirPath, agentWorkspace);
		}

		NameValueCollection queryParams = HttpUtility.ParseQueryString(agentWorkspace.Method);

		LoreMaterializerOptions options = new LoreMaterializerOptions(dirPath, agentWorkspace, repository: queryParams["repository"], branch: queryParams["branch"]);

		// Transfer parallelism caps
		if (Int32.TryParse(queryParams["maxConnections"], out int maxConnections))
		{
			options = options with { MaxConnections = maxConnections };
		}
		if (Int32.TryParse(queryParams["fileCountLimit"], out int fileCountLimit))
		{
			options = options with { FileCountLimit = fileCountLimit };
		}
		if (Int64.TryParse(queryParams["fileSizeLimit"], out long fileSizeLimit))
		{
			options = options with { FileSizeLimit = fileSizeLimit };
		}
		if (Int32.TryParse(queryParams["compressLimit"], out int compressLimit))
		{
			options = options with { CompressLimit = compressLimit };
		}

		// Shared immutable store
		string? useSharedStoreStr = queryParams["useSharedStore"];
		if (!String.IsNullOrEmpty(useSharedStoreStr))
		{
			options = options with { UseSharedStore = ParseBoolValue(useSharedStoreStr) };
		}
		string? sharedStorePath = queryParams["sharedStorePath"];
		if (!String.IsNullOrEmpty(sharedStorePath))
		{
			options = options with { SharedStorePath = sharedStorePath };
		}

		// Local caching of remotely fetched fragment payloads
		string? cacheStr = queryParams["cache"];
		if (!String.IsNullOrEmpty(cacheStr))
		{
			options = options with { CacheFragments = ParseBoolValue(cacheStr) };
		}

		// Virtual filesystem; validated and checked against the machine at sync time
		string? vfs = queryParams[LoreVfsPreflight.MethodKey];
		if (!String.IsNullOrEmpty(vfs))
		{
			options = options with { Vfs = vfs };
		}

		return options;
	}

	static bool ParseBoolValue(string value)
		=> value.Equals("true", StringComparison.OrdinalIgnoreCase) || value.Equals("1", StringComparison.Ordinal);
}

/// <summary>
/// Materializer for Lore workspaces
/// </summary>
/// <remarks>
/// <para>
/// <b>macOS:</b> Lore binary must be signed with an Apple Developer ID certificate. Ad-hoc signed binaries
/// cause macOS Gatekeeper to flag created directories as untrusted, breaking executables (SIGKILL/error 137).
/// A workaround recreates Engine/Binaries/ThirdParty/DotNet after sync - see <see cref="RefreshDotNetDirectories"/>.
/// </para>
/// <para>
/// <b>SWFS:</b> a workspace whose method carries vfs=swfs is materialized through Epic's Split Write
/// File System where the machine supports it, and as files on disk otherwise. The two modes use
/// separate directories (Sync and SyncVfs), so falling back never has to remove an SWFS instance the
/// driver cannot safely remove, and <see cref="SyncDir"/> reflects the mode the last sync chose.
/// </para>
/// <para>
/// An SWFS instance is never deleted from disk: it stays registered and mounted, and the Lore service
/// remounts it at its next start. Every removal goes through 'lore repository instance delete'.
/// Each SWFS sync replaces the instance rather than syncing it in place, because this Lore version
/// cannot diff an SWFS working tree, so an in-place sync would keep a previous build's edits to
/// tracked files the new revision leaves unchanged. The shared store keeps that cheap: an SWFS clone
/// writes no files and fetches nothing already cached.
/// </para>
/// </remarks>
public sealed class LoreMaterializer : IWorkspaceMaterializer
{
	/// <summary>
	/// Name of this materializer
	/// </summary>
	public const string TypeName = "Lore";

	internal const int CurrentStateVersion = 4;
	internal const string PlainSyncDirName = "Sync";
	internal const string VfsSyncDirName = "SyncVfs";
	internal enum TransactionStatus { Clean = 0, Dirty = 1 }

	internal record WorkspaceFile(string ClientFile, string LocalFile);

	/// <summary>
	/// Workspace state persisted between syncs
	/// </summary>
	/// <param name="Version">State format version; older versions force a clean clone</param>
	/// <param name="Status">Whether the last sync completed</param>
	/// <param name="Identifier">Workspace identifier</param>
	/// <param name="Stream">Stream the workspace syncs</param>
	/// <param name="Changelist">Change the workspace was last synced to</param>
	/// <param name="ShelvedChangelist">Shelved change applied on top, if any</param>
	/// <param name="DirtyFiles">Files modified locally</param>
	/// <param name="ViewHash">Hash of the view the workspace was synced with</param>
	/// <param name="SwfsInstance">True while SyncVfs holds an SWFS instance this workspace created and has not released. Written before the clone starts, so an interrupted clone still leaves a marker for the next sync or conform to release. Absent in state written by older drivers.</param>
	/// <param name="Vfs">"swfs" when the last completed sync went through SWFS. The files-on-disk workspace was not kept current then, so the next files-on-disk sync must not trust it. Absent otherwise.</param>
	/// <param name="Operation">"clone" or "sync": the operation that was running when the state was written as Dirty. Absent when Clean and in state written by older drivers, which reads as "clone".</param>
	internal record State(
		int Version,
		TransactionStatus Status,
		string Identifier,
		string Stream,
		int Changelist,
		int ShelvedChangelist,
		List<WorkspaceFile> DirtyFiles,
		string? ViewHash = null,
		[property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] bool? SwfsInstance = null,
		[property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? Vfs = null,
		[property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? Operation = null);

	internal const string CloneOperation = "clone";
	internal const string SyncOperation = "sync";
	internal const string DirtyTargetsFilename = "dirty-targets.txt";

	/// <summary>
	/// The Lore CLI a command runs, and whether it relays to the Lore service
	/// </summary>
	/// <param name="Executable">The driver's staged binary for files on disk; the Lore service's own executable for SWFS, so client and service versions match</param>
	/// <param name="UseService">Sets LORE_USE_SERVICE for the command. SWFS commands must relay; commands on files on disk must not, so they never depend on a service the machine may have set to be used automatically.</param>
	internal sealed record LoreCli(string Executable, bool UseService);

	/// <inheritdoc/>
	public DirectoryReference SyncDir => _workspaceDir;

	/// <inheritdoc/>
	public DirectoryReference BaseDir { get; }

	/// <inheritdoc/>
	public string Name => TypeName;

	/// <inheritdoc/>
	public string Identifier { get; }

	/// <inheritdoc/>
	public IReadOnlyDictionary<string, string> EnvironmentVariables { get; private set; }

	/// <summary>
	/// Directory of the Lore executable the driver runs, or null when it can't be located. Job steps get it on their PATH.
	/// </summary>
	public string? LoreDirectory => LoreMaterializerOptions.GetLoreDirectory(_options.GetLoreExecutable(), Environment.GetEnvironmentVariable("PATH"));

	/// <summary>
	/// Whether <see cref="LoreDirectory"/> was found by searching PATH, as opposed to being the driver's own staged or configured binary.
	/// </summary>
	public bool LoreDirectoryIsFromPath => !LoreMaterializerOptions.IsExplicitLocation(_options.GetLoreExecutable());

	/// <inheritdoc/>
	public bool IsPerforceWorkspace => false;

	/// <summary>
	/// The mode the last sync materialized this workspace through
	/// </summary>
	internal LoreVfsMode Mode { get; set; } = LoreVfsMode.None;

	private static readonly JsonSerializerOptions s_jsonOptions = new() { WriteIndented = true };
	private static readonly Regex s_tokenRedactRegex = new Regex(@"(--(?:api-key|token)\s+)\S+", RegexOptions.Compiled);
	private static readonly Regex s_progressLineRegex = new Regex(@"^Cloning \d+ files \(", RegexOptions.Compiled);

	private readonly LoreMaterializerOptions _options;
	private readonly Tracer _tracer;
	private readonly ILogger _logger;
	private readonly LoreVfsPreflight _preflight;
	private readonly DirectoryReference _metadataDir;
	private readonly DirectoryReference _plainDir;
	private readonly DirectoryReference _vfsDir;
	private DirectoryReference _workspaceDir;
	private LoreCli? _swfsCli;
	private SyncOptions? _lastSyncOptions;

	// Whether this sync already tried to release the SWFS instance, so a failed release is not retried in the same sync
	private bool _releaseAttempted;

	/// <summary>
	/// How long releasing an SWFS instance may take, so a stuck release cannot hang a conform that
	/// offers several orphaned directories in turn. Only the client is stopped; the service may finish
	/// the release later, which the next sync handles. The SWFS clone and login are not bounded: a
	/// clone's length depends on the repository, and the lease timeout covers a stuck one.
	/// </summary>
	internal static readonly TimeSpan ReleaseTimeout = TimeSpan.FromMinutes(10);

	/// <summary>
	/// Exit code of Lore's RepositoryNotFound error (lore-base error.rs)
	/// </summary>
	internal const int RepositoryNotFoundExitCode = 89;

	// Whether SyncVfs holds an unreleased SWFS instance. Null until this instance has read the
	// workspace state, so a finalize without a sync preserves the stored marker instead of erasing it.
	private bool? _holdsSwfsInstance;

	private const string StateFilename = "State.json";
	private const string ViewFilename = "view.txt";
	private readonly string _stateFile;
	private readonly string _stateTempFile;

	/// <summary>
	/// Path to the view file used for Lore clone operations
	/// </summary>
	private string ViewFilePath => Path.Join(_metadataDir.FullName, ViewFilename);

	/// <summary>
	/// The CLI for files on disk: the driver's staged binary, never relaying to the service
	/// </summary>
	private LoreCli PlainCli => new LoreCli(_options.GetLoreExecutable(), UseService: false);

	/// <summary>
	/// Constructor
	/// </summary>
	public LoreMaterializer(LoreMaterializerOptions options, Tracer tracer, ILogger logger)
		: this(options, tracer, logger, null)
	{
	}

	/// <summary>
	/// Constructor taking the SWFS preflight, for tests
	/// </summary>
	internal LoreMaterializer(LoreMaterializerOptions options, Tracer tracer, ILogger logger, LoreVfsPreflight? preflight)
	{
		_options = options;
		Identifier = options.AgentWorkspace.Identifier;
		EnvironmentVariables = options.EnvVars ?? new Dictionary<string, string>();
		_tracer = tracer;
		_logger = logger;
		_preflight = preflight ?? new LoreVfsPreflight(new LoreVfsHost());
		_metadataDir = DirectoryReference.Combine(new DirectoryReference(_options.DirPath), Identifier);
		_plainDir = DirectoryReference.Combine(_metadataDir, PlainSyncDirName);
		_vfsDir = DirectoryReference.Combine(_metadataDir, VfsSyncDirName);
		_workspaceDir = _plainDir;
		_stateFile = Path.Join(_metadataDir.FullName, StateFilename);
		_stateTempFile = Path.Join(_metadataDir.FullName, StateFilename + ".tmp");
		BaseDir = _metadataDir;
	}

	/// <inheritdoc/>
	public void Dispose()
	{
		// No resources to dispose for stubbed implementation
	}

	/// <inheritdoc/>
	public ILogger GetLogger(ILogger logger)
	{
		// Lore does not use PerforceMetadataLogger - return logger as-is
		return logger;
	}

	/// <inheritdoc/>
	public async Task SyncAsync(int changeNum, int shelveChangeNum, SyncOptions options, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(SyncAsync)}");
		using ILoggerProgress syncStatus = _logger.BeginProgressScope("Syncing files...");
		Stopwatch syncTimer = Stopwatch.StartNew();

		_lastSyncOptions = options;
		_releaseAttempted = false;

		// Lore does not support Perforce-style shelving. Preflights use branch-based approach
		// where the preflight branch is specified via the Stream field.
		if (shelveChangeNum != 0)
		{
			_logger.LogWarning(
				"shelveChangeNum ({ShelveChange}) ignored for Lore workspaces. " +
				"Lore uses branch-based preflights via the Stream field.",
				shelveChangeNum);
		}

		// Resolve the CLI revision up front so an unusable revision fails before any state is touched
		string cliRevision = GetCliRevision(changeNum, _options.AgentWorkspace.RevisionHash, _options.Branch);
		_logger.LogInformation("Revision: {RevisionHash} (change: {ChangeNum}, CLI format: {CliRevision})",
			_options.AgentWorkspace.RevisionHash, changeNum, cliRevision);

		// A numeric revision is only unique within one branch, so it is resolved against whichever
		// branch this workspace is on. The server sends signatures now; a number means the job
		// predates that, and if its branch is not the one the number was minted on, this materializes
		// the wrong commit with no other symptom. Say so.
		if (!String.IsNullOrEmpty(_options.AgentWorkspace.RevisionHash) && UInt64.TryParse(_options.AgentWorkspace.RevisionHash, out _))
		{
			_logger.LogWarning("Revision {RevisionHash} is a per-branch revision number, not a signature; resolving it against branch '{Branch}'. Revision numbers are not unique across branches.",
				_options.AgentWorkspace.RevisionHash, String.IsNullOrEmpty(_options.Branch) ? "main" : _options.Branch);
		}

		// Write view file before sync
		await WriteViewFileAsync(cancellationToken);

		// Decide between SWFS and files on disk before touching the workspace
		LoreVfsDecision decision = await DecideVfsAsync(cancellationToken);
		SetVfsSpanAttributes(span, decision);

		// Log the binary in use and authenticate before the state turns Dirty, so a transient login
		// failure leaves the workspace trusted and the next sync incremental. An SWFS login failure
		// falls back to files on disk instead of failing the lease.
		LoreCli? swfsCli = (decision.Effective == LoreVfsMode.Swfs) ? new LoreCli(decision.ServiceBinaryPath!, UseService: true) : null;
		if (swfsCli != null)
		{
			await LogLoreVersionAsync(swfsCli.Executable, cancellationToken);
			try
			{
				await LoginAsync(swfsCli, cancellationToken);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				decision = decision.FallBack(LoreVfsReason.LoginFailed, ex.Message);
				LogVfsDecision(decision);
				SetVfsSpanAttributes(span, decision);
				await DrainServiceMessagesAsync(swfsCli, cancellationToken);
				swfsCli = null;
			}
		}

		bool plainLoggedIn = false;
		if (swfsCli == null)
		{
			await LogLoreVersionAsync(PlainCli.Executable, cancellationToken);
			await LoginAsync(PlainCli, cancellationToken);
			plainLoggedIn = true;
		}

		// Set environment variables for Lore workspace
		Dictionary<string, string> environmentVariables = new Dictionary<string, string>()
		{
			["LORE_WORKSPACE"] = Identifier,
			["LORE_STREAM"] = _options.AgentWorkspace.Stream,
		};
		EnvironmentVariables = environmentVariables;

		// Load previous state BEFORE saving dirty state, because SaveStateAsync
		// overwrites the ViewHash with the current value (destroying the old one).
		State? previousState = await LoadStateAsync(cancellationToken);

		// The marker is the record, and the guard file its copy on the normal disk. Only when the state
		// is missing altogether is the SWFS directory itself checked: a lost record must not let a live
		// mount be mistaken for nothing, but probing the mount root otherwise risks blocking on a
		// service whose mounts are stuck.
		_holdsSwfsInstance = previousState?.SwfsInstance == true
			|| File.Exists(GuardFilePath)
			|| (previousState == null && Directory.Exists(_vfsDir.FullName));
		SetSwfsInstanceMarker(_holdsSwfsInstance == true);

		List<WorkspaceFile> dirtyFiles = previousState?.DirtyFiles ?? [];
		string? initialOperation = GetInitialOperation(previousState, swfsCli != null);
		await SaveStateAsync(TransactionStatus.Dirty, changeNum, shelveChangeNum, dirtyFiles, initialOperation, cancellationToken);

		if (swfsCli != null)
		{
			(LoreVfsReason Reason, string? Detail)? failure;
			try
			{
				failure = await SyncSwfsAsync(swfsCli, cliRevision, decision, cancellationToken);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				// Such as the service executable disappearing between the preflight and the clone
				_logger.LogWarning(ex, "SWFS sync failed: {Message}", ex.Message);
				failure = (LoreVfsReason.CloneFailed, ex.Message);
				if (_holdsSwfsInstance == true && !_releaseAttempted && !Directory.Exists(_vfsDir.FullName))
				{
					// The clone never started, so there is no instance to record or release
					SetSwfsInstanceMarker(false);
				}
				await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);
			}

			if (failure == null)
			{
				Mode = LoreVfsMode.Swfs;
				_swfsCli = swfsCli;
				_workspaceDir = _vfsDir;

				// Tell job steps the workspace is an SWFS mount. They are not made to relay: that would send
				// every lore command in the step - including ones on unrelated repositories - through the
				// service. A step that runs lore in this workspace sets LORE_USE_SERVICE=1 itself.
				environmentVariables["LORE_VFS"] = FormatMode(LoreVfsMode.Swfs);

				LogVfsDecision(decision);
				DeleteStalePlainWorkspace();
				await DrainServiceMessagesAsync(swfsCli, cancellationToken);
			}
			else
			{
				decision = decision.FallBack(failure.Value.Reason, failure.Value.Detail);
				LogVfsDecision(decision);
				SetVfsSpanAttributes(span, decision);
				await DrainServiceMessagesAsync(swfsCli, cancellationToken);
			}
		}

		if (decision.Effective == LoreVfsMode.None)
		{
			Mode = LoreVfsMode.None;
			_swfsCli = null;
			_workspaceDir = _plainDir;

			// After an SWFS fallback, the binary for files on disk has not authenticated yet
			LoreCli plainCli = PlainCli;
			if (!plainLoggedIn)
			{
				await LogLoreVersionAsync(plainCli.Executable, cancellationToken);
				await LoginAsync(plainCli, cancellationToken);
			}

			// An instance left from an earlier SWFS sync, which this workspace no longer materializes through
			if (_holdsSwfsInstance == true && !_releaseAttempted)
			{
				await TryReleaseStaleSwfsInstanceAsync(decision, cancellationToken);
			}

			await SyncPlainAsync(plainCli, cliRevision, previousState, options, cancellationToken);

			// macOS workaround - Lore binary needs proper signing (see class remarks)
			if (OperatingSystem.IsMacOS())
			{
				RefreshDotNetDirectories();
			}
		}

		await SaveStateAsync(TransactionStatus.Clean, changeNum, shelveChangeNum, [], null, cancellationToken);

		_logger.LogInformation("Lore workspace ready at {Path} through {Mode} in {Elapsed:0.0}s", _workspaceDir.FullName, FormatMode(Mode), syncTimer.Elapsed.TotalSeconds);
		syncStatus.Progress = $"({syncTimer.Elapsed.TotalSeconds:0.0}s)";
	}

	/// <summary>
	/// Syncs the files-on-disk workspace, incrementally when it can be trusted and by a clean clone otherwise
	/// </summary>
	private async Task SyncPlainAsync(LoreCli cli, string cliRevision, State? previousState, SyncOptions options, CancellationToken cancellationToken)
	{
		bool reset = false;
		bool purged = false;

		// Step 2: Check if workspace already has a valid Lore repository (the CLI is the
		// authority). If so, use incremental sync instead of full clone
		bool hasExistingRepo = await IsValidLoreRepositoryAsync(cancellationToken);

		// Step 2a: If the previous sync didn't complete cleanly, don't trust the workspace.
		// A partial clone/sync may have left a metadata directory but the files are incomplete.
		// An interrupted sync is repaired by a reset sync. An interrupted clone can look like a valid
		// repository with files missing, and state without a recorded operation is treated as one.
		if (hasExistingRepo && previousState?.Status == TransactionStatus.Dirty)
		{
			if (previousState.Operation == SyncOperation)
			{
				_logger.LogInformation("Previous sync did not complete cleanly (state is Dirty, operation sync). Repairing with a reset sync.");
				reset = true;
			}
			else
			{
				_logger.LogInformation("Previous sync did not complete cleanly (state is Dirty, operation {Operation}). Forcing clean clone.", previousState.Operation ?? CloneOperation);
				hasExistingRepo = false;
			}
		}

		// Step 2a1: The previous sync went through SWFS, so this directory - if anything survived the
		// cleanup of it - was not kept current, and the state's view hash describes the SWFS instance
		if (hasExistingRepo && previousState?.Vfs != null)
		{
			_logger.LogInformation("Previous sync went through {Vfs}, so the files-on-disk workspace is not current. Forcing clean clone.", previousState.Vfs);
			hasExistingRepo = false;
		}

		// Step 2a2: State version upgrade - force re-clone to pick up materializer fixes.
		// Version 2→3: view hash comparison was broken (hash was overwritten before comparison),
		// so workspaces may have stale files from old views. One-time re-clone to fix.
		// Version 3→4: workspaces could hold files the synced revision had deleted, so builds
		// compiled sources that no longer existed upstream. One-time re-clone to fix.
		if (hasExistingRepo && previousState != null && previousState.Version < CurrentStateVersion)
		{
			_logger.LogInformation("State version upgrade ({OldVersion} -> {NewVersion}). Forcing clean clone.", previousState.Version, CurrentStateVersion);
			hasExistingRepo = false;
		}

		// Step 2b: Detect view changes - if the view has changed since the last sync,
		// force a clean clone because `lore sync` doesn't re-apply view filters.
		// Files excluded by the new view would remain on disk, and newly included files
		// would not be fetched.
		if (hasExistingRepo)
		{
			string currentViewHash = ComputeViewHash(_options.AgentWorkspace.View);

			if (previousState?.ViewHash != null && previousState.ViewHash != currentViewHash)
			{
				_logger.LogInformation(
					"View has changed since last sync (previous: {PreviousHash}, current: {CurrentHash}). " +
					"Forcing clean clone to apply new view filters.",
					previousState.ViewHash, currentViewHash);
				hasExistingRepo = false;
			}
			else if (previousState?.ViewHash == null)
			{
				_logger.LogInformation("No previous view hash in state (state version upgrade). Forcing clean clone to establish baseline.");
				hasExistingRepo = false;
			}
			else
			{
				_logger.LogInformation("View hash unchanged ({ViewHash}), proceeding with incremental sync", currentViewHash);
			}
		}

		if (hasExistingRepo)
		{
			await SetOperationAsync(SyncOperation, cancellationToken);

			// A full conform purges first: "lore reset" needs a path, and "." is the workspace root. Unlike a
			// sync, it also restores modified tracked files.
			if (options.RemoveUntracked)
			{
				_logger.LogInformation("Removing untracked files from Lore workspace at {Path}", _plainDir.FullName);
				int exitCode = await ExecuteLoreAsync(cli, "reset . --purge", _plainDir.FullName, cancellationToken);
				if (exitCode != 0)
				{
					// Do not sync a tree that could not be cleaned
					_logger.LogWarning("Lore reset --purge failed with exit code {ExitCode}; syncing with a reset sync", exitCode);
					reset = true;
				}
				else
				{
					// The purge restored the tracked files, so a plain sync is enough
					reset = false;
					purged = true;
				}
			}

			// Use incremental sync - only downloads changed files
			_logger.LogInformation("Using incremental sync for existing Lore workspace");
			bool cloned = await SyncToRevisionAsync(cli, cliRevision, reset, cancellationToken);
			if (!cloned && !purged)
			{
				await RestoreDirtyFilesAsync(cli, cliRevision, previousState?.DirtyFiles ?? [], cancellationToken);
			}
		}
		else
		{
			await SetOperationAsync(CloneOperation, cancellationToken);

			// First sync, corrupted workspace, or view changed - do full clone
			{
				_logger.LogInformation("Cleaning Lore workspace at {Path}", _plainDir.FullName);
				using ILoggerProgress cleanStatus = _logger.BeginProgressScope("Cleaning workspace...");
				Stopwatch cleanTimer = Stopwatch.StartNew();

				ForceDeletePlainWorkspace();
				cleanStatus.Progress = $"({cleanTimer.Elapsed.TotalSeconds:0.0}s)";
			}

			Directory.CreateDirectory(_plainDir.FullName);

			// Clone with view and specific revision
			await CloneWithRevisionAsync(cli, cliRevision, cancellationToken);
		}
	}

	/// <summary>
	/// Decides whether this sync goes through SWFS, and logs the decision
	/// </summary>
	private async Task<LoreVfsDecision> DecideVfsAsync(CancellationToken cancellationToken)
	{
		LoreVfsDecision decision;
		if (String.IsNullOrEmpty(_options.Vfs))
		{
			decision = LoreVfsDecision.NotRequested;
		}
		else if (LoreVfsPreflight.TryParseMode(_options.Vfs, out LoreVfsMode requestedMode) && requestedMode == LoreVfsMode.Swfs && _options.AgentWorkspace.View.Count > 0)
		{
			// A mount that may not filter by the view could expose files a files-on-disk agent would not
			// have, and enumerating tools would build from them; keep agents in a pool building one tree
			decision = new LoreVfsDecision(_options.Vfs, LoreVfsMode.Swfs, LoreVfsMode.Swfs, LoreVfsReason.Enabled)
				.FallBack(LoreVfsReason.ViewNotSupported, $"{_options.AgentWorkspace.View.Count} view entries");
		}
		else
		{
			try
			{
				decision = await _preflight.EvaluateAsync(_options.Vfs, _options.GetLoreExecutable(), _logger, cancellationToken);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				// The preflight must never fail the lease: SWFS is an option, files on disk the default.
				// The decision line below carries the warning.
				_logger.LogInformation(ex, "SWFS preflight failed: {Message}", ex.Message);
				_ = LoreVfsPreflight.TryParseMode(_options.Vfs, out LoreVfsMode requested);
				decision = new LoreVfsDecision(_options.Vfs, requested, requested, LoreVfsReason.Enabled).FallBack(LoreVfsReason.PreflightFailed, ex.Message);
			}
		}
		// A decision to use SWFS is logged once the SWFS sync has succeeded or fallen back, so a sync
		// logs exactly one line naming its outcome
		if (decision.Effective != LoreVfsMode.Swfs)
		{
			LogVfsDecision(decision);
		}
		return decision;
	}

	/// <summary>
	/// Logs one line naming the mode this sync uses and why: Information when the outcome is normal
	/// for the machine, Warning with the fix when a machine set up for SWFS cannot use it
	/// </summary>
	private void LogVfsDecision(LoreVfsDecision decision)
	{
		string requested = String.IsNullOrEmpty(decision.RequestedValue) ? "none" : decision.RequestedValue;
		string detail = String.IsNullOrEmpty(decision.Detail) ? String.Empty : $" ({decision.Detail})";
		if (decision.IsExpected)
		{
			_logger.LogInformation("Lore VFS: requested={Requested} effective={Effective} reason={Reason}{Detail}",
				requested, FormatMode(decision.Effective), decision.Reason, detail);
		}
		else
		{
			_logger.LogWarning("Lore VFS: requested={Requested} effective={Effective} reason={Reason}{Detail}. Materializing as files on disk instead. {Remediation}",
				requested, FormatMode(decision.Effective), decision.Reason, detail, decision.Remediation ?? String.Empty);
		}
	}

	private static string FormatMode(LoreVfsMode mode)
		=> mode == LoreVfsMode.Swfs ? "swfs" : "none";

	private static void SetVfsSpanAttributes(TelemetrySpan span, LoreVfsDecision decision)
	{
		span.SetAttribute("horde.lore.vfs.requested", decision.RequestedValue ?? "none");
		span.SetAttribute("horde.lore.vfs.effective", FormatMode(decision.Effective));
		span.SetAttribute("horde.lore.vfs.reason", decision.Reason.ToString());
		if (decision.MountCount is int mountCount)
		{
			span.SetAttribute("horde.lore.vfs.mount_count", mountCount);
		}
	}

	/// <summary>
	/// Replaces this workspace's SWFS instance with a fresh one at the given revision
	/// </summary>
	/// <returns>Null on success; otherwise why the sync should fall back to files on disk</returns>
	private async Task<(LoreVfsReason Reason, string? Detail)?> SyncSwfsAsync(LoreCli cli, string cliRevision, LoreVfsDecision decision, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(SyncSwfsAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope($"Creating SWFS instance at revision {cliRevision}...");
		Stopwatch timer = Stopwatch.StartNew();

		// The driver holds a fixed number of mounts machine-wide. This workspace's own instance is
		// released below, so it does not count against the new one.
		int mountsInUse = (decision.MountCount ?? 0) - (_holdsSwfsInstance == true ? 1 : 0);
		if (mountsInUse >= LoreVfsPreflight.MountLimit)
		{
			return (LoreVfsReason.MountLimitReached, $"{decision.MountCount} of {LoreVfsPreflight.MountLimit} mounts in use");
		}

		if (_holdsSwfsInstance == true || Directory.Exists(_vfsDir.FullName))
		{
			if (!await ReleaseSwfsInstanceAsync(cli, cancellationToken))
			{
				return (LoreVfsReason.TeardownFailed, _vfsDir.FullName);
			}
		}

		string repoUrl = GetRepositoryUrl();

		// Record the instance before creating it, so an interrupted clone still leaves a marker
		// for the next sync or conform to release. Without the guard file, a conform run by another
		// driver would delete the mount as ordinary files, so no instance is created without it.
		if (!SetSwfsInstanceMarker(true))
		{
			SetSwfsInstanceMarker(false);
			return (LoreVfsReason.CloneFailed, $"could not write {IOrphanedWorkspaceHandler.GuardFileName}");
		}
		await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);

		// The shared store is implied by --vfs; only its location is passed through. No view: a
		// workspace with view entries never reaches here (see LoreVfsReason.ViewNotSupported).
		List<string> args = new List<string>
		{
			"repository",
			"clone",
			repoUrl,
			QuoteArgument(_vfsDir.FullName),
			"--revision", cliRevision,
			"--vfs", "swfs"
		};
		if (!String.IsNullOrEmpty(_options.SharedStorePath))
		{
			args.Add("--shared-store-path");
			args.Add(QuoteArgument(_options.SharedStorePath));
		}

		// Run from the metadata directory: the mount point must not be the working directory
		int exitCode = await ExecuteLoreAsync(cli, String.Join(" ", args), _metadataDir.FullName, cancellationToken);
		span.SetAttribute("horde.lore.vfs.clone_exit_code", exitCode);
		if (exitCode != 0)
		{
			if (Directory.Exists(_vfsDir.FullName))
			{
				_logger.LogWarning("SWFS clone failed with exit code {ExitCode}; releasing the partial instance", exitCode);
				await ReleaseSwfsInstanceAsync(cli, cancellationToken);
			}
			else
			{
				_logger.LogWarning("SWFS clone failed with exit code {ExitCode} and created nothing at {Path}", exitCode, _vfsDir.FullName);
				SetSwfsInstanceMarker(false);
			}
			await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);
			return (LoreVfsReason.CloneFailed, $"exit code {exitCode}");
		}

		_logger.LogInformation("Created SWFS instance at {Path} ({Elapsed:0.0}s)", _vfsDir.FullName, timer.Elapsed.TotalSeconds);
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
		return null;
	}

	/// <summary>
	/// Releases this workspace's SWFS instance: unmounts it, deregisters it from the shared store and
	/// deletes its write cache. The only safe way to remove an SWFS workspace - deleting the mounted
	/// directory does not release the instance, and the Lore service remounts it at its next start.
	/// Never throws for an operational failure: the result says whether anything is left behind.
	/// </summary>
	/// <returns>True when nothing is left for the next clone to collide with</returns>
	private async Task<bool> ReleaseSwfsInstanceAsync(LoreCli cli, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(ReleaseSwfsInstanceAsync)}");
		Stopwatch timer = Stopwatch.StartNew();
		_releaseAttempted = true;

		if (!Directory.Exists(_vfsDir.FullName))
		{
			// Nothing at the path for the CLI to resolve. Lore may still list the instance; the next
			// clone reports that if so, and falls back to files on disk.
			_logger.LogWarning("State records an SWFS instance at {Path}, but the directory is gone; clearing the record. If 'lore repository instance list' still shows the instance, release it on the agent: stop the Lore service, delete its data under <global data>/external/<instance>, then run 'lore repository instance prune'.", _vfsDir.FullName);
			SetSwfsInstanceMarker(false);
			await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);
			return true;
		}

		_logger.LogInformation("Releasing SWFS instance at {Path}", _vfsDir.FullName);

		// Run from the metadata directory: Lore refuses to delete an instance from inside it
		int exitCode;
		try
		{
			exitCode = await ExecuteLoreAsync(cli, $"repository instance delete --repository {QuoteArgument(_vfsDir.FullName)}", _metadataDir.FullName, cancellationToken, timeout: ReleaseTimeout);
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogWarning(ex, "Could not run the Lore CLI to release the SWFS instance at {Path}: {Message}", _vfsDir.FullName, ex.Message);
			exitCode = -1;
		}
		span.SetAttribute("horde.lore.vfs.release_exit_code", exitCode);

		if (exitCode != 0)
		{
			// Lore answers RepositoryNotFound when nothing at the path is an instance it knows: a leftover
			// mount point, or an instance it deregistered and unmounted before failing to delete its files.
			// Only then is an empty directory safe to remove. Any other failure - an instance the service
			// holds but is not mounting (its mount manager can fail to start while it keeps serving), or a
			// timeout - may leave a registered instance behind the empty directory, so the record stays.
			if (exitCode == RepositoryNotFoundExitCode && TryDeleteEmptyDirectory(_vfsDir))
			{
				_logger.LogWarning("Releasing the SWFS instance at {Path} found no instance there (exit code {ExitCode}) and the directory was empty; removed it.", _vfsDir.FullName, exitCode);
				SetSwfsInstanceMarker(false);
				await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);
				return true;
			}
			_logger.LogWarning("Could not release the SWFS instance at {Path} (exit code {ExitCode}). The directory is left in place, since deleting a mounted directory does not release it; the instance keeps a mount slot and its disk until released. If 'lore service status' reports mount errors, the service is running without its mounts and must be restarted.", _vfsDir.FullName, exitCode);
			return false;
		}

		SetSwfsInstanceMarker(false);
		TryDeleteEmptyDirectory(_vfsDir);

		// Persist at once: a later failure in this sync must not leave a record of an instance that is gone
		await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);
		_logger.LogInformation("Released SWFS instance at {Path} ({Elapsed:0.0}s)", _vfsDir.FullName, timer.Elapsed.TotalSeconds);
		return true;
	}

	/// <summary>
	/// Path of the guard file conform honours whichever driver runs it
	/// </summary>
	private string GuardFilePath => Path.Join(_metadataDir.FullName, IOrphanedWorkspaceHandler.GuardFileName);

	/// <summary>
	/// Records whether SyncVfs holds an SWFS instance: in memory for the next state save, and as the
	/// driver-agnostic guard file conform honours whichever driver runs it. The guard file names the
	/// one entry an ordinary delete must not touch, so a conform that cannot release the instance can
	/// still reclaim everything else in the workspace directory.
	/// </summary>
	/// <returns>Whether the guard file now matches</returns>
	private bool SetSwfsInstanceMarker(bool holdsInstance)
	{
		_holdsSwfsInstance = holdsInstance;
		string guardFile = GuardFilePath;
		try
		{
			if (holdsInstance)
			{
				if (!File.Exists(guardFile))
				{
					Directory.CreateDirectory(_metadataDir.FullName);
					File.WriteAllText(guardFile,
						$"# {VfsSyncDirName} holds a Lore SWFS instance. Deleting it does not release it: release it with{Environment.NewLine}" +
						$"# 'lore --repository <{VfsSyncDirName}> repository instance delete' through the Lore service, or let a conform run by LoreDriver do so.{Environment.NewLine}" +
						$"# Entries an ordinary delete must not touch, one per line:{Environment.NewLine}" +
						$"{VfsSyncDirName}{Environment.NewLine}");
				}
			}
			else if (File.Exists(guardFile))
			{
				File.Delete(guardFile);
			}
			return true;
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			_logger.LogWarning(ex, "Could not update {GuardFile}: {Message}", guardFile, ex.Message);
			return false;
		}
	}

	/// <summary>
	/// Releases an SWFS instance this workspace holds but is not materializing through this sync,
	/// such as after the workspace type dropped vfs=swfs. Never fails the sync: an instance that
	/// cannot be released is left in place and reported.
	/// </summary>
	private async Task TryReleaseStaleSwfsInstanceAsync(LoreVfsDecision decision, CancellationToken cancellationToken)
	{
		try
		{
			string? serviceBinary = decision.ServiceBinaryPath;
			if (serviceBinary == null)
			{
				// Reuse what the preflight learned about the service rather than asking a wedged one again
				LoreVfsDecision service = decision;
				if (!decision.ServiceWasChecked)
				{
					LoreVfsDecision requiresService = new LoreVfsDecision(null, LoreVfsMode.Swfs, LoreVfsMode.Swfs, LoreVfsReason.Enabled);
					service = await _preflight.EvaluateServiceAsync(requiresService, _options.GetLoreExecutable(), _logger, cancellationToken);
				}
				if (service.ServiceBinaryPath == null)
				{
					_logger.LogWarning("This workspace still holds an SWFS instance at {Path} but cannot release it: {Reason}. It keeps a mount slot and its disk until a lease with a reachable Lore service releases it. {Remediation}",
						_vfsDir.FullName, service.Reason, service.Remediation ?? String.Empty);
					return;
				}
				serviceBinary = service.ServiceBinaryPath;
			}
			await ReleaseSwfsInstanceAsync(new LoreCli(serviceBinary, UseService: true), cancellationToken);
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogWarning(ex, "Failed to release the SWFS instance at {Path}: {Message}", _vfsDir.FullName, ex.Message);
		}
	}

	/// <summary>
	/// Copies messages the Lore service buffered (such as SWFS reads it could not complete) into the job log
	/// </summary>
	private async Task DrainServiceMessagesAsync(LoreCli cli, CancellationToken cancellationToken)
	{
		try
		{
			await _preflight.DrainServiceMessagesAsync(cli.Executable, _logger, cancellationToken);
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogInformation(ex, "Could not read Lore service messages: {Message}", ex.Message);
		}
	}

	/// <summary>
	/// Removes the files-on-disk workspace a fallback left behind, once the workspace syncs through SWFS again
	/// </summary>
	private void DeleteStalePlainWorkspace()
	{
		if (!Directory.Exists(_plainDir.FullName))
		{
			return;
		}
		try
		{
			_logger.LogInformation("Removing files-on-disk workspace at {Path}, left by an earlier fallback, to reclaim disk", _plainDir.FullName);
			ForceDeletePlainWorkspace();
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "Failed to remove the files-on-disk workspace at {Path}: {Message}", _plainDir.FullName, ex.Message);
		}
	}

	private bool TryDeleteEmptyDirectory(DirectoryReference dir)
	{
		try
		{
			if (Directory.Exists(dir.FullName) && !Directory.EnumerateFileSystemEntries(dir.FullName).Any())
			{
				Directory.Delete(dir.FullName, recursive: false);
				return true;
			}
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			_logger.LogDebug(ex, "Could not remove {Path}", dir.FullName);
		}
		return !Directory.Exists(dir.FullName);
	}

	/// <summary>
	/// Deletes the files-on-disk workspace directory and all contents using parallel file deletion, matching PerforceMaterializer pattern.
	/// Never used on the SWFS directory: see <see cref="ReleaseSwfsInstanceAsync"/>.
	/// </summary>
	private void ForceDeletePlainWorkspace()
	{
		if (!Directory.Exists(_plainDir.FullName))
		{
			return;
		}

		Parallel.ForEach(
			DirectoryReference.EnumerateFiles(_plainDir, "*", SearchOption.AllDirectories),
			new ParallelOptions { MaxDegreeOfParallelism = _options.MaxFileConcurrency },
			f => FileUtils.ForceDeleteFile(f, usePosixFallback: true, _logger));
		FileUtils.ForceDeleteDirectory(_plainDir, usePosixFallback: true, _logger);
	}

	/// <summary>
	/// Computes a SHA256 hash of the view entries to detect changes between syncs
	/// </summary>
	internal static string ComputeViewHash(IList<string> viewEntries)
	{
		if (viewEntries.Count == 0)
		{
			return String.Empty;
		}

		byte[] bytes = SHA256.HashData(Encoding.UTF8.GetBytes(String.Join("\n", viewEntries)));
		return Convert.ToHexString(bytes);
	}

	/// <summary>
	/// Checks if the files-on-disk workspace directory contains a valid Lore repository
	/// </summary>
	internal async Task<bool> IsValidLoreRepositoryAsync(CancellationToken cancellationToken)
	{
		if (!Directory.Exists(_plainDir.FullName))
		{
			return false;
		}

		// The binary is the authority on whether this is a workspace it can sync. Its metadata
		// layout has renamed across generations (".urc", then ".lore" since 0.8.x), and testing
		// for a directory name couples the driver to one generation - a mismatch silently
		// degrades every sync to a full clean clone. The probe is a local state read; a workspace
		// it rejects gets the clone path, which is also what a failed sync would fall back to.
		try
		{
			int exitCode = await ExecuteLoreAsync(PlainCli, "status --revision-only", _plainDir.FullName, cancellationToken);
			return exitCode == 0;
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogWarning(ex, "Failed to run the Lore CLI to probe workspace validity at {Path}; falling back to the metadata directory check", _plainDir.FullName);
			return HasKnownMetadataDir();
		}
	}

	/// <summary>
	/// Fallback validity check for when the Lore CLI cannot run at all: the CLI's metadata
	/// directory, ".lore" since 0.8.x, ".urc" from older binaries.
	/// </summary>
	internal bool HasKnownMetadataDir()
	{
		return Directory.Exists(Path.Combine(_plainDir.FullName, ".lore"))
			|| Directory.Exists(Path.Combine(_plainDir.FullName, ".urc"));
	}

	/// <summary>
	/// Writes the view mapping to a file for the Lore CLI
	/// </summary>
	private async Task WriteViewFileAsync(CancellationToken cancellationToken)
	{
		IList<string> viewEntries = _options.AgentWorkspace.View;

		if (viewEntries.Count == 0)
		{
			_logger.LogInformation("No view mappings configured, skipping view file creation");

			// Delete existing view file if present
			if (File.Exists(ViewFilePath))
			{
				FileUtils.ForceDeleteFile(new FileReference(ViewFilePath));
			}
			return;
		}

		_logger.LogInformation("Writing {Count} view entries to {Path}", viewEntries.Count, ViewFilePath);

		StringBuilder sb = new StringBuilder();
		sb.AppendLine("# Lore View File");
		sb.AppendLine("# Generated by Horde LoreMaterializer");
		sb.AppendLine("# Lines without '!' prefix = exclusions (paths to skip)");
		sb.AppendLine("# Lines with '!' prefix = inclusions (re-include previously excluded)");
		sb.AppendLine();

		foreach (string entry in viewEntries)
		{
			sb.AppendLine(entry);
		}

		Directory.CreateDirectory(_metadataDir.FullName);
		string tempViewFile = ViewFilePath + ".tmp";
		await File.WriteAllTextAsync(tempViewFile, sb.ToString(), cancellationToken);
		File.Move(tempViewFile, ViewFilePath, overwrite: true);
	}

	/// <summary>
	/// Redacts sensitive arguments from command line for logging
	/// </summary>
	internal static string RedactArguments(string arguments)
	{
		// Redact --token (and legacy --api-key) values
		return s_tokenRedactRegex.Replace(arguments, "$1[REDACTED]");
	}

	/// <summary>
	/// Environment for a Lore CLI process: the driver's own, with LORE_USE_SERVICE pinned for the mode.
	/// A non-null environment replaces the child's whole environment, so this starts from the current one.
	/// </summary>
	internal static Dictionary<string, string> GetCliEnvironment(LoreCli cli)
	{
		Dictionary<string, string> environment = ManagedProcess.GetCurrentEnvVars();
		if (cli.UseService)
		{
			foreach ((string key, string value) in GetRelayEnvironment())
			{
				environment[key] = value;
			}
		}
		else
		{
			environment["LORE_USE_SERVICE"] = "0";
		}
		return environment;
	}

	/// <summary>
	/// Executable named to Lore as the service to start, which never exists
	/// </summary>
	internal static string NoServiceExecutable { get; } = Path.Combine(AppContext.BaseDirectory, "lore-service-must-already-be-running");

	/// <summary>
	/// Environment for a command that relays to the Lore service. A relayed command whose service is
	/// gone starts one from the executable the environment or global config names; started from here
	/// it would join this process's job object and be killed when the command's process group closes,
	/// tearing its mounts down. Naming an executable that does not exist makes the command fail
	/// instead (Lore's own test harness does the same). A blank value would not: Lore reads it as
	/// unset and falls back to the config.
	/// </summary>
	internal static IReadOnlyDictionary<string, string> GetRelayEnvironment()
		=> new Dictionary<string, string>
		{
			["LORE_USE_SERVICE"] = "1",
			["LORE_SERVICE_EXECUTABLE"] = NoServiceExecutable,
		};

	/// <summary>
	/// Quotes a command-line argument that contains whitespace, doubling a trailing backslash so the
	/// Windows argument parser does not read it as escaping the closing quote
	/// </summary>
	internal static string QuoteArgument(string argument)
	{
		if (argument.Length > 0 && !argument.Any(Char.IsWhiteSpace))
		{
			return argument;
		}
		int trailingBackslashes = argument.Length - argument.TrimEnd('\\').Length;
		return $"\"{argument}{new string('\\', trailingBackslashes)}\"";
	}

	/// <summary>
	/// Executes the Lore CLI and returns the exit code
	/// </summary>
	/// <param name="cli">CLI to run</param>
	/// <param name="arguments">Command and its arguments; global options are appended</param>
	/// <param name="workingDirectory">Working directory for the process</param>
	/// <param name="cancellationToken">Cancellation token</param>
	/// <param name="extraEnvironment">Variables to add, such as a token that must not appear in arguments</param>
	/// <param name="timeout">How long the command may run; on expiry it is killed and the result is -1</param>
	/// <param name="output">Receives the command's raw output instead of it being logged, for commands that print machine-readable output</param>
	private async Task<int> ExecuteLoreAsync(
		LoreCli cli,
		string arguments,
		string? workingDirectory,
		CancellationToken cancellationToken,
		IReadOnlyDictionary<string, string>? extraEnvironment = null,
		TimeSpan? timeout = null,
		StringBuilder? output = null)
	{
		string executable = cli.Executable;
		Dictionary<string, string> environmentVariables = GetCliEnvironment(cli);
		if (extraEnvironment != null)
		{
			foreach ((string key, string value) in extraEnvironment)
			{
				environmentVariables[key] = value;
			}
		}

		using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		if (timeout is TimeSpan limit)
		{
			timeoutSource.CancelAfter(limit);
		}
		try
		{
			return await ExecuteLoreCoreAsync(executable, arguments, workingDirectory, environmentVariables, cli.UseService, timeoutSource.Token, output);
		}
		catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested && timeout != null)
		{
			_logger.LogWarning("Lore command did not finish within {Timeout}; stopped it: {Executable} {Arguments}", timeout, executable, RedactArguments(arguments));
			return -1;
		}
	}

	/// <summary>
	/// Test seam: called with the arguments of every lore command before it runs
	/// </summary>
	internal Action<string>? OnCommand { get; set; }

	private async Task<int> ExecuteLoreCoreAsync(string executable, string arguments, string? workingDirectory, Dictionary<string, string> environmentVariables, bool useService, CancellationToken cancellationToken, StringBuilder? output = null)
	{

		// Every invocation carries the global options (interactivity guards, parallelism caps)
		arguments = $"{arguments} {_options.GetGlobalCliArguments()}";
		OnCommand?.Invoke(arguments);

		// Redact sensitive arguments (API keys) before logging
		_logger.LogInformation("Executing: {Executable} {Arguments}{Relay}", executable, RedactArguments(arguments), useService ? " (through the Lore service)" : String.Empty);

		using ManagedProcessGroup processGroup = new ManagedProcessGroup();
		using ManagedProcess process = new ManagedProcess(
			processGroup,
			executable,
			arguments,
			workingDirectory,
			environmentVariables,
			ProcessPriorityClass.Normal);

		// Capture and log output, filtering repetitive progress lines
		string? lastProgressLine = null;
		// A stateful decoder joins a multi-byte character split across two buffers
		Decoder outputDecoder = Encoding.UTF8.GetDecoder();
		await process.CopyToAsync((buffer, offset, length) =>
		{
			// Captured output is machine-readable and the caller reports on it, so it is not logged
			if (output != null)
			{
				char[] chars = new char[outputDecoder.GetCharCount(buffer, offset, length, flush: false)];
				int count = outputDecoder.GetChars(buffer, offset, length, chars, 0, flush: false);
				output.Append(chars, 0, count);
				return;
			}

			string text = Encoding.UTF8.GetString(buffer, offset, length).Trim();

			// Skip empty lines
			if (String.IsNullOrEmpty(text))
			{
				return;
			}

			// Handle multiple lines in buffer (split by \r or \n)
			string[] lines = text.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
			foreach (string line in lines)
			{
				string trimmedLine = line.Trim();
				if (String.IsNullOrEmpty(trimmedLine))
				{
					continue;
				}

				// Filter repetitive progress lines (Lore uses \r to update in place)
				// Only log progress when it changes
				if (s_progressLineRegex.IsMatch(trimmedLine))
				{
					if (trimmedLine != lastProgressLine)
					{
						lastProgressLine = trimmedLine;
						_logger.LogInformation("{Output}", trimmedLine);
					}
				}
				else
				{
					_logger.LogInformation("{Output}", trimmedLine);
				}
			}
		}, 4096, cancellationToken);

		await process.WaitForExitAsync(cancellationToken);

		// Exit code 2 is the CLI's argument-parse failure: the driver passed a flag this lore
		// binary does not have. That is a driver/CLI version mismatch (a Horde bug), not an
		// operational failure, and must not hide behind a fallback path.
		if (process.ExitCode == 2 && useService)
		{
			// The service's own binary lacks a flag: SWFS falls back to files on disk, so this is not a job error
			_logger.LogWarning("The Lore service's executable rejected the command line (exit code 2) - its version lacks a flag the driver passes: {Executable} {Arguments}", executable, RedactArguments(arguments));
		}
		else if (process.ExitCode == 2)
		{
			_logger.LogError("Lore rejected the command line (exit code 2) - driver/CLI flag mismatch: {Executable} {Arguments}", executable, RedactArguments(arguments));
		}
		else
		{
			_logger.LogInformation("Lore exited with code {ExitCode}", process.ExitCode);
		}
		return process.ExitCode;
	}

	/// <summary>
	/// Logs the Lore version to help with debugging and tracking which version is being used
	/// </summary>
	private async Task LogLoreVersionAsync(string executable, CancellationToken cancellationToken)
	{
		string? resolvedPath = executable;
		if (!Path.IsPathRooted(executable))
		{
			// Resolve PATH-based executable to full path for logging
			string? pathDir = Environment.GetEnvironmentVariable("PATH")?.Split(Path.PathSeparator)
				.Select(dir => Path.Combine(dir, OperatingSystem.IsWindows() ? $"{executable}.exe" : executable))
				.FirstOrDefault(File.Exists);
			resolvedPath = pathDir ?? executable;
		}
		_logger.LogInformation("Lore executable path: {Executable} (resolved: {ResolvedPath})", executable, resolvedPath);

		// Ensure execute permission on Unix - MSBuild copy tasks don't preserve file permissions
		if (!OperatingSystem.IsWindows() && Path.IsPathRooted(executable))
		{
			try
			{
				UnixFileMode mode = File.GetUnixFileMode(executable);
				if ((mode & UnixFileMode.UserExecute) == 0)
				{
					UnixFileMode newMode = mode | UnixFileMode.UserExecute | UnixFileMode.GroupExecute | UnixFileMode.OtherExecute;
					_logger.LogInformation("Lore binary at {Path} is missing execute permission ({OldMode}), adding +x ({NewMode})", executable, mode, newMode);
					File.SetUnixFileMode(executable, newMode);
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to check/set execute permission on {Path}", executable);
			}
		}

		try
		{
			using ManagedProcessGroup processGroup = new ManagedProcessGroup();
			using ManagedProcess process = new ManagedProcess(
				processGroup,
				executable,
				"--version",
				null,  // working directory
				null,  // environment
				ProcessPriorityClass.Normal);

			StringBuilder versionOutput = new StringBuilder();
			await process.CopyToAsync((buffer, offset, length) =>
			{
				string text = Encoding.UTF8.GetString(buffer, offset, length).Trim();
				if (!String.IsNullOrEmpty(text))
				{
					versionOutput.Append(text);
				}
			}, 4096, cancellationToken);

			await process.WaitForExitAsync(cancellationToken);

			if (process.ExitCode == 0 && versionOutput.Length > 0)
			{
				_logger.LogInformation("Lore version: {Version}", versionOutput.ToString().Trim());
			}
			else
			{
				_logger.LogWarning("Failed to get Lore version (exit code: {ExitCode})", process.ExitCode);
			}
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "Failed to get Lore version");
		}
	}

	/// <summary>
	/// Authenticates with the Lore server
	/// </summary>
	private async Task LoginAsync(LoreCli cli, CancellationToken cancellationToken)
	{
		// Credentials are forwarded via RpcAgentWorkspace fields
		// ServerAndPort = Lore server URL
		// Ticket = API key
		string? serverUrl = _options.AgentWorkspace.ServerAndPort;
		string? apiKey = _options.AgentWorkspace.Ticket;

		if (String.IsNullOrEmpty(serverUrl) || String.IsNullOrEmpty(apiKey))
		{
			_logger.LogWarning("Lore server URL or API key not configured, skipping login");
			return;
		}

		// Server address as the Lore CLI expects it: a host name, or a lore:// or lores:// URL kept whole
		string normalizedUrl = GetCliServerAddress(serverUrl);

		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(LoginAsync)}");

		if (cli.UseService)
		{
			// No shell: the service's executable may live under a path cmd /c mis-quotes. Lore reads the
			// token from LORE_TOKEN when --token is omitted, so it stays out of the process arguments.
			Dictionary<string, string> tokenEnvironment = new Dictionary<string, string> { ["LORE_TOKEN"] = apiKey };
			int serviceExitCode = await ExecuteLoreAsync(cli, $"login --debug {normalizedUrl} --token-type api-key --no-browser", null, cancellationToken, tokenEnvironment);
			if (serviceExitCode != 0)
			{
				throw new WorkspaceMaterializationException($"Lore login through the service failed with exit code {serviceExitCode}");
			}
			return;
		}

		// Pass API key via environment variable to avoid exposure in process arguments
		Dictionary<string, string> envVars = GetCliEnvironment(cli);
		envVars["LORE_API_KEY"] = apiKey;

		// --non-interactive guards the lease: an interactive prompt would hang until the
		// lease timeout kills the driver.
		string shellArgs;
		string executable = cli.Executable;
		if (OperatingSystem.IsWindows())
		{
			shellArgs = $"\"{executable}\" login --debug {normalizedUrl} --token-type api-key --token %LORE_API_KEY% --no-browser --non-interactive";
		}
		else
		{
			// Entire command must be in one pair of single quotes so ManagedProcess
			// (which converts ' to " on Unix) passes it as a single arg to sh -c.
			// The shell then expands $LORE_API_KEY from the environment.
			shellArgs = $"'{executable} login --debug {normalizedUrl} --token-type api-key --token $LORE_API_KEY --no-browser --non-interactive'";
		}

		string shell;
		string shellFlag;
		if (OperatingSystem.IsWindows())
		{
			shell = "cmd";
			shellFlag = "/c";
		}
		else
		{
			shell = "/bin/sh";
			shellFlag = "-c";
		}

		string arguments = $"{shellFlag} {shellArgs}";

		_logger.LogInformation("Executing: {Shell} {ShellFlag} {Executable} login --debug {Url} --token-type api-key --token [REDACTED] --no-browser --non-interactive", shell, shellFlag, executable, normalizedUrl);

		using ManagedProcessGroup processGroup = new ManagedProcessGroup();
		using ManagedProcess process = new ManagedProcess(
			processGroup,
			shell,
			arguments,
			null,
			envVars,
			ProcessPriorityClass.Normal);

		await process.CopyToAsync((buffer, offset, length) =>
		{
			string text = Encoding.UTF8.GetString(buffer, offset, length).Trim();
			if (!String.IsNullOrEmpty(text))
			{
				_logger.LogInformation("{Output}", text);
			}
		}, 4096, cancellationToken);

		await process.WaitForExitAsync(cancellationToken);

		int exitCode = process.ExitCode;
		if (exitCode != 0)
		{
			throw new WorkspaceMaterializationException($"Lore login failed with exit code {exitCode}");
		}
	}

	/// <summary>
	/// Normalizes a server URL for Lore CLI by stripping protocol and port.
	/// Lore CLI expects just the hostname (e.g., "lore.example.com").
	/// </summary>
	internal static string NormalizeServerUrl(string serverUrl)
	{
		// Try to parse as URI to extract host
		if (Uri.TryCreate(serverUrl, UriKind.Absolute, out Uri? uri))
		{
			return uri.Host;
		}

		// Fallback: manual parsing for URLs without scheme
		string result = serverUrl;

		// Strip common protocol prefixes
		foreach (string prefix in new[] { "https://", "http://", "grpc://", "grpcs://" })
		{
			if (result.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
			{
				result = result.Substring(prefix.Length);
				break;
			}
		}

		// Strip port (everything after colon)
		int colonIndex = result.IndexOf(':', StringComparison.Ordinal);
		if (colonIndex > 0)
		{
			result = result.Substring(0, colonIndex);
		}

		// Strip trailing slash and path
		int slashIndex = result.IndexOf('/', StringComparison.Ordinal);
		if (slashIndex > 0)
		{
			result = result.Substring(0, slashIndex);
		}

		return result;
	}

	/// <summary>
	/// Gets the server address the Lore CLI receives. A lore:// or lores:// URL is kept whole (scheme,
	/// host and port; the path is dropped), so the CLI uses that scheme and port. Anything else goes
	/// through <see cref="NormalizeServerUrl"/>: a host name, which the CLI expands to lores://host:41337.
	/// </summary>
	internal static string GetCliServerAddress(string serverUrl)
	{
		if (Uri.TryCreate(serverUrl, UriKind.Absolute, out Uri? uri) && (uri.Scheme == "lore" || uri.Scheme == "lores"))
		{
			return uri.GetLeftPart(UriPartial.Authority);
		}
		return NormalizeServerUrl(serverUrl);
	}

	/// <summary>
	/// Selects the revision argument for the Lore CLI. The shipped CLI resolves
	/// "branch@N" (revision numbers are per-branch), "branch@HEAD" (branch head) and raw
	/// hash signatures, which may live on any branch - syncing to one fetches it and moves
	/// the workspace branch accordingly.
	/// </summary>
	/// <remarks>
	/// A signature is the preferred form and the one the server now sends: it is content-addressed,
	/// so it names exactly one commit regardless of branch.
	///
	/// A numeric revision resolves against <paramref name="branch"/>, and revision numbers are only
	/// unique per branch - so a number paired with the wrong branch materializes the wrong commit
	/// silently. It is still accepted, and deliberately does NOT throw: a job created before the
	/// server's commit identity moved to the signature carries a numeric RevisionHash, and throwing
	/// would turn every replay of one into a hard lease failure. The caller logs a warning naming
	/// the branch the number is being resolved against.
	/// </remarks>
	/// <param name="changeNum">Change number passed to <see cref="SyncAsync"/>; may be
	/// <see cref="IWorkspaceMaterializer.LatestChangeNumber"/> to sync the branch head (conform)</param>
	/// <param name="revisionHash">Revision from the workspace message: a hash, a numeric revision number, or empty</param>
	/// <param name="branch">Branch to resolve numeric revisions and HEAD against; null falls back to "main"</param>
	internal static string GetCliRevision(int changeNum, string? revisionHash, string? branch)
	{
		string branchName = String.IsNullOrEmpty(branch) ? "main" : branch;
		if (changeNum == IWorkspaceMaterializer.LatestChangeNumber)
		{
			return $"{branchName}@HEAD";
		}
		if (!String.IsNullOrEmpty(revisionHash))
		{
			if (UInt64.TryParse(revisionHash, out _))
			{
				return $"{branchName}@{revisionHash}";
			}
			return revisionHash;
		}
		if (changeNum > 0)
		{
			return $"{branchName}@{changeNum}";
		}
		throw new WorkspaceMaterializationException("RevisionHash is required for Lore workspaces");
	}

	private async Task CloneWithRevisionAsync(LoreCli cli, string cliRevision, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(CloneWithRevisionAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope($"Cloning at revision {cliRevision}...");
		Stopwatch timer = Stopwatch.StartNew();

		string repoUrl = GetRepositoryUrl();

		List<string> args = new List<string>
		{
			"repository",
			"clone",
			repoUrl,
			_plainDir.FullName,
			"--revision", cliRevision
		};

		// Add view file if it exists
		if (File.Exists(ViewFilePath))
		{
			args.Add("--view");
			args.Add(ViewFilePath);
		}

		// Back the clone with the machine-wide shared immutable store: content survives
		// workspace wipes and is shared across workspaces, so the clone fallback stops
		// costing a full re-download.
		if (_options.UseSharedStore)
		{
			args.Add("--use-shared-store");
			if (!String.IsNullOrEmpty(_options.SharedStorePath))
			{
				args.Add("--shared-store-path");
				args.Add(_options.SharedStorePath);
			}
		}

		string arguments = String.Join(" ", args);

		// No recovery attempted on failure - workspace may be in inconsistent state after cleanup
		int exitCode = await ExecuteLoreAsync(cli, arguments, _metadataDir.FullName, cancellationToken);
		if (exitCode != 0)
		{
			throw new WorkspaceMaterializationException($"Lore clone failed with exit code {exitCode}");
		}

		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
	}

	/// <summary>
	/// Builds the repository URL the CLI clones from: the Lore server host (ServerAndPort, when
	/// Method names Lore) and the repository name the server appends to the Method query string
	/// </summary>
	private string GetRepositoryUrl()
	{
		string serverUrl = GetCliServerAddress(_options.AgentWorkspace.ServerAndPort ?? String.Empty);

		if (String.IsNullOrEmpty(_options.Repository))
		{
			throw new WorkspaceMaterializationException("Repository name is required for Lore workspaces. Ensure 'repositoryName' is set in the stream config.");
		}

		return $"{serverUrl}/{_options.Repository}";
	}

	/// <summary>
	/// A sync touches only the files that differ between the recorded and the target revision; a reset sync (--reset)
	/// also walks the tree and restores every tracked file.
	/// </summary>
	internal static string GetSyncArguments(string cliRevision, bool reset)
	{
		// - a hash revision may live on any branch; sync fetches it and moves the workspace branch
		// - --force skips conflict verification
		return reset ? $"sync {cliRevision} --force --reset" : $"sync {cliRevision} --force";
	}

	/// <summary>
	/// Syncs, retries as a reset sync on failure, then clones. Returns whether it cloned.
	/// </summary>
	private async Task<bool> SyncToRevisionAsync(LoreCli cli, string cliRevision, bool reset, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(SyncToRevisionAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope($"Syncing to revision {cliRevision}...");
		Stopwatch timer = Stopwatch.StartNew();

		string step = reset ? "reset-sync" : "sync";
		_logger.LogInformation("Lore {Step} to {Revision}", step, cliRevision);
		int exitCode = await ExecuteLoreAsync(cli, GetSyncArguments(cliRevision, reset), _plainDir.FullName, cancellationToken);

		if (exitCode != 0 && !reset)
		{
			_logger.LogWarning("Lore sync failed with exit code {ExitCode}, retrying as a reset sync", exitCode);
			exitCode = await ExecuteLoreAsync(cli, GetSyncArguments(cliRevision, reset: true), _plainDir.FullName, cancellationToken);
			step = "reset-sync";
		}

		bool cloned = exitCode != 0;
		if (cloned)
		{
			_logger.LogWarning("Lore {Step} failed with exit code {ExitCode}, falling back to full clone", step, exitCode);

			await SetOperationAsync(CloneOperation, cancellationToken);

			using ILoggerProgress cleanStatus = _logger.BeginProgressScope("Cleaning workspace for fresh clone...");
			Stopwatch cleanTimer = Stopwatch.StartNew();
			ForceDeletePlainWorkspace();
			cleanStatus.Progress = $"({cleanTimer.Elapsed.TotalSeconds:0.0}s)";

			Directory.CreateDirectory(_plainDir.FullName);
			await CloneWithRevisionAsync(cli, cliRevision, cancellationToken);
			step = "clone";
		}

		span.SetAttribute("horde.lore.sync_step", step);
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
		return cloned;
	}

	/// <summary>
	/// Puts back the files a previous job left behind, after a sync. If the reset by path fails, a reset sync
	/// repairs the tracked files and the listed files the revision does not hold are deleted, so nothing is left to restore.
	/// </summary>
	private async Task RestoreDirtyFilesAsync(LoreCli cli, string cliRevision, List<WorkspaceFile> dirtyFiles, CancellationToken cancellationToken)
	{
		dirtyFiles = [.. dirtyFiles.Where(x =>
		{
			FileReference file = new FileReference(x.LocalFile);
			return file.IsUnderDirectory(_plainDir) && !IsInMetadataOrNestedRepository(file);
		})];
		if (dirtyFiles.Count == 0)
		{
			return;
		}

		_logger.LogInformation("Restoring {Count} dirty files from a previous job", dirtyFiles.Count);
		int exitCode = await ResetTargetsAsync(cli, dirtyFiles.Select(x => x.LocalFile), cancellationToken);
		if (exitCode == 0)
		{
			return;
		}

		_logger.LogWarning("Lore reset of dirty files failed with exit code {ExitCode}; running a reset sync", exitCode);
		bool cloned = await SyncToRevisionAsync(cli, cliRevision, reset: true, cancellationToken);
		if (!cloned)
		{
			await DeleteUntrackedDirtyFilesAsync(cli, dirtyFiles, cancellationToken);
		}
	}

	/// <summary>
	/// Deletes the listed files that "lore --json file info" reports as not in the revision (untracked or ignored)
	/// </summary>
	private async Task DeleteUntrackedDirtyFilesAsync(LoreCli cli, List<WorkspaceFile> dirtyFiles, CancellationToken cancellationToken)
	{
		Dictionary<string, FileReference> candidates = new Dictionary<string, FileReference>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
		foreach (WorkspaceFile dirtyFile in dirtyFiles)
		{
			FileReference file = new FileReference(dirtyFile.LocalFile);
			if (File.Exists(file.FullName))
			{
				candidates[file.MakeRelativeTo(_plainDir).Replace('\\', '/')] = file;
			}
		}

		if (candidates.Count == 0)
		{
			return;
		}

		StringBuilder output = new StringBuilder();
		LoreFileInfoResult info;
		try
		{
			string targetsFile = await WriteTargetsFileAsync(candidates.Keys, cancellationToken);
			int exitCode = await ExecuteLoreAsync(cli, $"--json file info --targets {QuoteArgument(targetsFile)}", _plainDir.FullName, cancellationToken, output: output);
			info = ParseFileInfo(output.ToString());
			if (exitCode != 0 || info.Status != 0)
			{
				string excerpt = output.ToString().Trim();
				_logger.LogWarning("Lore file info failed with exit code {ExitCode}, status {Status}: {Error}; not deleting {Count} dirty files. Output: {Output}", exitCode, info.Status, info.Error, candidates.Count, excerpt.Length > 300 ? excerpt[..300] : excerpt);
				return;
			}
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogWarning(ex, "Lore file info failed; not deleting {Count} dirty files", candidates.Count);
			return;
		}

		foreach (string relative in info.AddedFiles)
		{
			if (!candidates.TryGetValue(relative, out FileReference? file))
			{
				continue;
			}

			try
			{
				_logger.LogInformation("Deleting {File}: the revision does not track it", relative);
				FileUtils.ForceDeleteFile(file, usePosixFallback: true, _logger);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				_logger.LogWarning(ex, "Failed to delete {File}", relative);
			}
		}
	}

	/// <summary>
	/// The files "lore --json file info" reports as not in the revision, and the status and error of its complete event
	/// </summary>
	internal sealed record LoreFileInfoResult(List<string> AddedFiles, int? Status, string? Error);

	/// <summary>
	/// Reads the output of "lore --json", one JSON object per line. Lines that are not JSON objects are skipped.
	/// </summary>
	internal static LoreFileInfoResult ParseFileInfo(string output)
	{
		List<string> added = [];
		int? status = null;
		string? error = null;
		foreach (string line in output.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries))
		{
			string trimmed = line.Trim();
			if (!trimmed.StartsWith('{'))
			{
				continue;
			}

			try
			{
				using JsonDocument document = JsonDocument.Parse(trimmed);
				JsonElement root = document.RootElement;
				if (!root.TryGetProperty("tagName", out JsonElement tagName) || tagName.ValueKind != JsonValueKind.String
					|| !root.TryGetProperty("data", out JsonElement data) || data.ValueKind != JsonValueKind.Object)
				{
					continue;
				}

				string? tag = tagName.GetString();
				if (tag == "fileInfo")
				{
					if (data.TryGetProperty("path", out JsonElement path) && path.ValueKind == JsonValueKind.String
						&& data.TryGetProperty("isFile", out JsonElement isFile) && isFile.ValueKind == JsonValueKind.True
						&& data.TryGetProperty("flagAdded", out JsonElement flagAdded) && flagAdded.ValueKind == JsonValueKind.True)
					{
						added.Add(path.GetString()!.Replace('\\', '/'));
					}
				}
				else if (tag == "complete")
				{
					if (data.TryGetProperty("status", out JsonElement statusElement) && statusElement.TryGetInt32(out int statusValue))
					{
						status = statusValue;
					}
					if (data.TryGetProperty("error", out JsonElement errorElement) && errorElement.ValueKind == JsonValueKind.Object
						&& errorElement.TryGetProperty("message", out JsonElement message) && message.ValueKind == JsonValueKind.String)
					{
						error = message.GetString();
					}
				}
			}
			catch (JsonException)
			{
			}
		}
		return new LoreFileInfoResult(added, status, error);
	}

	/// <summary>
	/// Whether a file in the workspace is in the CLI's metadata directory or in a nested Lore repository. Resetting
	/// by path would delete a tracked file of a nested repository, so such files are left alone.
	/// </summary>
	private bool IsInMetadataOrNestedRepository(FileReference file)
	{
		for (DirectoryReference? directory = file.Directory; directory != null && !directory.Equals(_plainDir); directory = directory.ParentDirectory)
		{
			if (directory.GetDirectoryName() is ".lore" or ".urc" || Directory.Exists(Path.Join(directory.FullName, ".lore")) || Directory.Exists(Path.Join(directory.FullName, ".urc")))
			{
				return true;
			}
		}
		return false;
	}

	/// <summary>
	/// Writes a targets file for the CLI: one path per line, which the CLI does not trim, so no CRLF
	/// </summary>
	private async Task<string> WriteTargetsFileAsync(IEnumerable<string> paths, CancellationToken cancellationToken)
	{
		Directory.CreateDirectory(_metadataDir.FullName);
		string targetsFile = Path.Join(_metadataDir.FullName, DirtyTargetsFilename);
		await File.WriteAllTextAsync(targetsFile, String.Concat(paths.Select(x => x + "\n")), cancellationToken);
		return targetsFile;
	}

	/// <summary>
	/// Resets the given absolute paths to the recorded revision and deletes any that it does not hold
	/// </summary>
	private async Task<int> ResetTargetsAsync(LoreCli cli, IEnumerable<string> paths, CancellationToken cancellationToken)
	{
		string targetsFile = await WriteTargetsFileAsync(paths, cancellationToken);
		return await ExecuteLoreAsync(cli, $"reset --targets {QuoteArgument(targetsFile)} --purge", _plainDir.FullName, cancellationToken);
	}

	/// <summary>
	/// Workaround for ad-hoc signed Lore binary on macOS. Recreates ThirdParty/DotNet directory tree
	/// so executables are trusted by Gatekeeper. Remove this when Lore is properly signed.
	/// </summary>
	private void RefreshDotNetDirectories()
	{
		// We need to recreate from ThirdParty level - the entire ancestor chain of directories
		// created by Lore is tainted, not just the DotNet directory
		string thirdPartyPath = Path.Combine(_workspaceDir.FullName, "Engine", "Binaries", "ThirdParty");
		string dotNetPath = Path.Combine(thirdPartyPath, "DotNet");

		if (!Directory.Exists(dotNetPath))
		{
			_logger.LogDebug("DotNet directory not found at {Path}, skipping refresh", dotNetPath);
			return;
		}

		_logger.LogInformation("Refreshing ThirdParty/DotNet directories for macOS Gatekeeper compatibility");

		try
		{
			string tempPath = thirdPartyPath + ".refresh_tmp";

			// Move Lore-created ThirdParty to temp location
			if (Directory.Exists(tempPath))
			{
				Directory.Delete(tempPath, recursive: true);
			}
			Directory.Move(thirdPartyPath, tempPath);

			// Create fresh ThirdParty directory (owned by this trusted process)
			Directory.CreateDirectory(thirdPartyPath);

			// For DotNet, we need to do a deep copy to recreate all subdirectories fresh.
			// For other items in ThirdParty, we can just move them (they don't contain executables).
			foreach (string item in Directory.GetFileSystemEntries(tempPath))
			{
				string itemName = Path.GetFileName(item);
				string destPath = Path.Combine(thirdPartyPath, itemName);

				if (itemName.Equals("DotNet", StringComparison.OrdinalIgnoreCase) && Directory.Exists(item))
				{
					// Deep copy DotNet - recreate all directories fresh, copy files
					CopyDirectoryRecursive(item, destPath);
					Directory.Delete(item, recursive: true);
				}
				else
				{
					// Just move other items
					Directory.Move(item, destPath);
				}
			}

			// Clean up temp directory
			Directory.Delete(tempPath, recursive: false);

			_logger.LogInformation("ThirdParty/DotNet directories refreshed successfully");
		}
		catch (Exception ex)
		{
			// Log but don't fail the sync - this is a workaround and the build may still succeed
			_logger.LogWarning(ex, "Failed to refresh DotNet directories for macOS compatibility");
		}
	}

	/// <summary>
	/// Recursively copies directory with fresh directory creation (for macOS Gatekeeper workaround).
	/// </summary>
	private static void CopyDirectoryRecursive(string sourceDir, string destDir)
	{
		Directory.CreateDirectory(destDir);

		foreach (string file in Directory.GetFiles(sourceDir))
		{
			// Skip symlinks to avoid infinite loops
			FileInfo fi = new FileInfo(file);
			if (fi.LinkTarget != null)
			{
				continue;
			}
			string destFile = Path.Combine(destDir, Path.GetFileName(file));
			File.Copy(file, destFile, overwrite: true);
		}

		foreach (string subDir in Directory.GetDirectories(sourceDir))
		{
			// Skip symlinks to avoid infinite loops
			DirectoryInfo di = new DirectoryInfo(subDir);
			if (di.LinkTarget != null)
			{
				continue;
			}
			string destSubDir = Path.Combine(destDir, Path.GetFileName(subDir));
			CopyDirectoryRecursive(subDir, destSubDir);
		}
	}

	// Note: Lore does not support Perforce-style shelving.
	// Preflights use a branch-based approach where the preflight branch is specified via the Stream field.

	/// <inheritdoc/>
	public async Task FinalizeAsync(CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(FinalizeAsync)}");

		_logger.LogInformation("LoreMaterializer.FinalizeAsync");

		if (_lastSyncOptions is { RemoveUntracked: true })
		{
			await CleanAsync(cancellationToken);
		}

		// The job's reads went through the mount; the service buffers any it could not complete
		if (Mode == LoreVfsMode.Swfs && _swfsCli != null)
		{
			await DrainServiceMessagesAsync(_swfsCli, cancellationToken);
		}
	}

	/// <inheritdoc/>
	public async Task<int> PreserveTrackedFilesAsync(HashSet<FileReference> files, ILogger logger, CancellationToken cancellationToken)
	{
		// Nothing can be restored by path in the mount, and the next sync replaces the instance
		if (Mode == LoreVfsMode.Swfs)
		{
			int count = files.Count;
			files.Clear();
			return count;
		}

		List<FileReference> inWorkspace = [];
		List<FileReference> inRepository = [];
		foreach (FileReference file in files.Where(x => x.IsUnderDirectory(_plainDir)))
		{
			(IsInMetadataOrNestedRepository(file) ? inRepository : inWorkspace).Add(file);
		}

		if (inRepository.Count > 0)
		{
			_logger.LogInformation("Leaving {Count} files alone that are inside a nested Lore repository", inRepository.Count);
			files.ExceptWith(inRepository);
		}

		if (inWorkspace.Count == 0)
		{
			return inRepository.Count;
		}

		logger.LogInformation("Restoring {Count} files Horde wrote into the Lore workspace", inWorkspace.Count);
		int exitCode = await ResetTargetsAsync(PlainCli, inWorkspace.Select(x => x.FullName), cancellationToken);
		if (exitCode == 0)
		{
			files.ExceptWith(inWorkspace);
			return inWorkspace.Count + inRepository.Count;
		}

		// The files stay in the set and are deleted; the next sync restores them
		logger.LogWarning("Lore reset of {Count} files failed with exit code {ExitCode}; recording them for the next sync", inWorkspace.Count, exitCode);

		// Without saved state the next sync clones anyway
		State? state = await LoadStateAsync(cancellationToken);
		if (state == null)
		{
			return inRepository.Count;
		}

		HashSet<string> known = state.DirtyFiles.Select(x => x.LocalFile).ToHashSet();
		List<WorkspaceFile> dirtyFiles = new List<WorkspaceFile>(state.DirtyFiles);
		foreach (FileReference file in inWorkspace)
		{
			if (known.Add(file.FullName))
			{
				dirtyFiles.Add(new WorkspaceFile(file.MakeRelativeTo(_plainDir).Replace('\\', '/'), file.FullName));
			}
		}
		await SaveStateAsync(state with { DirtyFiles = dirtyFiles }, cancellationToken);
		return inRepository.Count;
	}

	/// <inheritdoc/>
	public async Task ConformAsync(bool removeUntrackedFiles, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(ConformAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Conforming...");

		_logger.LogInformation("LoreMaterializer.ConformAsync: RemoveUntracked={RemoveUntracked}", removeUntrackedFiles);

		// Sync to the branch head, matching PerforceMaterializer.ConformAsync. A full conform purges first, which
		// restores tracked files and deletes the rest. The sync finishes Clean, so the next job sync is not
		// forced into a clone by a dirty conform state.
		await SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, 0, new SyncOptions { RemoveUntracked = removeUntrackedFiles }, cancellationToken);
	}

	private async Task CleanAsync(CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(CleanAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Cleaning files...");
		Stopwatch timer = Stopwatch.StartNew();

		// This Lore version cannot purge an SWFS working tree reliably; the next sync replaces the
		// instance, which discards everything the job wrote
		if (Mode == LoreVfsMode.Swfs)
		{
			_logger.LogInformation("SWFS workspace: files the job wrote are discarded when the next sync replaces the instance");
			return;
		}

		await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);

		// Use lore reset --purge to remove untracked files while preserving repository metadata
		// This enables incremental sync on the next run. "lore reset" requires a path argument;
		// "." covers the workspace since the process runs from the workspace root.
		if (await IsValidLoreRepositoryAsync(cancellationToken))
		{
			_logger.LogInformation("Removing untracked files from Lore workspace using reset --purge");
			int exitCode = await ExecuteLoreAsync(PlainCli, "reset . --purge", _plainDir.FullName, cancellationToken);

			if (exitCode != 0)
			{
				// If reset fails, fall back to deleting all contents
				_logger.LogWarning("Lore reset --purge failed with exit code {ExitCode}, deleting contents", exitCode);
				ForceDeletePlainWorkspace();
			}
		}
		else if (Directory.Exists(_plainDir.FullName))
		{
			_logger.LogInformation("Removing all files from invalid workspace");
			ForceDeletePlainWorkspace();
		}

		await SaveStateAsync(TransactionStatus.Clean, cancellationToken);
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
	}

	private Task SaveStateAsync(TransactionStatus status, int changelist, int shelvedChangelist, List<WorkspaceFile> dirtyFiles, string? operation, CancellationToken cancellationToken)
	{
		string viewHash = ComputeViewHash(_options.AgentWorkspace.View);
		State state = new(CurrentStateVersion, status, Identifier, _options.AgentWorkspace.Stream, changelist, shelvedChangelist, dirtyFiles, viewHash, SwfsInstanceMarker, (Mode == LoreVfsMode.Swfs) ? FormatMode(Mode) : null, operation);
		return SaveStateAsync(state, cancellationToken);
	}

	/// <summary>
	/// The operation to record when a sync starts, before it is known which one will run
	/// </summary>
	private static string? GetInitialOperation(State? previousState, bool swfs)
	{
		if (swfs || previousState == null || previousState.Vfs != null)
		{
			return CloneOperation;
		}
		return (previousState.Status == TransactionStatus.Dirty) ? previousState.Operation : SyncOperation;
	}

	/// <summary>
	/// Records which operation is running
	/// </summary>
	private async Task SetOperationAsync(string operation, CancellationToken cancellationToken)
	{
		State? state = await LoadStateAsync(cancellationToken);
		if (state != null)
		{
			await SaveStateAsync(state with { Operation = operation }, cancellationToken);
		}
	}

	/// <summary>
	/// The marker to store: set only while an instance is held, and omitted from the file otherwise,
	/// so state with no SWFS history keeps the shape older drivers wrote
	/// </summary>
	private bool? SwfsInstanceMarker => _holdsSwfsInstance == true ? true : null;

	private async Task SaveStateAsync(TransactionStatus status, CancellationToken cancellationToken)
	{
		string viewHash = ComputeViewHash(_options.AgentWorkspace.View);
		State state = await LoadStateAsync(cancellationToken) ?? new State(CurrentStateVersion, status, Identifier, _options.AgentWorkspace.Stream, -1, -1, [], viewHash);
		state = state with { Status = status, ViewHash = viewHash, Operation = (status == TransactionStatus.Clean) ? null : state.Operation };

		// Only overwrite the marker once this instance knows it; a finalize without a sync keeps what is stored
		if (_holdsSwfsInstance.HasValue)
		{
			state = state with { SwfsInstance = SwfsInstanceMarker };
		}
		await SaveStateAsync(state, cancellationToken);
	}

	private async Task SaveStateAsync(State state, CancellationToken cancellationToken)
	{
		try
		{
			Directory.CreateDirectory(_metadataDir.FullName);
			string json = JsonSerializer.Serialize(state, s_jsonOptions);
			await File.WriteAllTextAsync(_stateTempFile, json, cancellationToken);
			File.Move(_stateTempFile, _stateFile, overwrite: true);
		}
		catch (Exception e)
		{
			throw new WorkspaceMaterializationException("Failed to save local workspace state", e);
		}
	}

	private async Task<State?> LoadStateAsync(CancellationToken cancellationToken)
	{
		try
		{
			if (!File.Exists(_stateFile))
			{
				return null;
			}

			string json = await File.ReadAllTextAsync(_stateFile, cancellationToken);
			return JsonSerializer.Deserialize<State>(json, s_jsonOptions);
		}
		catch (Exception e)
		{
			_logger.LogWarning(e, "Failed to load local workspace state");
			return null;
		}
	}

	internal Task<State?> LoadStateForTestAsync(CancellationToken cancellationToken)
	{
		return LoadStateAsync(cancellationToken);
	}

	/// <summary>
	/// Whether a workspace metadata directory may hold an unreleased SWFS instance: its state records
	/// one, it holds the guard file, or it has an SWFS directory at all. Reads the raw JSON, quietly:
	/// conform asks this of every orphaned directory, most of which are not Lore's.
	/// </summary>
	internal static bool RecordsSwfsInstance(DirectoryReference metadataDir)
	{
		if (File.Exists(Path.Join(metadataDir.FullName, IOrphanedWorkspaceHandler.GuardFileName)))
		{
			return true;
		}

		string stateFile = Path.Join(metadataDir.FullName, StateFilename);
		if (!File.Exists(stateFile))
		{
			return Directory.Exists(Path.Join(metadataDir.FullName, VfsSyncDirName));
		}
		if (!File.Exists(stateFile))
		{
			return false;
		}
		try
		{
			using JsonDocument document = JsonDocument.Parse(File.ReadAllText(stateFile));
			return document.RootElement.ValueKind == JsonValueKind.Object
				&& document.RootElement.TryGetProperty(nameof(State.SwfsInstance), out JsonElement marker)
				&& marker.ValueKind == JsonValueKind.True;
		}
		catch (Exception ex) when (ex is JsonException or IOException or UnauthorizedAccessException)
		{
			return false;
		}
	}

	/// <summary>
	/// Releases the SWFS instance of a Lore workspace that conform is about to delete because no
	/// current workspace claims it, such as after the agent changed pool or workspace type
	/// </summary>
	internal static async Task<OrphanedDirectoryAction> ReleaseOrphanedWorkspaceAsync(DirectoryReference metadataDir, Tracer tracer, ILogger logger, LoreVfsPreflight? preflight, CancellationToken cancellationToken)
	{
		if (!RecordsSwfsInstance(metadataDir))
		{
			return OrphanedDirectoryAction.NotHandled;
		}

		RpcAgentWorkspace workspace = new RpcAgentWorkspace { Identifier = metadataDir.GetDirectoryName() };
		LoreMaterializerOptions options = new LoreMaterializerOptions(metadataDir.ParentDirectory!.FullName, workspace);
		using LoreMaterializer materializer = new LoreMaterializer(options, tracer, logger, preflight);
		materializer._holdsSwfsInstance = true;

		LoreVfsDecision requiresService = new LoreVfsDecision(null, LoreVfsMode.Swfs, LoreVfsMode.Swfs, LoreVfsReason.Enabled);
		LoreVfsDecision service = await materializer._preflight.EvaluateServiceAsync(requiresService, options.GetLoreExecutable(), logger, cancellationToken);
		if (service.Effective == LoreVfsMode.Swfs && await materializer.ReleaseSwfsInstanceAsync(new LoreCli(service.ServiceBinaryPath!, UseService: true), cancellationToken))
		{
			return OrphanedDirectoryAction.Released;
		}

		// Not released. Leave it to the guard file, which conform honours by keeping the SWFS directory
		// and deleting everything else - such as a files-on-disk clone from a fallback - so a stranded
		// instance does not also strand the rest of the workspace's disk.
		if (service.Effective != LoreVfsMode.Swfs)
		{
			logger.LogWarning("Cannot release the SWFS instance in {Dir} ({Reason}); deleting a mounted directory does not release it. {Remediation}",
				metadataDir, service.Reason, service.Remediation ?? String.Empty);
		}
		return materializer.SetSwfsInstanceMarker(true) ? OrphanedDirectoryAction.NotHandled : OrphanedDirectoryAction.Keep;
	}
}

/// <summary>
/// Factory for LoreMaterializer
/// </summary>
class LoreMaterializerFactory(IServiceProvider serviceProvider) : IWorkspaceMaterializerFactory, IOrphanedWorkspaceHandler
{
	/// <inheritdoc/>
	public Task<OrphanedDirectoryAction> ReleaseOrphanedDirectoryAsync(DirectoryReference directory, ILogger logger, CancellationToken cancellationToken)
	{
		Tracer tracer = serviceProvider.GetRequiredService<Tracer>();
		return LoreMaterializer.ReleaseOrphanedWorkspaceAsync(directory, tracer, logger, null, cancellationToken);
	}

	/// <inheritdoc/>
	public async Task<IWorkspaceMaterializer?> CreateMaterializerAsync(string name, RpcAgentWorkspace workspaceInfo, DirectoryReference workspaceDir, bool forAutoSdk, CancellationToken cancellationToken)
	{
		if (!name.Equals(LoreMaterializer.TypeName, StringComparison.OrdinalIgnoreCase))
		{
			return null;
		}

		Tracer tracer = serviceProvider.GetRequiredService<Tracer>();

		// Use ManagedWorkspace for AutoSDK (matches PerforceMaterializerFactory pattern)
		if (forAutoSdk)
		{
			ILogger<ManagedWorkspaceMaterializer> mwLogger = serviceProvider.GetRequiredService<ILogger<ManagedWorkspaceMaterializer>>();
			return await ManagedWorkspaceMaterializer.CreateAsync(workspaceInfo, workspaceDir, true, false, tracer, mwLogger, cancellationToken);
		}

		ILogger<LoreMaterializer> logger = serviceProvider.GetRequiredService<ILogger<LoreMaterializer>>();
		LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString(workspaceDir.FullName, workspaceInfo);
		return new LoreMaterializer(options, tracer, logger);
	}
}
