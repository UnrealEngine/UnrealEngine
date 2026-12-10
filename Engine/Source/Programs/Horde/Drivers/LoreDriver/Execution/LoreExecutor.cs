// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Specialized;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Web;
using EpicGames.Core;
using Horde.Common.Rpc;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using JobDriver.Execution;
using JobDriver.Utility;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace LoreDriver.Execution;

/// <summary>
/// Executor which syncs workspaces from Lore using materializers
/// </summary>
class LoreExecutor : JobExecutor
{
	public const string Name = "Lore";

	private DirectoryReference? _sharedStorageDir;
	private readonly IWorkspaceMaterializer _workspace;
	private readonly IWorkspaceMaterializer? _autoSdkWorkspace;
	private readonly bool _trackStepInputs;

	public LoreExecutor(JobExecutorOptions options, IWorkspaceMaterializer workspace, IWorkspaceMaterializer? autoSdkWorkspace, Tracer tracer, ILogger logger, bool trackStepInputs)
		: base(options, tracer, logger)
	{
		_workspace = workspace;
		_autoSdkWorkspace = autoSdkWorkspace;
		_trackStepInputs = trackStepInputs;
	}

	/// <summary>
	/// Whether step inputs are tracked and cleaned up for a workspace method string. On unless the string has cleanupStepInputs=false.
	/// </summary>
	internal static bool ShouldCleanupStepInputs(string? method)
	{
		if (String.IsNullOrEmpty(method))
		{
			return true;
		}

		NameValueCollection nameValues = HttpUtility.ParseQueryString(method);
		return !String.Equals(nameValues["cleanupStepInputs"], "false", StringComparison.OrdinalIgnoreCase);
	}

	protected override void Dispose(bool disposing)
	{
		if (disposing)
		{
			_workspace.Dispose();
			_autoSdkWorkspace?.Dispose();
		}

		base.Dispose(disposing);
	}

	public override async Task InitializeAsync(RpcBeginBatchResponse batch, ILogger logger, CancellationToken cancellationToken)
	{
		using TelemetrySpan span = Tracer.StartActiveSpan($"{nameof(LoreExecutor)}.{nameof(InitializeAsync)}");
		await base.InitializeAsync(batch, logger, cancellationToken);

		// Validate change number (matches WorkspaceExecutor)
		if (Batch.Change == 0)
		{
			throw new WorkspaceMaterializationException("Jobs with an empty change number are not supported");
		}

		// Setup and sync the AutoSDK workspace
		if (_autoSdkWorkspace != null)
		{
			SyncOptions syncOptions = new();
			await _autoSdkWorkspace.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, syncOptions, cancellationToken);
		}

		// Sync the regular workspace
		{
			await _workspace.SyncAsync(Batch.Change, Batch.PreflightChange, new SyncOptions(), cancellationToken);

			// Remove any cached BuildGraph manifests
			DeleteCachedBuildGraphManifests(_workspace.SyncDir, logger);
		}

		// Remove all the local settings directories
		DeleteEngineUserSettings(logger);

		// Get the temp storage directory
		if (!String.IsNullOrEmpty(Batch.TempStorageDir))
		{
			string escapedStreamName = Regex.Replace(Batch.StreamName, "[^a-zA-Z0-9_-]", "+");
			_sharedStorageDir = DirectoryReference.Combine(new DirectoryReference(Batch.TempStorageDir), escapedStreamName, $"CL {Batch.Change} - Job {JobId}");
			CopyAutomationTool(_sharedStorageDir, _workspace.SyncDir, logger);
		}

		// Set any non-materializer specific environment variables for jobs
		EnvVars["IsBuildMachine"] = "1";
		EnvVars["uebp_LOCAL_ROOT"] = GetUnrealRootDirectoryFromWorkspace(_workspace.SyncDir).FullName;
		EnvVars["uebp_BuildRoot_P4"] = Batch.StreamName;
		EnvVars["uebp_BuildRoot_Escaped"] = Batch.StreamName.Replace('/', '+');
		EnvVars["uebp_CL"] = Batch.Change.ToString();
		EnvVars["uebp_CodeCL"] = Batch.CodeChange.ToString();
		EnvVars["UE_HORDE_CHANGE"] = Batch.Change.ToString();
		EnvVars["UE_HORDE_COMMITID"] = Batch.CommitId;
		EnvVars["UE_HORDE_PREFLIGHT_COMMITID"] = Batch.PreflightCommitId;

		// Copy environment variables from the materializer
		foreach ((string key, string value) in _workspace.EnvironmentVariables)
		{
			EnvVars[key] = value;
		}

		if (_workspace is LoreMaterializer { LoreDirectory: string loreDirectory } loreMaterializer)
		{
			// Lore found on PATH is only added when missing, so it can't shadow tools the agent type or step put earlier on PATH
			(loreMaterializer.LoreDirectoryIsFromPath ? PathSuffixDirectories : PathPrefixDirectories).Add(loreDirectory);
		}

		if (_autoSdkWorkspace != null)
		{
			EnvVars["UE_SDKS_ROOT"] = _autoSdkWorkspace.SyncDir.FullName;
		}
	}

	internal static void DeleteEngineUserSettings(ILogger logger)
	{
		if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
		{
			DirectoryReference? appDataDir = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData);
			if (appDataDir != null)
			{
				string[] dirNames = { "Unreal Engine", "UnrealEngine", "UnrealEngineLauncher", "UnrealHeaderTool", "UnrealPak" };
				DeleteEngineUserSettings(appDataDir, dirNames, logger);
			}
		}
		else if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
		{
			string? homeDir = Environment.GetEnvironmentVariable("HOME");
			if (!String.IsNullOrEmpty(homeDir))
			{
				string[] dirNames = { "Library/Preferences/Unreal Engine", "Library/Application Support/Epic" };
				DeleteEngineUserSettings(new DirectoryReference(homeDir), dirNames, logger);
			}
		}
	}

	private static void DeleteEngineUserSettings(DirectoryReference baseDir, string[] subDirNames, ILogger logger)
	{
		foreach (string subDirName in subDirNames)
		{
			DirectoryReference settingsDir = DirectoryReference.Combine(baseDir, subDirName);
			if (DirectoryReference.Exists(settingsDir))
			{
				logger.LogInformation("Removing local settings directory ({SettingsDir})...", settingsDir);
				try
				{
					FileUtils.ForceDeleteDirectory(settingsDir, usePosixFallback: true, logger);
				}
				catch (Exception ex)
				{
					logger.LogWarning(ex, "Error while deleting directory.");
				}
			}
		}
	}

	/// <inheritdoc/>
	protected override async Task<bool> SetupAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
	{
		// Loop back to JobExecutor's SetupAsync again, but with workspace and shared storage dir set
		DirectoryReference workspaceDir = _workspace.SyncDir;
		return await SetupAsync(step, workspaceDir, _workspace.IsPerforceWorkspace, _workspace.GetLogger(logger), cancellationToken);
	}

	/// <inheritdoc/>
	protected override async Task<bool> ExecuteAsync(JobStepInfo step, ILogger logger, CancellationToken cancellationToken)
	{
		// Loop back to JobExecutor's ExecuteAsync again, but with workspace and shared storage dir set
		DirectoryReference workspaceDir = _workspace.SyncDir;
		return await ExecuteAsync(step, workspaceDir, _workspace.IsPerforceWorkspace, _workspace.GetLogger(logger), cancellationToken);
	}

	/// <inheritdoc/>
	protected override bool ShouldTrackStepInputs => _trackStepInputs;

	/// <inheritdoc/>
	protected override async Task FilterExtractedFilesAsync(ILogger logger, CancellationToken cancellationToken)
	{
		if (ExtractedStepInputFiles.Count == 0)
		{
			return;
		}

		// Files the materializer does not take out of the set are deleted by the base FinalizeAsync
		int preserved = await _workspace.PreserveTrackedFilesAsync(ExtractedStepInputFiles, logger, cancellationToken);
		if (preserved > 0)
		{
			logger.LogInformation("Removed {Count} step input files from cleanup: the materializer restored or kept them.", preserved);
		}
	}

	/// <inheritdoc/>
	public override async Task FinalizeAsync(ILogger logger, CancellationToken cancellationToken)
	{
		DirectoryReference workspaceDir = _workspace.SyncDir;
		await ExecuteLeaseCleanupScriptAsync(workspaceDir, logger);
		await TerminateProcessesAsync(TerminateCondition.AfterBatch, logger);

		if (_autoSdkWorkspace != null)
		{
			await _autoSdkWorkspace.FinalizeAsync(cancellationToken);
		}

		// Handle step inputs before finalizing the workspace, while it is as the job left it
		try
		{
			await base.FinalizeAsync(logger, cancellationToken);
		}
		finally
		{
			await _workspace.FinalizeAsync(cancellationToken);
		}
	}
}

/// <summary>
/// Factory for LoreExecutor
/// </summary>
class LoreExecutorFactory : IJobExecutorFactory
{
	private readonly IEnumerable<IWorkspaceMaterializerFactory> _materializerFactories;
	private readonly Tracer _tracer;
	private readonly ILoggerFactory _loggerFactory;

	public string Name => LoreExecutor.Name;

	public LoreExecutorFactory(IEnumerable<IWorkspaceMaterializerFactory> materializerFactories, Tracer tracer, ILoggerFactory loggerFactory)
	{
		_materializerFactories = materializerFactories;
		_tracer = tracer;
		_loggerFactory = loggerFactory;
	}

	public async Task<JobExecutor> CreateExecutorAsync(RpcAgentWorkspace workspaceInfo, RpcAgentWorkspace? autoSdkWorkspaceInfo, JobExecutorOptions options, CancellationToken cancellationToken)
	{
		IWorkspaceMaterializer? workspaceMaterializer = null;
		IWorkspaceMaterializer? autoSdkMaterializer = null;
		try
		{
			workspaceMaterializer = await CreateMaterializerAsync(options.JobOptions, workspaceInfo, options.WorkingDir, forAutoSdk: false, cancellationToken);
			if (autoSdkWorkspaceInfo != null)
			{
				autoSdkMaterializer = await CreateMaterializerAsync(options.JobOptions, autoSdkWorkspaceInfo, options.WorkingDir, forAutoSdk: true, cancellationToken);
			}

			return new LoreExecutor(options, workspaceMaterializer, autoSdkMaterializer, _tracer, _loggerFactory.CreateLogger<LoreExecutor>(), LoreExecutor.ShouldCleanupStepInputs(workspaceInfo.Method));
		}
		catch
		{
			autoSdkMaterializer?.Dispose();
			workspaceMaterializer?.Dispose();
			throw;
		}
	}

	internal async Task<IWorkspaceMaterializer> CreateMaterializerAsync(RpcJobOptions jobOptions, RpcAgentWorkspace workspaceInfo, DirectoryReference workspaceDir, bool forAutoSdk, CancellationToken cancellationToken)
	{
		// Default to Lore materializer
		string name = LoreMaterializer.TypeName;

		// Allow override via workspace method query string
		if (!String.IsNullOrEmpty(workspaceInfo.Method))
		{
			NameValueCollection nameValues = HttpUtility.ParseQueryString(workspaceInfo.Method);
			string? materializerName = nameValues["name"];
			if (materializerName != null)
			{
				name = materializerName;
			}
		}

		// Allow override via job options (matches WorkspaceExecutorFactory)
		if (!String.IsNullOrEmpty(jobOptions.WorkspaceMaterializer))
		{
			name = jobOptions.WorkspaceMaterializer;
		}

		foreach (IWorkspaceMaterializerFactory materializerFactory in _materializerFactories)
		{
			IWorkspaceMaterializer? materializer = await materializerFactory.CreateMaterializerAsync(name, workspaceInfo, workspaceDir, forAutoSdk, cancellationToken);
			if (materializer != null)
			{
				return materializer;
			}
		}
		throw new ArgumentException($"Unable to find materializer type '{name}'");
	}
}
