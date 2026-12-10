// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// Outcome of one Lore command
	/// </summary>
	public sealed class LoreCommandResult
	{
		/// <summary>
		/// Arguments passed to lore (after the global arguments), for diagnostics
		/// </summary>
		public string Arguments { get; }

		/// <summary>
		/// Process exit code
		/// </summary>
		public int ExitCode { get; }

		/// <summary>
		/// First non-zero status reported by a "complete" event, or zero
		/// </summary>
		public int Status { get; }

		/// <summary>
		/// Error message, if the command failed
		/// </summary>
		public string? ErrorMessage { get; }

		/// <summary>
		/// Time taken by the command
		/// </summary>
		public TimeSpan Duration { get; }

		/// <summary>
		/// Number of events received
		/// </summary>
		public int EventCount { get; }

		/// <summary>
		/// Whether the command succeeded. Lore's exit code alone is not reliable, so this also checks the reported status and error lines.
		/// </summary>
		public bool Succeeded => ExitCode == 0 && Status == 0 && ErrorMessage == null;

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreCommandResult(string arguments, int exitCode, int status, string? errorMessage, TimeSpan duration, int eventCount)
		{
			Arguments = arguments;
			ExitCode = exitCode;
			Status = status;
			ErrorMessage = errorMessage;
			Duration = duration;
			EventCount = eventCount;
		}

		/// <summary>
		/// Throws a <see cref="LoreException"/> if the command failed
		/// </summary>
		public void ThrowIfFailed()
		{
			if (!Succeeded)
			{
				throw new LoreException(this);
			}
		}
	}

	/// <summary>
	/// Exception thrown when a Lore command fails
	/// </summary>
	public class LoreException : Exception
	{
		/// <summary>
		/// Lore error code reported for "Not authenticated"
		/// </summary>
		public const int NotAuthenticatedErrorCode = 16;

		/// <summary>
		/// Lore error code reported when local modifications prevent a sync (nothing is written)
		/// </summary>
		public const int LocalChangesErrorCode = 44;

		/// <summary>
		/// The failed command
		/// </summary>
		public LoreCommandResult Result { get; }

		/// <summary>
		/// Lore error code (the reported status, else the exit code)
		/// </summary>
		public int ErrorCode => (Result.Status != 0) ? Result.Status : Result.ExitCode;

		/// <summary>
		/// Whether the failure was a missing or expired login
		/// </summary>
		public bool IsNotAuthenticated => ErrorCode == NotAuthenticatedErrorCode || (Result.ErrorMessage?.Contains("Not authenticated", StringComparison.OrdinalIgnoreCase) ?? false);

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreException(LoreCommandResult result)
			: base($"lore {result.Arguments} failed (code {((result.Status != 0) ? result.Status : result.ExitCode)}): {result.ErrorMessage}")
		{
			Result = result;
		}
	}

	/// <summary>
	/// Thrown when a sync is refused because files it would change have local modifications. Lore checks before writing anything,
	/// so the workspace is unchanged.
	/// </summary>
	public sealed class LoreLocalChangesException : LoreException
	{
		const string MessagePrefix = "File has local changes: ";

		/// <summary>
		/// Workspace-relative paths of the modified files, as Lore reported them
		/// </summary>
		public IReadOnlyList<string> Paths { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreLocalChangesException(LoreCommandResult result, IReadOnlyList<string> paths) : base(result)
		{
			Paths = paths;
		}

		/// <summary>
		/// Gets the path from one of Lore's "File has local changes: {path} (incoming size N bytes, file system size M bytes)" messages
		/// </summary>
		public static string? TryParsePath(string? message)
		{
			if (message == null || !message.StartsWith(MessagePrefix, StringComparison.Ordinal))
			{
				return null;
			}
			string rest = message.Substring(MessagePrefix.Length);
			int details = rest.LastIndexOf(" (incoming size", StringComparison.Ordinal);
			return ((details >= 0) ? rest.Substring(0, details) : rest).Trim();
		}

		/// <summary>
		/// Whether a message is Lore's refusal to delete a folder holding files it takes for modified. The files follow it, one per indented
		/// message (<see cref="TryParseListedPath"/>).
		/// </summary>
		public static bool IsDeletedDirectoryMessage(string? message) => message != null && message.StartsWith("Deleted directory has modified files in file system: ", StringComparison.Ordinal);

		/// <summary>
		/// Gets the path from one of the indented messages listing a file under <see cref="IsDeletedDirectoryMessage"/>, eg.
		/// "  V {path} : size N mtime M"; null for other messages (eg. the "  Revision state : ..." line after it)
		/// </summary>
		public static string? TryParseListedPath(string? message)
		{
			Match match = Regex.Match(message ?? String.Empty, @"^\s+\S\s+(.+?) : size \d+");
			return match.Success ? match.Groups[1].Value.Trim() : null;
		}
	}

	/// <summary>
	/// Collects the files a refused sync names, from Lore's log messages in order
	/// </summary>
	public sealed class LoreLocalChangeCollector
	{
		readonly List<string> _paths = new List<string>();
		bool _listingDeletedDirectory;

		/// <summary>
		/// The files named so far, each once (a file under several deleted folders is listed once per folder)
		/// </summary>
		public List<string> Paths => _paths.Distinct(StringComparer.OrdinalIgnoreCase).ToList();

		/// <summary>
		/// Takes the next log message
		/// </summary>
		public void Add(string? message)
		{
			string? path = LoreLocalChangesException.TryParsePath(message);
			if (path == null && _listingDeletedDirectory && message != null && message.StartsWith(' '))
			{
				path = LoreLocalChangesException.TryParseListedPath(message);
			}
			else
			{
				_listingDeletedDirectory = LoreLocalChangesException.IsDeletedDirectoryMessage(message);
			}
			if (path != null)
			{
				_paths.Add(path);
			}
		}
	}

	/// <summary>
	/// Works out the outcome of a Lore command from its output lines. Kept separate from process handling so it can be tested with recorded output.
	/// </summary>
	public sealed class LoreOutputParser
	{
		int _status;
		string? _errorMessage;
		string? _firstErrorLog;

		/// <summary>
		/// Number of events seen so far
		/// </summary>
		public int EventCount { get; private set; }

		/// <summary>
		/// Processes one line of output. Returns the event it contains, or null for a line that is not an event.
		/// </summary>
		public LoreEvent? ProcessLine(string line)
		{
			LoreEvent? ev = LoreEvent.TryParse(line);
			if (ev == null)
			{
				if (line.StartsWith("[Error]", StringComparison.Ordinal))
				{
					_errorMessage ??= line.Substring("[Error]".Length).Trim();
				}
				return null;
			}

			EventCount++;
			if (ev.TagName.Equals("complete", StringComparison.Ordinal))
			{
				int status = (int)ev.GetInt64("status");
				if (status != 0 && _status == 0)
				{
					_status = status;
					if (ev.Data.ValueKind == JsonValueKind.Object && ev.Data.TryGetProperty("error", out JsonElement error))
					{
						string? message = LoreEvent.GetString(error, "message");
						if (!String.IsNullOrEmpty(message))
						{
							_errorMessage ??= FirstLine(message);
						}
					}
				}
			}
			else if (ev.TagName.Equals("log", StringComparison.Ordinal) && String.Equals(ev.GetString("level"), "error", StringComparison.OrdinalIgnoreCase))
			{
				_firstErrorLog ??= FirstLine(ev.GetString("message"));
			}
			return ev;
		}

		/// <summary>
		/// Gets the result once the process has exited
		/// </summary>
		public LoreCommandResult GetResult(string arguments, int exitCode, TimeSpan duration)
		{
			string? errorMessage = _errorMessage;
			if (errorMessage == null && (exitCode != 0 || _status != 0))
			{
				errorMessage = _firstErrorLog ?? $"lore exited with code {exitCode}";
			}
			return new LoreCommandResult(arguments, exitCode, _status, errorMessage, duration, EventCount);
		}

		static string? FirstLine(string? text)
		{
			if (text == null)
			{
				return null;
			}
			int newline = text.IndexOf('\n', StringComparison.Ordinal);
			return ((newline >= 0) ? text.Substring(0, newline) : text).Trim();
		}
	}

	/// <summary>
	/// Result of a sync
	/// </summary>
	public sealed class LoreSyncResult
	{
		/// <summary>
		/// Revision the instance is now synced to
		/// </summary>
		public string Revision { get; init; } = String.Empty;

		/// <summary>
		/// Number of that revision on its branch
		/// </summary>
		public long RevisionNumber { get; init; }

		/// <summary>
		/// Whether local changes were merged
		/// </summary>
		public bool Merged { get; init; }

		/// <summary>
		/// Whether the sync left conflicts with local changes
		/// </summary>
		public bool Conflict { get; init; }

		/// <summary>
		/// Last progress reported
		/// </summary>
		public LoreProgress? FinalProgress { get; init; }
	}

	/// <summary>
	/// Serializes Lore commands per instance within this process. Lore allows one command at a time per instance (.lore/lock), and
	/// waiting here is cheaper and quieter than waiting on Lore's lock file.
	/// </summary>
	public static class LoreInstanceLock
	{
		sealed class Releaser : IDisposable
		{
			SemaphoreSlim? _semaphore;

			public Releaser(SemaphoreSlim semaphore) => _semaphore = semaphore;

			public void Dispose()
			{
				Interlocked.Exchange(ref _semaphore, null)?.Release();
			}
		}

		static readonly ConcurrentDictionary<string, SemaphoreSlim> s_semaphores = new ConcurrentDictionary<string, SemaphoreSlim>(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Waits until no other command is running against the instance; dispose the result to release it
		/// </summary>
		public static async Task<IDisposable> AcquireAsync(DirectoryReference instance, CancellationToken cancellationToken)
		{
			SemaphoreSlim semaphore = s_semaphores.GetOrAdd(instance.FullName.TrimEnd(Path.DirectorySeparatorChar), _ => new SemaphoreSlim(1, 1));
			await semaphore.WaitAsync(cancellationToken);
			return new Releaser(semaphore);
		}
	}

	/// <summary>
	/// Runs the Lore command-line client (<c>lore.exe</c>) with machine-readable output and decodes its events.
	/// One command runs at a time per instance (Lore holds an instance lock), so calls for the same instance are serialized here
	/// rather than waiting on Lore's lock file.
	/// </summary>
	public sealed class LoreCli
	{
		/// <summary>
		/// Environment variable overriding the path to lore.exe
		/// </summary>
		public const string ExecutableEnvVarName = "UGS_LORE_EXE";

		/// <summary>
		/// Interval for progress events from sync and clone, in milliseconds
		/// </summary>
		public const int ProgressIntervalMs = 250;

		/// <summary>
		/// Paths are passed through a targets file instead of the command line above this many
		/// </summary>
		const int MaxCommandLinePaths = 32;

		static readonly string[] s_defaultGlobalArguments = { "--json", "--no-pager", "--non-interactive" };

		readonly ILogger _logger;

		/// <summary>
		/// Path to lore.exe
		/// </summary>
		public FileReference Executable { get; }

		/// <summary>
		/// Instance (working directory with a .lore folder) that commands apply to, or null for commands that don't need one (clone, login)
		/// </summary>
		public DirectoryReference? Instance { get; }

		/// <summary>
		/// Arguments passed before every command
		/// </summary>
		public IReadOnlyList<string> GlobalArguments { get; init; } = s_defaultGlobalArguments;

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreCli(FileReference executable, DirectoryReference? instance, ILogger logger)
		{
			Executable = executable;
			Instance = instance;
			_logger = logger;
		}

		/// <summary>
		/// Finds the Lore CLI: <see cref="ExecutableEnvVarName"/> if set, otherwise the first lore.exe (lore outside Windows) on the PATH
		/// </summary>
		public static FileReference? FindExecutable()
		{
			string? overridePath = Environment.GetEnvironmentVariable(ExecutableEnvVarName);
			if (!String.IsNullOrEmpty(overridePath))
			{
				return new FileReference(overridePath);
			}

			string? searchPath = Environment.GetEnvironmentVariable("PATH");
			if (searchPath != null)
			{
				foreach (string dir in searchPath.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
				{
					try
					{
						string candidate = Path.Combine(dir.Trim().Trim('"'), OperatingSystem.IsWindows() ? "lore.exe" : "lore");
						// Like a shell, skip a file without an execute bit (eg. a copy that lost it) and keep looking
						if (File.Exists(candidate) && (OperatingSystem.IsWindows() || (File.GetUnixFileMode(candidate) & (UnixFileMode.UserExecute | UnixFileMode.GroupExecute | UnixFileMode.OtherExecute)) != 0))
						{
							return new FileReference(candidate);
						}
					}
					catch (ArgumentException)
					{
					}
				}
			}
			return null;
		}

		/// <summary>
		/// Returns a client for another instance, with the same executable and settings
		/// </summary>
		public LoreCli ForInstance(DirectoryReference? instance) => new LoreCli(Executable, instance, _logger) { GlobalArguments = GlobalArguments };

		/// <summary>
		/// Runs a command, passing each event to <paramref name="eventHandler"/> and other output lines to <paramref name="textHandler"/>
		/// (or the debug log). Cancelling kills the process.
		/// </summary>
		public async Task<LoreCommandResult> RunAsync(IReadOnlyList<string> arguments, Action<LoreEvent>? eventHandler, CancellationToken cancellationToken, Action<string>? textHandler = null)
		{
			StringBuilder commandLine = new StringBuilder();
			foreach (string argument in GlobalArguments)
			{
				CommandLineArguments.Append(commandLine, argument);
			}
			if (Instance != null)
			{
				CommandLineArguments.Append(commandLine, "--repository");
				CommandLineArguments.Append(commandLine, Instance.FullName);
			}

			StringBuilder argumentText = new StringBuilder();
			foreach (string argument in arguments)
			{
				CommandLineArguments.Append(commandLine, argument);
				CommandLineArguments.Append(argumentText, argument);
			}

			using IDisposable? instanceLock = (Instance != null) ? await LoreInstanceLock.AcquireAsync(Instance, cancellationToken) : null;
			return await RunProcessAsync(commandLine.ToString(), argumentText.ToString(), DescribeCommand(arguments), eventHandler, textHandler, cancellationToken);
		}

		async Task<LoreCommandResult> RunProcessAsync(string commandLine, string arguments, string command, Action<LoreEvent>? eventHandler, Action<string>? textHandler, CancellationToken cancellationToken)
		{
			double startMs = PerfTrace.NowMs;
			Stopwatch timer = Stopwatch.StartNew();
			LoreOutputParser parser = new LoreOutputParser();
			LoreCommandResult? result = null;
			try
			{
				using (ManagedProcessGroup processGroup = new ManagedProcessGroup())
				using (ManagedProcess process = new ManagedProcess(processGroup, Executable.FullName, commandLine, Instance?.FullName, null, null, ProcessPriorityClass.Normal))
				{
					for (; ; )
					{
						string? line = await process.ReadLineAsync(cancellationToken);
						if (line == null)
						{
							break;
						}

						LoreEvent? ev = parser.ProcessLine(line);
						if (ev != null)
						{
							eventHandler?.Invoke(ev);
						}
						else if (line.Length > 0)
						{
							if (textHandler != null)
							{
								textHandler(line);
							}
							else
							{
								_logger.LogDebug("lore: {Line}", line);
							}
						}
					}
					await process.WaitForExitAsync(cancellationToken);
					result = parser.GetResult(arguments, process.ExitCode, timer.Elapsed);
				}
				return result;
			}
			finally
			{
				if (PerfTrace.IsEnabled)
				{
					PerfTrace.Write("lore",
						("cmd", command),
						("args", (arguments.Length > 400) ? arguments.Substring(0, 400) : arguments),
						("instance", Instance?.FullName),
						("start", Math.Round(startMs, 1)),
						("ms", Math.Round(timer.Elapsed.TotalMilliseconds, 1)),
						("exit", result?.ExitCode),
						("status", result?.Status),
						("error", result?.ErrorMessage),
						("events", parser.EventCount),
						("cancelled", result == null && cancellationToken.IsCancellationRequested));
				}
			}
		}

		static string DescribeCommand(IReadOnlyList<string> arguments)
		{
			// Subcommand words, eg. "revision find metadata", without values
			StringBuilder description = new StringBuilder();
			foreach (string argument in arguments)
			{
				if (argument.StartsWith('-') || argument.Length == 0 || !Char.IsLetter(argument[0]) || description.Length > 40)
				{
					break;
				}
				if (description.Length > 0)
				{
					description.Append(' ');
				}
				description.Append(argument);
			}
			return description.ToString();
		}

		/// <summary>
		/// Lists revisions, newest first
		/// </summary>
		/// <param name="count">Maximum number of revisions</param>
		/// <param name="branch">Branch name or id, or null for the instance's current branch</param>
		/// <param name="fromRevision">Revision to start from (inclusive), or null for the branch's latest</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="remote">Start from the branch's latest revision on the server. Without it, history starts from the branch's latest
		/// revision as known locally, which a shared store moves backwards when any instance over it clones or syncs an older revision.</param>
		public async Task<List<LoreRevision>> GetHistoryAsync(int count, string? branch, string? fromRevision, CancellationToken cancellationToken, bool remote = false)
		{
			List<string> arguments = new List<string> { "history", count.ToString(CultureInfo.InvariantCulture) };
			if (remote)
			{
				arguments.Add("--remote");
			}
			if (branch != null)
			{
				arguments.Add("--branch");
				arguments.Add(branch);
			}
			if (fromRevision != null)
			{
				arguments.Add("--revision");
				arguments.Add(fromRevision);
			}

			List<LoreRevision> revisions = new List<LoreRevision>();
			LoreRevision? current = null;
			LoreCommandResult result = await RunAsync(arguments, ev =>
			{
				if (ev.TagName.Equals("revisionHistoryEntry", StringComparison.Ordinal))
				{
					current = LoreRevision.FromEvent(ev);
					revisions.Add(current);
				}
				else if (ev.TagName.Equals("metadata", StringComparison.Ordinal))
				{
					current?.AddMetadata(ev);
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			return revisions;
		}

		/// <summary>
		/// Gets a revision's metadata and, optionally, the paths it changed relative to its parent (for the whole repository, not just the view)
		/// </summary>
		public async Task<(LoreRevision Revision, List<LoreDeltaEntry> Delta)> GetRevisionInfoAsync(string revision, bool includeDelta, CancellationToken cancellationToken)
		{
			List<string> arguments = new List<string> { "revision", "info", revision };
			if (includeDelta)
			{
				arguments.Add("--delta");
			}

			LoreRevision? info = null;
			List<LoreDeltaEntry> delta = new List<LoreDeltaEntry>();
			LoreCommandResult result = await RunAsync(arguments, ev =>
			{
				switch (ev.TagName)
				{
					case "revisionInfo":
						info ??= LoreRevision.FromEvent(ev);
						break;
					case "metadata":
						info?.AddMetadata(ev);
						break;
					case "revisionInfoDelta":
						delta.Add(LoreDeltaEntry.FromEvent(ev));
						break;
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			if (info == null)
			{
				throw new LoreException(new LoreCommandResult(result.Arguments, result.ExitCode, result.Status, "No revision info in output", result.Duration, result.EventCount));
			}
			return (info, delta);
		}

		/// <summary>
		/// Finds the revision mirroring a Perforce changelist (exact match). Walks history from the branch's latest revision at roughly
		/// 3 ms per revision, so prefer <see cref="LoreRevisionIndex"/> for repeated lookups; may not return for a changelist that isn't mirrored,
		/// so callers should pass a cancellation token with a timeout.
		/// </summary>
		public async Task<string?> FindRevisionByChangelistAsync(int change, CancellationToken cancellationToken)
		{
			string? signature = null;
			// --remote: search from the branch's latest revision on the server, not the shared store's local pointer (see GetHistoryAsync)
			string[] arguments = { "revision", "find", "metadata", LoreRevision.ChangelistKey, change.ToString(CultureInfo.InvariantCulture), "--remote" };
			LoreCommandResult result = await RunAsync(arguments, ev =>
			{
				if (ev.TagName.Equals("revisionFind", StringComparison.Ordinal))
				{
					signature ??= ev.GetString("signature");
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			return (signature != null && !LoreRevision.IsZeroSignature(signature)) ? signature : null;
		}

		/// <summary>
		/// Lists the paths that differ between two revisions, restricted to the instance's view
		/// </summary>
		/// <param name="sourceRevision">Revision to compare from</param>
		/// <param name="targetRevision">Revision to compare to, or null for the instance's current revision</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public async Task<List<LoreDiffEntry>> DiffRevisionsAsync(string sourceRevision, string? targetRevision, CancellationToken cancellationToken)
		{
			List<string> arguments = new List<string> { "revision", "diff", sourceRevision };
			if (targetRevision != null)
			{
				arguments.Add("--target");
				arguments.Add(targetRevision);
			}

			List<LoreDiffEntry> entries = new List<LoreDiffEntry>();
			LoreCommandResult result = await RunAsync(arguments, ev =>
			{
				if (ev.TagName.Equals("revisionDiffFile", StringComparison.Ordinal))
				{
					entries.Add(LoreDiffEntry.FromEvent(ev));
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			return entries;
		}

		/// <summary>
		/// Gets the branch and revision the instance is synced to
		/// </summary>
		public async Task<LoreInstanceState> GetStateAsync(CancellationToken cancellationToken)
		{
			LoreInstanceState? state = null;
			LoreCommandResult result = await RunAsync(new[] { "status", "--revision-only" }, ev =>
			{
				if (ev.TagName.Equals("repositoryStatusRevision", StringComparison.Ordinal))
				{
					state ??= LoreInstanceState.FromEvent(ev);
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			return state ?? throw new LoreException(new LoreCommandResult(result.Arguments, result.ExitCode, result.Status, "No status in output", result.Duration, result.EventCount));
		}

		/// <summary>
		/// Syncs the instance to a revision
		/// </summary>
		/// <param name="revision">Target revision</param>
		/// <param name="reset">Overwrite local modifications instead of merging them</param>
		/// <param name="progress">Receives progress updates</param>
		/// <param name="fileHandler">Receives each file the sync wrote or deleted</param>
		/// <param name="cancellationToken">Cancellation token; cancelling kills lore.exe</param>
		public async Task<LoreSyncResult> SyncAsync(string revision, bool reset, IProgress<LoreProgress>? progress, Action<LoreDeltaEntry>? fileHandler, CancellationToken cancellationToken)
		{
			List<string> arguments = new List<string> { "sync", revision };
			if (reset)
			{
				arguments.Add("--reset");
			}
			arguments.Add("--event-interval");
			arguments.Add(ProgressIntervalMs.ToString(CultureInfo.InvariantCulture));

			LoreProgress? lastProgress = null;
			string syncedRevision = String.Empty;
			long syncedNumber = 0;
			bool merged = false;
			bool conflict = false;
			LoreLocalChangeCollector localChanges = new LoreLocalChangeCollector();
			LoreCommandResult result = await RunAsync(arguments, ev =>
			{
				switch (ev.TagName)
				{
					case "revisionSyncProgress":
						lastProgress = LoreProgress.FromEvent(ev);
						if (lastProgress != null)
						{
							progress?.Report(lastProgress);
						}
						break;
					case "revisionSyncFile":
						fileHandler?.Invoke(LoreDeltaEntry.FromEvent(ev));
						break;
					case "revisionSyncRevision":
						syncedRevision = ev.GetString("revision") ?? String.Empty;
						syncedNumber = ev.GetInt64("revisionNumber");
						merged = ev.GetBoolean("flagMerge");
						conflict = ev.GetBoolean("flagConflict");
						break;
					case "log":
						localChanges.Add(ev.GetString("message"));
						break;
				}
			}, cancellationToken);
			List<string> localChangePaths = localChanges.Paths;
			if (!result.Succeeded && (result.Status == LoreException.LocalChangesErrorCode || localChangePaths.Count > 0))
			{
				throw new LoreLocalChangesException(result, localChangePaths);
			}
			result.ThrowIfFailed();
			return new LoreSyncResult { Revision = syncedRevision, RevisionNumber = syncedNumber, Merged = merged, Conflict = conflict, FinalProgress = lastProgress };
		}

		/// <summary>
		/// Compares the files on disk with the instance's revision ('lore status --scan'), within the view. Lore compares timestamps
		/// first, so this reads every file's metadata (about 60,000 files a second) but only the content of files that changed. Lore
		/// remembers what it found as dirty flags.
		/// </summary>
		/// <param name="paths">Repository-relative paths to scan, or null for the whole instance</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public async Task<List<LoreStatusEntry>> ScanAsync(IReadOnlyList<string>? paths, CancellationToken cancellationToken)
		{
			List<string> arguments = new List<string> { "status", "--scan" };
			List<LoreStatusEntry> entries = new List<LoreStatusEntry>();
			void OnEvent(LoreEvent ev)
			{
				if (ev.TagName.Equals("repositoryStatusFile", StringComparison.Ordinal))
				{
					entries.Add(LoreStatusEntry.FromEvent(ev));
				}
			}
			LoreCommandResult result = (paths == null) ? await RunAsync(arguments, OnEvent, cancellationToken) : await RunWithPathsAsync(arguments, paths, OnEvent, cancellationToken);
			result.ThrowIfFailed();
			return entries;
		}

		/// <summary>
		/// Returns which of the given files (repository-relative) exist at a revision with the same content on disk. Lore hashes the local
		/// files for this, whether or not they're in the instance's view.
		/// </summary>
		public async Task<HashSet<string>> GetUnmodifiedPathsAsync(IReadOnlyList<string> paths, string revision, CancellationToken cancellationToken)
		{
			HashSet<string> unmodified = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (paths.Count == 0)
			{
				return unmodified;
			}
			List<string> arguments = new List<string> { "file", "info", "--revision", revision };
			LoreCommandResult result = await RunWithPathsAsync(arguments, paths, ev =>
			{
				if (ev.TagName == "fileInfo" && ev.GetBoolean("isFile") && !ev.GetBoolean("flagModified") && !ev.GetBoolean("flagDeleted") && !ev.GetBoolean("flagAdded"))
				{
					string? path = ev.GetString("path");
					if (path != null)
					{
						unmodified.Add(path);
					}
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			return unmodified;
		}

		/// <summary>
		/// Returns which of the given paths (files or folders, repository-relative) exist at a revision. Doesn't need the paths to be in the
		/// instance's view.
		/// </summary>
		public async Task<HashSet<string>> GetExistingPathsAsync(IReadOnlyList<string> paths, string revision, CancellationToken cancellationToken)
		{
			HashSet<string> existing = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (paths.Count == 0)
			{
				return existing;
			}
			List<string> arguments = new List<string> { "file", "info", "--revision", revision };
			LoreCommandResult result = await RunWithPathsAsync(arguments, paths, ev =>
			{
				if (ev.TagName == "fileInfo")
				{
					string? path = ev.GetString("path");
					if (path != null)
					{
						existing.Add(path);
					}
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			return existing;
		}

		/// <summary>
		/// Resets paths to their content at a revision (default: the current revision), discarding local changes. Also materializes
		/// paths that are newly included by an edited view.
		/// </summary>
		public async Task ResetAsync(IReadOnlyList<string> paths, string? revision, bool purge, CancellationToken cancellationToken)
		{
			List<string> arguments = new List<string> { "reset" };
			if (revision != null)
			{
				arguments.Add("--revision");
				arguments.Add(revision);
			}
			if (purge)
			{
				arguments.Add("--purge");
			}
			await RunWithPathsAsync(arguments, paths, cancellationToken);
		}

		/// <summary>
		/// Marks files as dirty so Lore picks up changes UGS made to them (Lore does not scan the file system on its own)
		/// </summary>
		public Task MarkDirtyAsync(IReadOnlyList<string> paths, CancellationToken cancellationToken)
		{
			return RunWithPathsAsync(new List<string> { "file", "dirty" }, paths, cancellationToken);
		}

		async Task RunWithPathsAsync(List<string> arguments, IReadOnlyList<string> paths, CancellationToken cancellationToken)
		{
			if (paths.Count > 0)
			{
				LoreCommandResult result = await RunWithPathsAsync(arguments, paths, null, cancellationToken);
				result.ThrowIfFailed();
			}
		}

		/// <summary>
		/// Runs a command on a list of paths: on the command line if there are a few, otherwise in a targets file, since long paths can make a
		/// command line too long for Windows (32,767 characters)
		/// </summary>
		async Task<LoreCommandResult> RunWithPathsAsync(List<string> arguments, IReadOnlyList<string> paths, Action<LoreEvent>? eventHandler, CancellationToken cancellationToken)
		{
			FileReference? targetsFile = null;
			try
			{
				if (paths.Count > MaxCommandLinePaths)
				{
					targetsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-targets-{Guid.NewGuid():N}.txt"));
					await FileReference.WriteAllLinesAsync(targetsFile, paths, cancellationToken);
					arguments.Add("--targets");
					arguments.Add(targetsFile.FullName);
				}
				else
				{
					arguments.AddRange(paths);
				}
				return await RunAsync(arguments, eventHandler, cancellationToken);
			}
			finally
			{
				if (targetsFile != null)
				{
					FileUtils.ForceDeleteFile(targetsFile);
				}
			}
		}

		/// <summary>
		/// Clones a repository into a new instance
		/// </summary>
		/// <param name="url">Repository URL (host/repository)</param>
		/// <param name="path">Directory to create the instance in</param>
		/// <param name="viewFile">View filter file, or null for the whole repository</param>
		/// <param name="revision">Revision to sync, or null for the branch's latest</param>
		/// <param name="branch">Branch to clone, or null for the default branch</param>
		/// <param name="bare">Clone without materializing files (for history and lookups only)</param>
		/// <param name="sharedStorePath">Shared store to use, or null for the default shared store</param>
		/// <param name="progress">Receives progress updates</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="replaceDifferent">When cloning into a directory that already holds files, replace files whose content differs
		/// (Lore keeps identical files either way, and otherwise fails on the first file that differs)</param>
		public async Task CloneAsync(string url, DirectoryReference path, FileReference? viewFile, string? revision, string? branch, bool bare, DirectoryReference? sharedStorePath, IProgress<LoreProgress>? progress, CancellationToken cancellationToken, bool replaceDifferent = false)
		{
			List<string> arguments = new List<string> { "clone", url, path.FullName, "--use-shared-store" };
			if (sharedStorePath != null)
			{
				arguments.Add("--shared-store-path");
				arguments.Add(sharedStorePath.FullName);
			}
			if (viewFile != null)
			{
				arguments.Add("--view");
				arguments.Add(viewFile.FullName);
			}
			if (revision != null)
			{
				arguments.Add("--revision");
				arguments.Add(revision);
			}
			if (branch != null && revision == null)
			{
				// lore clone rejects --branch together with --revision; the revision determines the branch
				arguments.Add("--branch");
				arguments.Add(branch);
			}
			if (bare)
			{
				arguments.Add("--bare");
			}
			arguments.Add("--event-interval");
			arguments.Add(ProgressIntervalMs.ToString(CultureInfo.InvariantCulture));

			LoreCli client = replaceDifferent ? new LoreCli(Executable, null, _logger) { GlobalArguments = GlobalArguments.Append("--force").ToArray() } : ForInstance(null);
			LoreCommandResult result = await client.RunAsync(arguments, ev =>
			{
				LoreProgress? update = LoreProgress.FromEvent(ev);
				if (update != null)
				{
					progress?.Report(update);
				}
			}, cancellationToken);
			result.ThrowIfFailed();
		}

		/// <summary>
		/// Gets the id of a repository on its server; fails with "Not authenticated" (16) without a login, and "Not found" (79) for a
		/// repository that doesn't exist or that the user can't see
		/// </summary>
		public async Task<string> GetRepositoryIdAsync(string url, CancellationToken cancellationToken)
		{
			string? id = null;
			LoreCli client = ForInstance(null);
			LoreCommandResult result = await client.RunAsync(new[] { "repository", "info", url }, ev =>
			{
				if (ev.TagName.Equals("repositoryData", StringComparison.Ordinal))
				{
					id ??= ev.GetString("id");
				}
			}, cancellationToken);
			result.ThrowIfFailed();
			return id ?? throw new LoreException(new LoreCommandResult(result.Arguments, result.ExitCode, result.Status, "No repository data in output", result.Duration, result.EventCount));
		}

		/// <summary>
		/// Writes a file's content at a revision to a local file, without syncing it (works for paths outside the view)
		/// </summary>
		public async Task WriteFileAsync(string path, string revision, FileReference outputFile, CancellationToken cancellationToken)
		{
			LoreCommandResult result = await RunAsync(new[] { "file", "write", "--path", path, "--revision", revision, "--output", outputFile.FullName }, null, cancellationToken);
			result.ThrowIfFailed();
		}
	}
}
