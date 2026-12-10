// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync
{
	/// <summary>
	/// An operation on the workspace other than a sync, run the way syncs are: in the background, holding the workspace's lock, with its
	/// progress and output shown, and cancellable. Lore mode's commands (UnrealGameSync.Lore.LoreModeCommands) run this way in the GUI,
	/// as they do in the command line tool.
	/// </summary>
	public sealed class WorkspaceOperation
	{
		/// <summary>
		/// What it's doing, for the status panel (eg. "Switching to Lore mode")
		/// </summary>
		public string Name { get; }

		/// <summary>
		/// Progress shown while it runs
		/// </summary>
		public ProgressValue Progress { get; } = new ProgressValue();

		/// <summary>
		/// Runs it, on a background thread, with the logger of the workspace's log
		/// </summary>
		public Func<WorkspaceOperation, ILogger, CancellationToken, Task> Body { get; }

		/// <summary>
		/// Called on the main thread once it ended, with null if it succeeded, else what stopped it (an OperationCanceledException if it was cancelled)
		/// </summary>
		public Action<WorkspaceOperation, Exception?> Completed { get; }

		/// <summary>
		/// Whether cancelling it was asked for (it still cleans up before completing)
		/// </summary>
		public bool CancelRequested { get; internal set; }

		readonly Stopwatch _timer = Stopwatch.StartNew();

		/// <summary>
		/// Time since it started, for the status panel
		/// </summary>
		public TimeSpan Elapsed => _timer.Elapsed;

		/// <summary>
		/// Formats a duration as the sync's progress shows it: 0:38, 12:05, 1:02:10
		/// </summary>
		public static string FormatElapsed(TimeSpan elapsed)
		{
			return (elapsed.TotalHours >= 1) ? $"{(int)elapsed.TotalHours}:{elapsed.Minutes:00}:{elapsed.Seconds:00}" : $"{(int)elapsed.TotalMinutes}:{elapsed.Seconds:00}";
		}

		/// <summary>
		/// Constructor
		/// </summary>
		public WorkspaceOperation(string name, Func<WorkspaceOperation, ILogger, CancellationToken, Task> body, Action<WorkspaceOperation, Exception?> completed)
		{
			Name = name;
			Body = body;
			Completed = completed;
		}
	}

	public sealed class Workspace : IDisposable
	{
		public IPerforceSettings PerforceSettings { get; }
		readonly WorkspaceStateWrapper _stateWrapper;
		public ReadOnlyWorkspaceState State { get; private set; }
		public WorkspaceStateWrapper StateWrapper => _stateWrapper;
		public ProjectInfo Project { get; }
		public DirectoryReference RootDir => _stateWrapper.RootDir;

		public SynchronizationContext SynchronizationContext { get; }
		public WorkspaceLock Lock { get; }
		readonly ILogger _logger;

		bool Syncing => _currentUpdate != null;

		WorkspaceUpdate? _currentUpdate;

		// An operation other than a sync, while one runs (see WorkspaceOperation)
		WorkspaceOperation? _currentOperation;
#pragma warning disable CA2213 // Disposed when the operation completes
		CancellationTokenSource? _operationCancellationSource;
#pragma warning restore CA2213

		public event Action<WorkspaceUpdateContext, WorkspaceUpdateResult, string>? OnUpdateComplete;

		public event Action<ReadOnlyWorkspaceState>? OnStateChanged;

		readonly IAsyncDisposer _asyncDisposer;

		public Workspace(IPerforceSettings perforceSettings, ProjectInfo project, WorkspaceStateWrapper stateWrapper, ConfigFile projectConfigFile, IReadOnlyList<string>? projectStreamFilter, ILogger logger, IServiceProvider serviceProvider)
		{
			PerforceSettings = perforceSettings;
			Project = project;
			_stateWrapper = stateWrapper;
			_stateWrapper.OnModified += OnStateChangedInternal;
			State = stateWrapper.Current;

			Lock = new WorkspaceLock(project.LocalRootPath);
			Lock.OnChange += OnLockChangedInternal;

			SynchronizationContext = SynchronizationContext.Current!;
			_logger = logger;
			_asyncDisposer = serviceProvider.GetRequiredService<IAsyncDisposer>();

			ProjectConfigFile = projectConfigFile;
			ProjectStreamFilter = projectStreamFilter;
		}

		public bool IsExternalSyncActive() => Lock.IsLockedByOtherProcess();

		public void ModifyState(Action<WorkspaceState> action)
		{
			_stateWrapper.Modify(x =>
			{
				x.ResetForProject(Project);
				action(x);
			});
		}

		private void OnLockChangedInternal(bool locked)
		{
			SynchronizationContext.Post(OnLockChangedInternalMainThread, null);
		}

		private void OnLockChangedInternalMainThread(object? obj)
		{
			OnStateChanged?.Invoke(State);
		}

		private void OnStateChangedInternal(ReadOnlyWorkspaceState state)
		{
			SynchronizationContext.Post(x => OnStateChangedInternalMainThread(state), null);
		}

		private void OnStateChangedInternalMainThread(ReadOnlyWorkspaceState state)
		{
			State = state.ResetForProject(Project);
			OnStateChanged?.Invoke(state);
		}

		public void Dispose()
		{
			CancelUpdate();
			if (_prevUpdateTask != null)
			{
				_prevUpdateTask = _prevUpdateTask.ContinueWith(x => FinishDispose(), TaskScheduler.Default);
				_asyncDisposer.Add(_prevUpdateTask);
			}
			else
			{
				FinishDispose();
			}
		}

		void FinishDispose()
		{
			_stateWrapper.Dispose();
			Lock.Dispose();
		}

		public ConfigFile ProjectConfigFile
		{
			get; private set;
		}

		public IReadOnlyList<string>? ProjectStreamFilter
		{
			get; private set;
		}

#pragma warning disable CA2213 // warning CA2213: 'Workspace' contains field '_prevCancellationSource' that is of IDisposable type 'CancellationTokenSource?', but it is never disposed. Change the Dispose method on 'Workspace' to call Close or Dispose on this field.
		CancellationTokenSource? _prevCancellationSource;
#pragma warning restore CA2213
		Task _prevUpdateTask = Task.CompletedTask;

		public void Update(WorkspaceUpdateContext context)
		{
			if (_currentOperation != null)
			{
				throw new InvalidOperationException($"Can't sync while '{_currentOperation.Name}' is running.");
			}
			CancelUpdate();

			Task prevUpdateTaskCopy = _prevUpdateTask;

			WorkspaceUpdate update = new WorkspaceUpdate(context);
			_currentUpdate = update;

			CancellationTokenSource cancellationSource = new CancellationTokenSource();
			_prevCancellationSource = cancellationSource;
			_prevUpdateTask = Task.Run(() => UpdateWorkspaceMini(update, prevUpdateTaskCopy, cancellationSource.Token));
		}

		public void CancelUpdate()
		{
			// Cancel the current task. We actually terminate the operation asynchronously, but we can signal the cancellation and 
			// send a cancelled event, then wait for the heavy lifting to finish in the new update task.
			if (_prevCancellationSource != null)
			{
				CancellationTokenSource prevCancellationSourceCopy = _prevCancellationSource;
				prevCancellationSourceCopy.Cancel();
				_prevUpdateTask = _prevUpdateTask.ContinueWith(task => prevCancellationSourceCopy.Dispose(), TaskScheduler.Default);
				_prevCancellationSource = null;
			}
			if (_currentUpdate != null)
			{
				CompleteUpdate(_currentUpdate, WorkspaceUpdateResult.Canceled, "Cancelled");
			}

			// An operation cleans up as it stops (eg. a takeover puts the files back as they were), and only completes once it has
			if (_currentOperation != null && _operationCancellationSource != null)
			{
				_currentOperation.CancelRequested = true;
				_operationCancellationSource.Cancel();
			}
		}

		/// <summary>
		/// The operation running on the workspace, if any (see <see cref="Run"/>)
		/// </summary>
		public WorkspaceOperation? CurrentOperation => _currentOperation;

		/// <summary>
		/// Runs an operation on the workspace, as a sync runs: in the background once anything running before has finished, holding the
		/// workspace's lock, with its output in the workspace's log. Its Completed callback runs on the main thread.
		/// </summary>
		public void Run(WorkspaceOperation operation)
		{
			if (IsBusy())
			{
				throw new InvalidOperationException("The workspace is busy.");
			}

			Task prevUpdateTaskCopy = _prevUpdateTask;
			CancellationTokenSource cancellationSource = new CancellationTokenSource();
			_currentOperation = operation;
			_operationCancellationSource = cancellationSource;
			_prevUpdateTask = Task.Run(() => RunOperationAsync(operation, prevUpdateTaskCopy, cancellationSource.Token));
		}

		async Task RunOperationAsync(WorkspaceOperation operation, Task prevUpdateTask, CancellationToken cancellationToken)
		{
			await prevUpdateTask;

			Exception? error = null;
			if (!await Lock.TryAcquireAsync())
			{
				error = new InvalidOperationException("Another process (a sync from the command line?) is using this workspace; try again once it's done.");
			}
			else
			{
				try
				{
					await operation.Body(operation, _logger, cancellationToken);
				}
				catch (Exception ex)
				{
					error = ex;
				}
				finally
				{
					await Lock.ReleaseAsync();
				}
			}
			SynchronizationContext.Post(x => CompleteOperation(operation, error), null);
		}

		void CompleteOperation(WorkspaceOperation operation, Exception? error)
		{
			if (_currentOperation == operation)
			{
				_currentOperation = null;
				_operationCancellationSource?.Dispose();
				_operationCancellationSource = null;
				operation.Completed(operation, error);
			}
		}

		async Task UpdateWorkspaceMini(WorkspaceUpdate update, Task prevUpdateTask, CancellationToken cancellationToken)
		{
			if (prevUpdateTask != null)
			{
				await prevUpdateTask;
			}

			WorkspaceUpdateContext context = update.Context;
			context.ProjectConfigFile = ProjectConfigFile;
			context.ProjectStreamFilter = ProjectStreamFilter;

			string statusMessage;
			WorkspaceUpdateResult result = WorkspaceUpdateResult.FailedToSync;

			if (!await Lock.TryAcquireAsync())
			{
				statusMessage = "Command line sync already in progress";
				_logger.LogError("Another process is already syncing this workspace.");
			}
			else
			{
				try
				{
					(result, statusMessage) = await update.ExecuteAsync(PerforceSettings, Project, _stateWrapper, _logger, cancellationToken);
					if (result != WorkspaceUpdateResult.Success)
					{
						_logger.LogError("{Message}", statusMessage);
					}
				}
				catch (OperationCanceledException)
				{
					statusMessage = "Canceled.";
					_logger.LogError("Canceled.");
				}
				catch (Exception ex)
				{
					statusMessage = "Failed with exception - " + ex.ToString();
					_logger.LogError(ex, "Failed with exception");
				}
				finally
				{
					await Lock.ReleaseAsync();
				}
			}

			ProjectConfigFile = context.ProjectConfigFile;
			ProjectStreamFilter = context.ProjectStreamFilter;

			SynchronizationContext.Post(x => CompleteUpdate(update, result, statusMessage), null);
		}

		void CompleteUpdate(WorkspaceUpdate update, WorkspaceUpdateResult result, string statusMessage)
		{
			if (_currentUpdate == update)
			{
				WorkspaceUpdateContext context = update.Context;

				ModifyState(x =>
				{
					if (result == WorkspaceUpdateResult.Canceled)
					{
						x.LastSyncChangeNumber = update.Context.ChangeNumber;
						x.LastSyncResult = WorkspaceUpdateResult.Canceled;
						x.LastSyncResultMessage = null;
						x.LastSyncTime = null;
						x.LastSyncDurationSeconds = 0;
						x.LastSyncEditorArchive = "0";
					}
					x.SetLastSyncState(result, context, statusMessage);
				});

				_currentUpdate = null;

				OnUpdateComplete?.Invoke(context, result, statusMessage);
			}
		}

		public Dictionary<string, string> GetVariables(BuildConfig editorConfig, int? overrideChange = null, int? overrideCodeChange = null)
		{
			FileReference editorReceiptFile = ConfigUtils.GetEditorReceiptFile(Project, ProjectConfigFile, editorConfig);

			TargetReceipt? editorReceipt;
			if (!ConfigUtils.TryReadEditorReceipt(Project, editorReceiptFile, out editorReceipt))
			{
				editorReceipt = ConfigUtils.CreateDefaultEditorReceipt(Project, ProjectConfigFile, editorConfig);
			}

			Dictionary<string, string> variables = ConfigUtils.GetWorkspaceVariables(Project, overrideChange ?? State.CurrentChangeNumber, overrideCodeChange ?? State.CurrentCodeChangeNumber, editorReceipt, ProjectConfigFile, PerforceSettings);
			return variables;
		}

		public bool IsBusy()
		{
			return Syncing || _currentOperation != null;
		}

		public int CurrentChangeNumber => State.CurrentChangeNumber;

		public int PendingChangeNumber => _currentUpdate?.Context?.ChangeNumber ?? CurrentChangeNumber;

		public string ClientName => PerforceSettings.ClientName!;

		public Tuple<string, float> CurrentProgress => _currentUpdate?.CurrentProgress ?? _currentOperation?.Progress.Current ?? new Tuple<string, float>("", 0.0f);
	}
}
