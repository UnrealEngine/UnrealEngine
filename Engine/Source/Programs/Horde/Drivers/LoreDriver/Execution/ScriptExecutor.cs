// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Artifacts;
using Horde.Common.Rpc;
using HordeCommon.Rpc.Messages;
using JobDriver.Execution;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace LoreDriver.Execution;

/// <summary>
/// Executor which runs a script from a Lore workspace.
/// </summary>
class ScriptExecutor : LoreExecutor
{
	private readonly IWorkspaceMaterializer _workspace;
	private TimeSpan? _timeout;
	private readonly List<string> _artifacts = new();
	private FileReference? _script;

	protected TimeSpan? Timeout => _timeout;
	protected IReadOnlyList<string> Artifacts => _artifacts;

	/// <summary>
	/// Length of one -Timeout= unit. Tests shorten it so that a timeout fires within seconds.
	/// </summary>
	internal TimeSpan TimeoutUnit { get; set; } = TimeSpan.FromMinutes(1);

	public ScriptExecutor(JobExecutorOptions options, IWorkspaceMaterializer workspace, Tracer tracer, ILogger logger, bool trackStepInputs)
		: base(options, workspace, autoSdkWorkspace: null, tracer, logger, trackStepInputs)
	{
		_workspace = workspace;
	}

	public override async Task InitializeAsync(RpcBeginBatchResponse batch, ILogger logger, CancellationToken cancellationToken)
	{
		// The script runs through bash and GNU env's -C option; only Linux agents are supported for now
		if (!OperatingSystem.IsLinux())
		{
			throw new PlatformNotSupportedException("The Script executor only runs on Linux agents; target a Linux agent pool for this stream");
		}

		// In container mode, ExecuteCommandAsync passes only the arguments to the container, so the script would never start
		if (JobOptions.Container?.Enabled is true)
		{
			throw new ArgumentException("The Script executor does not support container mode; turn off the container job option for this stream");
		}

		await base.InitializeAsync(batch, logger, cancellationToken);

		for (int idx = AdditionalArguments.Count - 1; idx >= 0; idx--)
		{
			string argument = AdditionalArguments[idx];
			if (argument.StartsWith("-Timeout=", StringComparison.OrdinalIgnoreCase))
			{
				if (_timeout == null)
				{
					string timeout = argument.Substring("-Timeout=".Length);
					if (!Int32.TryParse(timeout, out int timeoutMinutes) || timeoutMinutes <= 0)
					{
						throw new ArgumentException($"Invalid timeout '{timeout}'");
					}
					_timeout = TimeoutUnit * timeoutMinutes;
				}
				AdditionalArguments.RemoveAt(idx);
			}
			else if (argument.StartsWith("-Artifact=", StringComparison.OrdinalIgnoreCase))
			{
				_artifacts.Insert(0, argument.Substring("-Artifact=".Length));
				AdditionalArguments.RemoveAt(idx);
			}
		}

		// ManagedProcess turns apostrophes into quotes on Linux, and backslashes change how the quoted command line is split
		foreach (string argument in AdditionalArguments)
		{
			if (argument.Contains('\'', StringComparison.Ordinal) || argument.Contains('\\', StringComparison.Ordinal))
			{
				throw new ArgumentException($"Script argument '{argument}' contains an apostrophe or a backslash, which cannot be passed to the script unchanged");
			}
		}

		if (String.IsNullOrEmpty(ScriptFileName))
		{
			throw new ArgumentException("Missing script file name");
		}

		FileReference script = new(Path.GetFullPath(ScriptFileName, _workspace.SyncDir.FullName));
		if (!script.IsUnderDirectory(_workspace.SyncDir) || !FileReference.Exists(script))
		{
			throw new ArgumentException($"Script file '{ScriptFileName}' must exist under {_workspace.SyncDir}");
		}
		if (IsReachedThroughSymlink(_workspace.SyncDir, script))
		{
			throw new ArgumentException($"Script file '{ScriptFileName}' must not be a symlink or be under a symlinked directory");
		}
		_script = script;
	}

	// IsUnderDirectory only compares paths, so a symlink between the workspace and the script could lead outside the workspace
	private static bool IsReachedThroughSymlink(DirectoryReference baseDir, FileReference file)
	{
		if (file.ToFileInfo().LinkTarget != null)
		{
			return true;
		}
		for (DirectoryReference? directory = file.Directory; directory != null && directory != baseDir; directory = directory.ParentDirectory)
		{
			if (directory.ToDirectoryInfo().LinkTarget != null)
			{
				return true;
			}
		}
		return false;
	}

	private async Task<bool> RunScriptAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = Tracer.StartActiveSpan("Script");
		string arguments = String.Join(' ', AdditionalArguments.Select(x => $"\"{x.Replace("\"", "\\\"", StringComparison.Ordinal)}\""));
		using CancellationTokenSource timeoutCancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		if (_timeout is TimeSpan timeout)
		{
			timeoutCancellationSource.CancelAfter(timeout);
		}

		int exitCode = -1;
		try
		{
			exitCode = await ExecuteCommandAsync(step, _workspace.SyncDir, "/usr/bin/env", $"-C \"{_workspace.SyncDir}\" bash \"{_script}\" {arguments}", span, logger, timeoutCancellationSource.Token);
		}
		catch (OperationCanceledException) when (timeoutCancellationSource.IsCancellationRequested && !cancellationToken.IsCancellationRequested)
		{
			logger.LogError("Script timed out after {Timeout}", _timeout);
		}

		// Upload after a timeout too, so that a timed-out job keeps its test results
		await UploadArtifactsAsync(step, logger, cancellationToken);
		return exitCode == 0;
	}

	private async Task UploadArtifactsAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
	{
		foreach (string artifact in _artifacts)
		{
			int separatorIdx = artifact.IndexOf(':', StringComparison.Ordinal);
			if (separatorIdx <= 0 || separatorIdx == artifact.Length - 1)
			{
				logger.LogWarning("Ignoring invalid artifact argument '{Artifact}'", artifact);
				continue;
			}

			string type = artifact[..separatorIdx];
			DirectoryReference directory = new(Path.GetFullPath(artifact[(separatorIdx + 1)..], _workspace.SyncDir.FullName));
			if (!directory.IsUnderDirectory(_workspace.SyncDir))
			{
				logger.LogWarning("Ignoring artifact '{Type}': {Directory} is outside the workspace", type, directory);
				continue;
			}
			if (!DirectoryReference.Exists(directory))
			{
				logger.LogInformation("No files for artifact '{Type}': {Directory} does not exist", type, directory);
				continue;
			}

			// Skip symlinked files and directories, so that an artifact can't pick up files from outside the workspace
			EnumerationOptions options = new() { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint };
			List<FileInfo> files = directory.ToDirectoryInfo().EnumerateFiles("*", options).ToList();
			if (files.Count == 0)
			{
				logger.LogInformation("No files for artifact '{Type}' in {Directory}", type, directory);
				continue;
			}

			await CreateArtifactAsync(step.StepId, new ArtifactName(type), new ArtifactType(type), _workspace.SyncDir, files, logger, cancellationToken);
		}
	}

	/// <inheritdoc/>
	protected override async Task<bool> SetupAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
		=> await RunScriptAsync(step, logger, cancellationToken);

	/// <inheritdoc/>
	/// <remarks>
	/// Steps other than Setup Build exist only when the script added them by writing a graph to $UE_HORDE_GRAPH_UPDATE.
	/// The script runs again for each of them and reads the step name from $UE_HORDE_STEPNAME.
	/// </remarks>
	protected override async Task<bool> ExecuteAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
		=> await RunScriptAsync(step, logger, cancellationToken);
}

/// <summary>
/// Factory for ScriptExecutor.
/// </summary>
class ScriptExecutorFactory : IJobExecutorFactory
{
	private readonly LoreExecutorFactory _loreExecutorFactory;
	private readonly Tracer _tracer;
	private readonly ILoggerFactory _loggerFactory;

	public string Name => "Script";

	public ScriptExecutorFactory(IEnumerable<IWorkspaceMaterializerFactory> materializerFactories, Tracer tracer, ILoggerFactory loggerFactory)
	{
		_loreExecutorFactory = new LoreExecutorFactory(materializerFactories, tracer, loggerFactory);
		_tracer = tracer;
		_loggerFactory = loggerFactory;
	}

	public async Task<JobExecutor> CreateExecutorAsync(RpcAgentWorkspace workspaceInfo, RpcAgentWorkspace? autoSdkWorkspaceInfo, JobExecutorOptions options, CancellationToken cancellationToken)
	{
		IWorkspaceMaterializer? workspaceMaterializer = null;
		try
		{
			workspaceMaterializer = await _loreExecutorFactory.CreateMaterializerAsync(options.JobOptions, workspaceInfo, options.WorkingDir, forAutoSdk: false, cancellationToken);
			return new ScriptExecutor(options, workspaceMaterializer, _tracer, _loggerFactory.CreateLogger<ScriptExecutor>(), LoreExecutor.ShouldCleanupStepInputs(workspaceInfo.Method));
		}
		catch
		{
			workspaceMaterializer?.Dispose();
			throw;
		}
	}
}
