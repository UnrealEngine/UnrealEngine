// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Specialized;
using System.Diagnostics;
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
	bool DirectFileIo = false)
{
	/// <inheritdoc cref="LoreMaterializerOptions(String, RpcAgentWorkspace, String, IReadOnlyDictionary{String, String}, Int32, Int32, String, String, String, Boolean)"/>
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
	/// </summary>
	/// <param name="dirPath">Base directory for this workspace</param>
	/// <param name="agentWorkspace">Workspace options</param>
	public static LoreMaterializerOptions FromMethodString(string dirPath, RpcAgentWorkspace agentWorkspace)
	{
		string? repository = null;
		string? branch = null;
		bool? directFileIo = null;

		if (!String.IsNullOrEmpty(agentWorkspace.Method))
		{
			NameValueCollection queryParams = HttpUtility.ParseQueryString(agentWorkspace.Method);
			repository = queryParams["repository"];
			branch = queryParams["branch"];

			// Parse directIo option - defaults to true on macOS to fix signed executable issues
			string? directIoStr = queryParams["directIo"];
			if (!String.IsNullOrEmpty(directIoStr))
			{
				directFileIo = directIoStr.Equals("true", StringComparison.OrdinalIgnoreCase) ||
				               directIoStr.Equals("1", StringComparison.Ordinal);
			}
		}

		return new LoreMaterializerOptions(dirPath, agentWorkspace, repository: repository, branch: branch, directFileIo: directFileIo);
	}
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

		// Step 2: Check if workspace already has a valid Lore repository
		// Legacy: Rust CLI creates ".urc" directory
		// If so, use incremental sync instead of full clone
		bool hasExistingRepo = IsValidLoreRepository();

		// Step 2a: If the previous sync didn't complete cleanly, don't trust the workspace.
		// A partial clone/sync may have left a .urc directory but the files are incomplete.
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
			await SyncToRevisionAsync(cancellationToken);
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
			await CloneWithRevisionAsync(cancellationToken);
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
	// Legacy: Rust CLI creates ".urc" directory
	private bool IsValidLoreRepository()
	{
		// Legacy: Rust CLI creates ".urc" directory
		string urcDir = Path.Combine(_workspaceDir.FullName, ".urc");
		return Directory.Exists(urcDir);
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

		_logger.LogInformation("Lore exited with code {ExitCode}", process.ExitCode);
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

		string shellArgs;
		string executable = _options.GetLoreExecutable();
		if (OperatingSystem.IsWindows())
		{
			shellArgs = $"\"{executable}\" login --debug {normalizedUrl} --token-type api-key --token %LORE_API_KEY% --no-browser";
		}
		else
		{
			// Entire command must be in one pair of single quotes so ManagedProcess
			// (which converts ' to " on Unix) passes it as a single arg to sh -c.
			// The shell then expands $LORE_API_KEY from the environment.
			shellArgs = $"'{executable} login --debug {normalizedUrl} --token-type api-key --token $LORE_API_KEY --no-browser'";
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

		_logger.LogInformation("Executing: {Shell} {ShellFlag} {Executable} login --debug {Url} --token-type api-key --token [REDACTED] --no-browser", shell, shellFlag, executable, normalizedUrl);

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
	/// Formats a revision identifier for the Lore CLI.
	/// Numeric revisions use branch@number format (e.g., "main@451126") so Lore knows
	/// which branch to resolve the number against.
	/// Hash revisions are passed as-is (e.g., "abc123def456").
	/// </summary>
	private string FormatRevisionForCli(string revision)
	{
		if (UInt64.TryParse(revision, out _))
		{
			string branch = _options.Branch ?? "main";
			return $"{branch}@{revision}";
		}
		return revision;
	}

	private async Task CloneWithRevisionAsync(CancellationToken cancellationToken)
	{
		string? revisionHash = _options.AgentWorkspace.RevisionHash;
		if (String.IsNullOrEmpty(revisionHash))
		{
			throw new WorkspaceMaterializationException("RevisionHash is required for Lore workspaces");
		}

		string cliRevision = FormatRevisionForCli(revisionHash);
		_logger.LogInformation("Revision: {RevisionHash} (CLI format: {CliRevision})", revisionHash, cliRevision);

		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(CloneWithRevisionAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope($"Cloning at revision {revisionHash}...");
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
	private async Task SyncToRevisionAsync(CancellationToken cancellationToken)
	{
		string? revisionHash = _options.AgentWorkspace.RevisionHash;
		if (String.IsNullOrEmpty(revisionHash))
		{
			throw new WorkspaceMaterializationException("RevisionHash is required for Lore workspaces");
		}

		string cliRevision = FormatRevisionForCli(revisionHash);
		_logger.LogInformation("Revision: {RevisionHash} (CLI format: {CliRevision})", revisionHash, cliRevision);

		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(SyncToRevisionAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope($"Syncing to revision {revisionHash}...");
		Stopwatch timer = Stopwatch.StartNew();

		// Build sync command with detach, force, and reset flags
		// --detach allows syncing to any commit hash regardless of current branch
		// --force skips conflict verification
		// --reset ensures local modifications are discarded to match the target revision
		List<string> args = new List<string>
		{
			"sync",
			"--detach",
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
			await CloneWithRevisionAsync(cancellationToken);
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

		// Since we use clean clone on every sync, there's no persistent state to revert.
		// Just clear the dirty files list if any are tracked.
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

		// For Lore, conforming resets local modifications while preserving the .urc metadata
		// so incremental sync can still work on the next sync.
		if (Directory.Exists(_workspaceDir.FullName) && IsValidLoreRepository())
		{
			_logger.LogInformation("Resetting Lore workspace at {Path} for conform", _workspaceDir.FullName);

			// Use lore reset to revert local changes while preserving repository metadata
			// --purge removes untracked files
			string arguments = removeUntrackedFiles ? "reset --purge" : "reset";
			int exitCode = await ExecuteLoreAsync(arguments, _workspaceDir.FullName, cancellationToken);

			if (exitCode != 0)
			{
				// If reset fails, fall back to cleaning the workspace entirely
				_logger.LogWarning("Lore reset failed with exit code {ExitCode}, cleaning workspace", exitCode);
				ForceDeleteWorkspace();
			}
		}
		else if (Directory.Exists(_workspaceDir.FullName))
		{
			// Not a valid Lore workspace, clean it
			_logger.LogInformation("Cleaning invalid workspace at {Path} for conform", _workspaceDir.FullName);
			ForceDeleteWorkspace();
		}

		// Mark state as dirty to ensure sync validates the workspace
		await SaveStateAsync(TransactionStatus.Dirty, -1, 0, [], cancellationToken);
	}

	private async Task CleanAsync(CancellationToken cancellationToken)
	{
		using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreMaterializer)}.{nameof(CleanAsync)}");
		using ILoggerProgress status = _logger.BeginProgressScope("Cleaning files...");
		Stopwatch timer = Stopwatch.StartNew();

		await SaveStateAsync(TransactionStatus.Dirty, cancellationToken);

		// Use lore reset --purge to remove untracked files while preserving repository metadata
		// This enables incremental sync on the next run
		if (Directory.Exists(_workspaceDir.FullName) && IsValidLoreRepository())
		{
			_logger.LogInformation("Removing untracked files from Lore workspace using reset --purge");
			int exitCode = await ExecuteLoreAsync("reset --purge", _workspaceDir.FullName, cancellationToken);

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
