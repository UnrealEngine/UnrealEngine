// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
#pragma warning disable CA1001 // Cancellation source is disposed by the task itself
		internal class DeploymentTask
#pragma warning restore CA1001
		{
			public ToolDeploymentInfo Deployment { get; }
			public bool UsesCustomManagedRoot { get; }
			public bool IsAutomaticUpdate { get; }
			public bool IsCompleted => _task.IsCompleted;

			CancellationTokenSource? _cancellationSource;
			readonly Task _task;

			internal DeploymentTask(ToolDeploymentInfo deployment, Func<CancellationToken, Task> func, DeploymentTask? lastDeploymentTask, bool usesCustomManagedRoot, bool isAutomaticUpdate = false, Func<Func<Task>, Task>? taskRunner = null)
			{
				Deployment = deployment;
				UsesCustomManagedRoot = usesCustomManagedRoot;
				IsAutomaticUpdate = isAutomaticUpdate;

				CancellationTokenSource cancellationSource = new CancellationTokenSource();
				TaskCompletionSource startGate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				Func<Func<Task>, Task> runTask = taskRunner ?? (task => Task.Run(task, CancellationToken.None));
				_task = runTask(async () =>
				{
					await startGate.Task;
					await RunAsync(func, lastDeploymentTask, cancellationSource);
				});

				_cancellationSource = cancellationSource;
				startGate.TrySetResult();
			}

			async Task RunAsync(Func<CancellationToken, Task> func, DeploymentTask? lastDeploymentTask, CancellationTokenSource cancellationSource)
			{
				CancellationToken cancellationToken = cancellationSource!.Token;
				try
				{
					if (lastDeploymentTask != null)
					{
						lastDeploymentTask.Cancel();
						await lastDeploymentTask.WaitAsync(CancellationToken.None);
					}
					await func(cancellationToken);
				}
				catch (OperationCanceledException)
				{
				}
				finally
				{
					lock (_task)
					{
						cancellationSource.Dispose(); // Note; the instance passed into this function, not the class member.
						_cancellationSource = null;
					}
				}
			}

			public Task WaitAsync(CancellationToken cancellationToken)
				=> _task.WaitAsync(cancellationToken);

			public void Cancel()
			{
				lock (_task)
				{
					_cancellationSource?.Cancel();
					_cancellationSource = null;
				}
			}
		}
	}
}
