// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Specialized;
using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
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
/// <param name="DirectFileIo">Use direct file I/O instead of memory mapping. Fixes macOS signed executable issues with sparse files on APFS. Defaults to true on macOS.</param>
/// <param name="MaxConnections">Cap on parallel connections during transfers (CLI --max-connections). Null leaves the CLI default. The Lore counterpart of the Perforce syncThreads knob.</param>
/// <param name="FileCountLimit">Cap on files open in parallel (CLI --file-count-limit). Null leaves the CLI default.</param>
/// <param name="FileSizeLimit">Cap on total bytes open in parallel (CLI --file-size-limit). Null leaves the CLI default.</param>
/// <param name="CompressLimit">Cap on parallel compress operations (CLI --compress-limit). Null leaves the CLI default.</param>
/// <param name="UseSharedStore">Back clones with the machine-wide shared immutable store instead of a per-workspace store (CLI --use-shared-store). Content then survives workspace wipes, so the clone fallback stops costing a full re-download.</param>
/// <param name="SharedStorePath">Shared store location override (CLI --shared-store-path). Null uses the system default. Only meaningful with <paramref name="UseSharedStore"/>.</param>
/// <param name="CacheFragments">Cache fragment payloads fetched from remote in the local store (CLI --cache), trading disk for faster re-syncs.</param>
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
	bool DirectFileIo = false,
	int? MaxConnections = null,
	int? FileCountLimit = null,
	long? FileSizeLimit = null,
	int? CompressLimit = null,
	bool UseSharedStore = false,
	string? SharedStorePath = null,
	bool CacheFragments = false)
{
	/// <inheritdoc cref="LoreMaterializerOptions(String, RpcAgentWorkspace, String, IReadOnlyDictionary{String, String}, Int32, Int32, String, String, String, Boolean, Nullable{Int32}, Nullable{Int32}, Nullable{Int64}, Nullable{Int32}, Boolean, String, Boolean)"/>
	public LoreMaterializerOptions(string dirPath, RpcAgentWorkspace agentWorkspace, string? hostName = null, IReadOnlyDictionary<string, string>? envVars = null, int? maxFileConcurrency = null, int? maxFileScanConcurrency = null, string? loreExecutablePath = null, string? repository = null, string? branch = null, bool? directFileIo = null)
		: this(
			  dirPath,
			  agentWorkspace,
			  hostName,
			  envVars,
			  maxFileConcurrency ?? GetDefaultThreadCount(4),
			  maxFileScanConcurrency ?? GetDefaultThreadCount(4),
			  loreExecutablePath,
			  repository,
			  branch,
			  directFileIo ?? OperatingSystem.IsMacOS())  // Default to true on macOS to fix signed executable issues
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
	/// - directIo: Use direct file I/O instead of memory mapping (true/false). Defaults to true on macOS.
	/// - maxConnections, fileCountLimit, fileSizeLimit, compressLimit: transfer parallelism caps,
	///   forwarded as the matching lore global flags. Unset leaves the CLI defaults. These are the
	///   Lore counterparts of the Perforce syncThreads/syncBatch/syncBatchSize knobs.
	/// - useSharedStore (true/false), sharedStorePath: back clones with the machine-wide shared
	///   immutable store, so content survives workspace wipes.
	/// - cache (true/false): cache fragment payloads fetched from remote in the local store,
	///   trading disk for faster re-syncs.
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

		// directIo defaults to true on macOS to fix signed executable issues
		bool? directFileIo = null;
		string? directIoStr = queryParams["directIo"];
		if (!String.IsNullOrEmpty(directIoStr))
		{
			directFileIo = ParseBoolValue(directIoStr);
		}

		LoreMaterializerOptions options = new LoreMaterializerOptions(dirPath, agentWorkspace, repository: queryParams["repository"], branch: queryParams["branch"], directFileIo: directFileIo);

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

		return options;
	}

	static bool ParseBoolValue(string value)
		=> value.Equals("true", StringComparison.OrdinalIgnoreCase) || value.Equals("1", StringComparison.Ordinal);
}

/// <summary>
/// Materializer for Lore workspaces
/// </summary>
/// <remarks>
/// <b>macOS:</b> Lore binary must be signed with an Apple Developer ID certificate. Ad-hoc signed binaries
/// cause macOS Gatekeeper to flag created directories as untrusted, breaking executables (SIGKILL/error 137).
/// A workaround recreates Engine/Binaries/ThirdParty/DotNet after sync - see <see cref="RefreshDotNetDirectories"/>.
/// </remarks>
public sealed class LoreMaterializer : IWorkspaceMaterializer
{
	/// <summary>
	/// Name of this materializer
	/// </summary>
	public const string TypeName = "Lore";

	internal const int CurrentStateVersion = 3;
	internal enum TransactionStatus { Clean = 0, Dirty = 1 }

	internal record WorkspaceFile(string ClientFile, string LocalFile);
	internal record State(
		int Version,
		TransactionStatus Status,
		string Identifier,
		string Stream,
		int Changelist,
		int ShelvedChangelist,
		List<WorkspaceFile> DirtyFiles,
		string? ViewHash = null);

	/// <inheritdoc/>
	public DirectoryReference SyncDir { get; }

	/// <inheritdoc/>
	public DirectoryReference BaseDir { get; }

	/// <inheritdoc/>
	public string Name => TypeName;

	/// <inheritdoc/>
	public string Identifier { get; }

	/// <inheritdoc/>
	public IReadOnlyDictionary<string, string> EnvironmentVariables { get; private set; }

	/// <inheritdoc/>
	public bool IsPerforceWorkspace => false;

	private static readonly JsonSerializerOptions s_jsonOptions = new() { WriteIndented = true };
	private static readonly Regex s_tokenRedactRegex = new Regex(@"(--(?:api-key|token)\s+)\S+", RegexOptions.Compiled);
	private static readonly Regex s_progressLineRegex = new Regex(@"^Cloning \d+ files \(", RegexOptions.Compiled);

	private readonly LoreMaterializerOptions _options;
	private readonly Tracer _tracer;
	private readonly ILogger _logger;
	private readonly DirectoryReference _metadataDir;
	private readonly DirectoryReference _workspaceDir;
	private SyncOptions? _lastSyncOptions;
	private const string StateFilename = "State.json";
	private const string ViewFilename = "view.txt";
	private readonly string _stateFile;
	private readonly string _stateTempFile;

	/// <summary>
	/// Path to the view file used for Lore clone operations
	/// </summary>
	private string ViewFilePath => Path.Join(_metadataDir.FullName, ViewFilename);

	/// <summary>
	/// Constructor
	/// </summary>
	public LoreMaterializer(LoreMaterializerOptions options, Tracer tracer, ILogger logger)
	{
		_options = options;
		Identifier = options.AgentWorkspace.Identifier;
		EnvironmentVariables = options.EnvVars ?? new Dictionary<string, string>();
		_tracer = tracer;
		_logger = logger;
		_metadataDir = DirectoryReference.Combine(new DirectoryReference(_options.DirPath), Identifier);
		_workspaceDir = DirectoryReference.Combine(_metadataDir, "Sync");
		_stateFile = Path.Join(_metadataDir.FullName, StateFilename);
		_stateTempFile = Path.Join(_metadataDir.FullName, StateFilename + ".tmp");
		SyncDir = _workspaceDir;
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

		// Log Lore version for debugging
		await LogLoreVersionAsync(cancellationToken);

		// Step 1: Login to Lore server
		await LoginAsync(cancellationToken);

		// Set environment variables for Lore workspace
		EnvironmentVariables = new Dictionary<string, string>()
		{
			["LORE_WORKSPACE"] = Identifier,
			["LORE_STREAM"] = _options.AgentWorkspace.Stream,
		};

		// Load previous state BEFORE saving dirty state, because SaveStateAsync
		// overwrites the ViewHash with the current value (destroying the old one).
		State? previousState = await LoadStateAsync(cancellationToken);

		await SaveStateAsync(TransactionStatus.Dirty, changeNum, shelveChangeNum, [], cancellationToken);

		// Step 2: Check if workspace already has a valid Lore repository (the CLI is the
		// authority). If so, use incremental sync instead of full clone
		bool hasExistingRepo = await IsValidLoreRepositoryAsync(cancellationToken);

		// Step 2a: If the previous sync didn't complete cleanly, don't trust the workspace.
		// A partial clone/sync may have left a metadata directory but the files are incomplete.
		if (hasExistingRepo && previousState?.Status == TransactionStatus.Dirty)
		{
			_logger.LogInformation("Previous sync did not complete cleanly (state is Dirty). Forcing clean clone.");
			hasExistingRepo = false;
		}

		// Step 2a2: State version upgrade - force re-clone to pick up materializer fixes.
		// Version 2→3: view hash comparison was broken (hash was overwritten before comparison),
		// so workspaces may have stale files from old views. One-time re-clone to fix.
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
			// Use incremental sync - only downloads changed files
			_logger.LogInformation("Using incremental sync for existing Lore workspace");
			await SyncToRevisionAsync(cliRevision, cancellationToken);
		}
		else
		{
			// First sync, corrupted workspace, or view changed - do full clone
			{
				_logger.LogInformation("Cleaning Lore workspace at {Path}", _workspaceDir.FullName);
				using ILoggerProgress cleanStatus = _logger.BeginProgressScope("Cleaning workspace...");
				Stopwatch cleanTimer = Stopwatch.StartNew();

				ForceDeleteWorkspace();
				cleanStatus.Progress = $"({cleanTimer.Elapsed.TotalSeconds:0.0}s)";
			}

			Directory.CreateDirectory(_workspaceDir.FullName);

			// Clone with view and specific revision
			await CloneWithRevisionAsync(cliRevision, cancellationToken);
		}

		// Step 3: macOS workaround - Lore binary needs proper signing (see class remarks)
		if (OperatingSystem.IsMacOS())
		{
			RefreshDotNetDirectories();
		}

		await SaveStateAsync(TransactionStatus.Clean, changeNum, shelveChangeNum, [], cancellationToken);

		syncStatus.Progress = $"({syncTimer.Elapsed.TotalSeconds:0.0}s)";
	}

	/// <summary>
	/// Deletes workspace directory and all contents using parallel file deletion, matching PerforceMaterializer pattern.
	/// </summary>
	private void ForceDeleteWorkspace()
	{
		if (!Directory.Exists(_workspaceDir.FullName))
		{
			return;
		}

		Parallel.ForEach(
			DirectoryReference.EnumerateFiles(_workspaceDir, "*", SearchOption.AllDirectories),
			new ParallelOptions { MaxDegreeOfParallelism = _options.MaxFileConcurrency },
			f => FileUtils.ForceDeleteFile(f, usePosixFallback: true, _logger));
		FileUtils.ForceDeleteDirectory(_workspaceDir, usePosixFallback: true, _logger);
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
	/// Checks if the workspace directory contains a valid Lore repository
	/// </summary>
	internal async Task<bool> IsValidLoreRepositoryAsync(CancellationToken cancellationToken)
	{
		if (!Directory.Exists(_workspaceDir.FullName))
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
			int exitCode = await ExecuteLoreAsync("status --revision-only", _workspaceDir.FullName, cancellationToken);
			return exitCode == 0;
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			_logger.LogWarning(ex, "Failed to run the Lore CLI to probe workspace validity at {Path}; falling back to the metadata directory check", _workspaceDir.FullName);
			return HasKnownMetadataDir();
		}
	}

	/// <summary>
	/// Fallback validity check for when the Lore CLI cannot run at all: the CLI's metadata
	/// directory, ".lore" since 0.8.x, ".urc" from older binaries.
	/// </summary>
	internal bool HasKnownMetadataDir()
	{
		return Directory.Exists(Path.Combine(_workspaceDir.FullName, ".lore"))
			|| Directory.Exists(Path.Combine(_workspaceDir.FullName, ".urc"));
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
	/// Executes the Lore CLI and returns the exit code
	/// </summary>
	private async Task<int> ExecuteLoreAsync(
		string arguments,
		string? workingDirectory,
		CancellationToken cancellationToken,
		Dictionary<string, string>? environmentVariables = null)
	{
		string executable = _options.GetLoreExecutable();

		// Every invocation carries the global options (interactivity guards, parallelism caps)
		arguments = $"{arguments} {_options.GetGlobalCliArguments()}";

		// Redact sensitive arguments (API keys) before logging
		_logger.LogInformation("Executing: {Executable} {Arguments}", executable, RedactArguments(arguments));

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
		await process.CopyToAsync((buffer, offset, length) =>
		{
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
		if (process.ExitCode == 2)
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
	private async Task LogLoreVersionAsync(CancellationToken cancellationToken)
	{
		string executable = _options.GetLoreExecutable();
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
	private async Task LoginAsync(CancellationToken cancellationToken)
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

		// Normalize server URL for Lore CLI - strip protocol and port
		// Lore CLI expects just the hostname (e.g., "lore.example.com")
		string normalizedUrl = NormalizeServerUrl(serverUrl);

		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(LoginAsync)}");

		// Pass API key via environment variable to avoid exposure in process arguments
		Dictionary<string, string> envVars = ManagedProcess.GetCurrentEnvVars();
		envVars["LORE_API_KEY"] = apiKey;

		// --non-interactive guards the lease: an interactive prompt would hang until the
		// lease timeout kills the driver.
		string shellArgs;
		string executable = _options.GetLoreExecutable();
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

	private async Task CloneWithRevisionAsync(string cliRevision, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(CloneWithRevisionAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope($"Cloning at revision {cliRevision}...");
		Stopwatch timer = Stopwatch.StartNew();

		// Build repository URL from server + repository name
		// ServerAndPort contains Lore server URL when Method=Lore
		// Repository name is passed via Method query string (e.g., "repository=MyRepo")
		string serverUrl = NormalizeServerUrl(_options.AgentWorkspace.ServerAndPort ?? String.Empty);

		if (String.IsNullOrEmpty(_options.Repository))
		{
			throw new WorkspaceMaterializationException("Repository name is required for Lore workspaces. Ensure 'repositoryName' is set in the stream config.");
		}

		string repoUrl = $"{serverUrl}/{_options.Repository}";

		List<string> args = new List<string>
		{
			"repository",
			"clone",
			repoUrl,
			_workspaceDir.FullName,
			"--revision", cliRevision
		};

		// Add view file if it exists
		if (File.Exists(ViewFilePath))
		{
			args.Add("--view");
			args.Add(ViewFilePath);
		}

		// Use direct file I/O instead of memory mapping to avoid sparse file issues on macOS
		// (sparse files cause signed executables to hang when loaded)
		if (_options.DirectFileIo)
		{
			args.Add("--direct-file-io");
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
		int exitCode = await ExecuteLoreAsync(arguments, _metadataDir.FullName, cancellationToken);
		if (exitCode != 0)
		{
			throw new WorkspaceMaterializationException($"Lore clone failed with exit code {exitCode}");
		}

		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
	}

	/// <summary>
	/// Syncs an existing Lore workspace to a specific revision using incremental sync.
	/// This is more efficient than clone as it only downloads changed files.
	/// </summary>
	private async Task SyncToRevisionAsync(string cliRevision, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(SyncToRevisionAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope($"Syncing to revision {cliRevision}...");
		Stopwatch timer = Stopwatch.StartNew();

		// Build the sync command:
		// - a hash revision may live on any branch; sync fetches it and moves the workspace branch
		// - --force skips conflict verification
		// - --reset discards local modifications to match the target revision
		List<string> args = new List<string>
		{
			"sync",
			cliRevision,
			"--force",
			"--reset"
		};

		string arguments = String.Join(" ", args);

		int exitCode = await ExecuteLoreAsync(arguments, _workspaceDir.FullName, cancellationToken);
		if (exitCode != 0)
		{
			// If sync fails, fall back to full clone
			_logger.LogWarning("Lore sync failed with exit code {ExitCode}, falling back to full clone", exitCode);

			using ILoggerProgress cleanStatus = _logger.BeginProgressScope("Cleaning workspace for fresh clone...");
			Stopwatch cleanTimer = Stopwatch.StartNew();
			ForceDeleteWorkspace();
			cleanStatus.Progress = $"({cleanTimer.Elapsed.TotalSeconds:0.0}s)";

			Directory.CreateDirectory(_workspaceDir.FullName);
			await CloneWithRevisionAsync(cliRevision, cancellationToken);
		}

		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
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

		// Local modifications are discarded by the next sync (--reset), so there is no
		// persistent state to revert. Just clear the dirty files list if any are tracked.
		State? state = await LoadStateAsync(cancellationToken);
		if (state is { DirtyFiles.Count: > 0 })
		{
			_logger.LogInformation("Clearing {Count} tracked dirty files", state.DirtyFiles.Count);
			await SaveStateAsync(TransactionStatus.Clean, state.Changelist, state.ShelvedChangelist, [], cancellationToken);
		}

		if (_lastSyncOptions is { RemoveUntracked: true })
		{
			await CleanAsync(cancellationToken);
		}
	}

	/// <inheritdoc/>
	public async Task ConformAsync(bool removeUntrackedFiles, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(ConformAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Conforming...");

		_logger.LogInformation("LoreMaterializer.ConformAsync: RemoveUntracked={RemoveUntracked}", removeUntrackedFiles);

		if (Directory.Exists(_workspaceDir.FullName))
		{
			if (await IsValidLoreRepositoryAsync(cancellationToken))
			{
				// Modified files are discarded by the sync below (--reset). Untracked files are
				// not, so a full conform purges them first, preserving the CLI's metadata to keep
				// the sync incremental. "lore reset" requires a path argument; "." covers the
				// workspace since the process runs from the workspace root.
				if (removeUntrackedFiles)
				{
					_logger.LogInformation("Removing untracked files from Lore workspace at {Path} for conform", _workspaceDir.FullName);
					int exitCode = await ExecuteLoreAsync("reset . --purge", _workspaceDir.FullName, cancellationToken);
					if (exitCode != 0)
					{
						// Best effort, matching PerforceMaterializer's clean: if the CLI is genuinely
						// broken the sync below fails too, and its clone fallback rebuilds the workspace
						_logger.LogWarning("Lore reset --purge failed with exit code {ExitCode}; continuing with sync", exitCode);
					}
				}
			}
			else
			{
				// Not a valid Lore workspace, clean it; the sync below clones from scratch
				_logger.LogInformation("Cleaning invalid workspace at {Path} for conform", _workspaceDir.FullName);
				ForceDeleteWorkspace();
			}
		}

		// Sync to the branch head, matching PerforceMaterializer.ConformAsync. SyncAsync owns the
		// state transitions and finishes Clean, so the next job sync stays incremental rather than
		// being forced into a clean clone by a dirty conform state.
		await SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, 0, new SyncOptions { RemoveUntracked = removeUntrackedFiles }, cancellationToken);
	}

	private async Task CleanAsync(CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(CleanAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Cleaning files...");
		Stopwatch timer = Stopwatch.StartNew();

		await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);

		// Use lore reset --purge to remove untracked files while preserving repository metadata
		// This enables incremental sync on the next run. "lore reset" requires a path argument;
		// "." covers the workspace since the process runs from the workspace root.
		if (await IsValidLoreRepositoryAsync(cancellationToken))
		{
			_logger.LogInformation("Removing untracked files from Lore workspace using reset --purge");
			int exitCode = await ExecuteLoreAsync("reset . --purge", _workspaceDir.FullName, cancellationToken);

			if (exitCode != 0)
			{
				// If reset fails, fall back to deleting all contents
				_logger.LogWarning("Lore reset --purge failed with exit code {ExitCode}, deleting contents", exitCode);
				ForceDeleteWorkspace();
			}
		}
		else if (Directory.Exists(_workspaceDir.FullName))
		{
			_logger.LogInformation("Removing all files from invalid workspace");
			ForceDeleteWorkspace();
		}

		await SaveStateAsync(TransactionStatus.Clean, cancellationToken);
		status.Progress = $"({timer.Elapsed.TotalSeconds:0.0}s)";
	}

	private Task SaveStateAsync(TransactionStatus status, int changelist, int shelvedChangelist, List<WorkspaceFile> dirtyFiles, CancellationToken cancellationToken)
	{
		string viewHash = ComputeViewHash(_options.AgentWorkspace.View);
		State state = new(CurrentStateVersion, status, Identifier, _options.AgentWorkspace.Stream, changelist, shelvedChangelist, dirtyFiles, viewHash);
		return SaveStateAsync(state, cancellationToken);
	}

	private async Task SaveStateAsync(TransactionStatus status, CancellationToken cancellationToken)
	{
		string viewHash = ComputeViewHash(_options.AgentWorkspace.View);
		State state = await LoadStateAsync(cancellationToken) ?? new State(CurrentStateVersion, status, Identifier, _options.AgentWorkspace.Stream, -1, -1, [], viewHash);
		await SaveStateAsync(state with { Status = status, ViewHash = viewHash }, cancellationToken);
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
}

/// <summary>
/// Factory for LoreMaterializer
/// </summary>
class LoreMaterializerFactory(IServiceProvider serviceProvider) : IWorkspaceMaterializerFactory
{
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
