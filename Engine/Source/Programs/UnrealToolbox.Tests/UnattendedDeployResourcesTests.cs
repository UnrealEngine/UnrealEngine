// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class UnattendedDeployResourcesTests
	{
		const string WorkspaceRoot = "fixture-workspace";
		static readonly TimeSpan TestTimeout = TimeSpan.FromSeconds(5);

		[Fact]
		public void Native_disk_query_supports_a_workspace_that_has_not_been_created()
		{
			string workspace = Path.Combine(Path.GetTempPath(), "OnboardDiskQuery", Guid.NewGuid().ToString("N"));
			long available = UnattendedDeployResources.ReadAvailableFreeSpace(workspace);

			Assert.True(available >= 0);
			Assert.False(Directory.Exists(workspace));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void Native_disk_query_does_not_skip_an_existing_file_to_query_its_parent(bool nested)
		{
			string parent = Path.Combine(Path.GetTempPath(), "onboard-disk-file-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(parent);
			string file = Path.Combine(parent, "workspace");
			File.WriteAllText(file, "fixture");
			try
			{
				string workspace = nested ? Path.Combine(file, "child") : file;
				Assert.Throws<IOException>(() => UnattendedDeployResources.ReadAvailableFreeSpace(workspace));
				UnattendedDeployResources resources = new UnattendedDeployResources();
				OnboardRequirementException failure = Assert.Throws<OnboardRequirementException>(() => resources.CheckBeforeLaunch(workspace, CancellationToken.None));
				Assert.Equal(OnboardRequirementKind.Resource, failure.Requirement.Kind);
				Assert.Contains("could not be checked", failure.Message, StringComparison.OrdinalIgnoreCase);
			}
			finally
			{
				File.Delete(file);
				Directory.Delete(parent);
			}
		}

		[Theory]
		[InlineData(32L << 30)]
		[InlineData((32L << 30) + 1)]
		public void Prelaunch_accepts_space_at_or_above_the_deploy_reserve(long available)
		{
			UnattendedDeployResources resources = new UnattendedDeployResources(_ => available, static _ => Task.CompletedTask);

			resources.CheckBeforeLaunch(WorkspaceRoot, CancellationToken.None);
		}

		[Fact]
		public void Prelaunch_low_space_returns_a_resource_requirement()
		{
			UnattendedDeployResources resources = new UnattendedDeployResources(_ => (32L << 30) - 1, static _ => Task.CompletedTask);

			OnboardRequirementException exception = Assert.Throws<OnboardRequirementException>(() =>
				resources.CheckBeforeLaunch(WorkspaceRoot, CancellationToken.None));

			Assert.Equal(OnboardRequirementKind.Resource, exception.Requirement.Kind);
			Assert.Contains(OnboardInputNames.Root, exception.Requirement.Fields);
			Assert.Contains("prepare", exception.Requirement.RecoveryAction, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void Unavailable_drive_check_returns_a_specific_resource_requirement()
		{
			UnattendedDeployResources resources = new UnattendedDeployResources(
				static _ => throw new IOException("Unavailable drive"), static _ => Task.CompletedTask);

			OnboardRequirementException exception = Assert.Throws<OnboardRequirementException>(() =>
				resources.CheckBeforeLaunch(WorkspaceRoot, CancellationToken.None));

			Assert.Equal(OnboardRequirementKind.Resource, exception.Requirement.Kind);
			Assert.Contains("could not be checked", exception.Message, StringComparison.OrdinalIgnoreCase);
			Assert.DoesNotContain("less than 32", exception.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Drive_query_overflow_returns_a_resource_requirement_before_and_during_deployment(bool processStarted)
		{
			PollWait poll = new PollWait();
			ProcessHandle handle = new ProcessHandle();
			UnattendedDeployResources resources = new UnattendedDeployResources(
				static _ => throw new OverflowException("Unsupported free-space value"), poll.WaitAsync);
			OnboardRequirementException exception;
			if (processStarted)
			{
				Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, CancellationToken.None);
				await poll.Started.Task.WaitAsync(TestTimeout);
				poll.Tick.TrySetResult();
				exception = await Assert.ThrowsAsync<OnboardRequirementException>(() => run.WaitAsync(TestTimeout));
				Assert.True(handle.WaitEnded.Task.IsCompleted);
				Assert.Contains("partially changed", exception.Message, StringComparison.OrdinalIgnoreCase);
			}
			else
			{
				exception = Assert.Throws<OnboardRequirementException>(() => resources.CheckBeforeLaunch(WorkspaceRoot, CancellationToken.None));
			}
			Assert.Equal(OnboardRequirementKind.Resource, exception.Requirement.Kind);
			Assert.Contains(OnboardInputNames.Root, exception.Requirement.Fields);
			Assert.Contains("could not be checked", exception.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void Prelaunch_cancellation_does_not_query_the_drive()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			bool queried = false;
			UnattendedDeployResources resources = new UnattendedDeployResources(_ =>
			{
				queried = true;
				return 0;
			}, static _ => Task.CompletedTask);

			OperationCanceledException exception = Assert.Throws<OperationCanceledException>(() =>
				resources.CheckBeforeLaunch(WorkspaceRoot, cancellation.Token));

			Assert.Equal(cancellation.Token, exception.CancellationToken);
			Assert.False(queried);
		}

		[Fact]
		public async Task Normal_space_keeps_waiting_until_the_child_exits()
		{
			ProcessHandle handle = new ProcessHandle();
			PollWait firstPoll = new PollWait();
			PollWait secondPoll = new PollWait();
			int polls = 0;
			int queries = 0;
			UnattendedDeployResources resources = new UnattendedDeployResources(_ =>
			{
				queries++;
				return 32L << 30;
			}, ct => Interlocked.Increment(ref polls) == 1 ? firstPoll.WaitAsync(ct) : secondPoll.WaitAsync(ct));
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, CancellationToken.None);
			try
			{
				await firstPoll.Started.Task.WaitAsync(TestTimeout);
				firstPoll.Tick.TrySetResult();
				await secondPoll.Started.Task.WaitAsync(TestTimeout);
				Assert.False(run.IsCompleted);
				Assert.Equal(1, queries);

				handle.Exit.TrySetResult(17);

				Assert.Equal(17, await run.WaitAsync(TestTimeout));
				Assert.True(secondPoll.Ended.Task.IsCompleted);
				Assert.True(handle.WaitEnded.Task.IsCompleted);
				Assert.False(handle.Disposed);
			}
			finally
			{
				handle.Exit.TrySetResult(17);
				firstPoll.Tick.TrySetResult();
			}
		}

		[Fact]
		public async Task Midrun_low_space_cancels_and_drains_the_process_wait_before_reporting_the_requirement()
		{
			ProcessHandle handle = new ProcessHandle { HoldCleanup = true };
			PollWait poll = new PollWait();
			UnattendedDeployResources resources = new UnattendedDeployResources(_ => (32L << 30) - 1, poll.WaitAsync);
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, CancellationToken.None);
			try
			{
				await poll.Started.Task.WaitAsync(TestTimeout);
				poll.Tick.TrySetResult();
				await handle.CancellationObserved.Task.WaitAsync(TestTimeout);
				Assert.False(run.IsCompleted);

				handle.AllowCleanup.TrySetResult();

				OnboardRequirementException exception = await Assert.ThrowsAsync<OnboardRequirementException>(() => run.WaitAsync(TestTimeout));
				Assert.Equal(OnboardRequirementKind.Resource, exception.Requirement.Kind);
				Assert.Contains("partially changed", exception.Message, StringComparison.OrdinalIgnoreCase);
				Assert.Contains("Free space", exception.Message, StringComparison.OrdinalIgnoreCase);
				Assert.True(poll.Ended.Task.IsCompleted);
				Assert.True(handle.WaitEnded.Task.IsCompleted);
				Assert.False(handle.Disposed);
			}
			finally
			{
				poll.Tick.TrySetResult();
				handle.AllowCleanup.TrySetResult();
				handle.Exit.TrySetResult(0);
			}
		}

		[Fact]
		public async Task Caller_cancellation_is_preserved_and_drains_both_waits()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			ProcessHandle handle = new ProcessHandle();
			PollWait poll = new PollWait();
			UnattendedDeployResources resources = new UnattendedDeployResources(_ => 32L << 30, poll.WaitAsync);
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, cancellation.Token);
			await poll.Started.Task.WaitAsync(TestTimeout);

			await cancellation.CancelAsync();

			OperationCanceledException exception = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => run.WaitAsync(TestTimeout));
			Assert.Equal(cancellation.Token, exception.CancellationToken);
			Assert.True(poll.Ended.Task.IsCompleted);
			Assert.True(handle.WaitEnded.Task.IsCompleted);
			Assert.False(handle.Disposed);
		}

		[Fact]
		public async Task A_child_result_waits_for_cancelled_poll_cleanup_without_sampling_space_after_exit()
		{
			ProcessHandle handle = new ProcessHandle();
			PollWait poll = new PollWait { HoldCleanup = true };
			int queries = 0;
			UnattendedDeployResources resources = new UnattendedDeployResources(_ =>
			{
				queries++;
				return 0;
			}, poll.WaitAsync);
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, CancellationToken.None);
			try
			{
				await poll.Started.Task.WaitAsync(TestTimeout);
				handle.Exit.TrySetResult(0);
				await poll.CancellationObserved.Task.WaitAsync(TestTimeout);
				Assert.False(run.IsCompleted);
				Assert.Equal(0, queries);

				poll.AllowCleanup.TrySetResult();

				Assert.Equal(0, await run.WaitAsync(TestTimeout));
				Assert.True(poll.Ended.Task.IsCompleted);
				Assert.False(handle.Disposed);
			}
			finally
			{
				handle.Exit.TrySetResult(0);
				poll.AllowCleanup.TrySetResult();
			}
		}

		[Fact]
		public async Task A_child_result_during_the_space_query_wins_over_a_later_low_space_result()
		{
			DirectProcessHandle handle = new DirectProcessHandle();
			PollWait poll = new PollWait();
			UnattendedDeployResources resources = new UnattendedDeployResources(_ =>
			{
				handle.Exit.TrySetResult(23);
				return 0;
			}, poll.WaitAsync);
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, CancellationToken.None);
			await poll.Started.Task.WaitAsync(TestTimeout);

			poll.Tick.TrySetResult();

			Assert.Equal(23, await run.WaitAsync(TestTimeout));
			Assert.True(poll.Ended.Task.IsCompleted);
		}

		[Fact]
		public async Task A_child_result_during_a_failed_drive_query_preserves_the_result()
		{
			DirectProcessHandle handle = new DirectProcessHandle();
			PollWait poll = new PollWait();
			UnattendedDeployResources resources = new UnattendedDeployResources(_ =>
			{
				handle.Exit.TrySetResult(0);
				throw new IOException("Drive became unavailable");
			}, poll.WaitAsync);
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, CancellationToken.None);
			await poll.Started.Task.WaitAsync(TestTimeout);

			poll.Tick.TrySetResult();

			Assert.Equal(0, await run.WaitAsync(TestTimeout));
			Assert.True(poll.Ended.Task.IsCompleted);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Cancellation_during_a_failed_drive_query_preserves_the_caller_token(bool processStarted)
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			ProcessHandle handle = new ProcessHandle { HoldCleanup = processStarted };
			PollWait poll = new PollWait();
			UnattendedDeployResources resources = new UnattendedDeployResources(_ =>
			{
				cancellation.Cancel();
				throw new IOException("Drive became unavailable during cancellation.");
			}, poll.WaitAsync);

			if (processStarted)
			{
				Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, cancellation.Token);
				try
				{
					await poll.Started.Task.WaitAsync(TestTimeout);
					poll.Tick.TrySetResult();
					await handle.CancellationObserved.Task.WaitAsync(TestTimeout);
					handle.AllowCleanup.TrySetResult();
					OperationCanceledException error = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => run.WaitAsync(TestTimeout));
					Assert.Equal(cancellation.Token, error.CancellationToken);
					Assert.True(handle.WaitEnded.Task.IsCompleted);
					Assert.True(poll.Ended.Task.IsCompleted);
				}
				finally
				{
					handle.Exit.TrySetResult(0);
					handle.AllowCleanup.TrySetResult();
					poll.Tick.TrySetResult();
					cancellation.Cancel();
				}
			}
			else
			{
				OperationCanceledException error = Assert.ThrowsAny<OperationCanceledException>(() => resources.CheckBeforeLaunch(WorkspaceRoot, cancellation.Token));
				Assert.Equal(cancellation.Token, error.CancellationToken);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task A_cleanup_failure_does_not_replace_the_resource_or_cancellation_requirement(bool cancelled)
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			ProcessHandle handle = new ProcessHandle { HoldCleanup = true, CleanupFailure = new IOException("Wait cleanup failed") };
			PollWait poll = new PollWait();
			UnattendedDeployResources resources = new UnattendedDeployResources(_ => 0, poll.WaitAsync);
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, cancellation.Token);
			try
			{
				await poll.Started.Task.WaitAsync(TestTimeout);
				if (cancelled)
				{
					cancellation.Cancel();
				}
				else
				{
					poll.Tick.TrySetResult();
				}
				await handle.CancellationObserved.Task.WaitAsync(TestTimeout);
				Assert.False(run.IsCompleted);
				handle.AllowCleanup.TrySetResult();
				if (cancelled)
				{
					OperationCanceledException error = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => run.WaitAsync(TestTimeout));
					Assert.True(error.CancellationToken.IsCancellationRequested);
				}
				else
				{
					OnboardRequirementException error = await Assert.ThrowsAsync<OnboardRequirementException>(() => run.WaitAsync(TestTimeout));
					Assert.Equal(OnboardRequirementKind.Resource, error.Requirement.Kind);
				}
				Assert.True(handle.WaitEnded.Task.IsCompleted);
			}
			finally
			{
				handle.AllowCleanup.TrySetResult();
				poll.Tick.TrySetResult();
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Cancellation_callback_failure_still_drains_the_owned_poll_before_reporting_failure(bool cleanupAlsoFails)
		{
			ProcessHandle handle = new ProcessHandle();
			InvalidOperationException callbackFailure = new InvalidOperationException("Poll cancellation failed.");
			PollWait poll = new PollWait
			{
				HoldCleanup = true,
				CancellationFailure = callbackFailure,
				CleanupFailure = cleanupAlsoFails ? new IOException("Poll cleanup failed.") : null,
			};
			UnattendedDeployResources resources = new UnattendedDeployResources(_ => 32L << 30, poll.WaitAsync);
			Task<int> run = resources.WaitForExitAsync(handle, WorkspaceRoot, CancellationToken.None);
			Exception? testFailure = null;
			try
			{
				await poll.Started.Task.WaitAsync(TestTimeout);
				handle.Exit.TrySetResult(17);
				await poll.CancellationObserved.Task.WaitAsync(TestTimeout);
				await Assert.ThrowsAsync<TimeoutException>(() => run.WaitAsync(TimeSpan.FromMilliseconds(100)));
				Assert.False(poll.Ended.Task.IsCompleted);
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				handle.Exit.TrySetResult(17);
				poll.AllowCleanup.TrySetResult();
				try
				{
					AggregateException error = await Assert.ThrowsAsync<AggregateException>(() => run.WaitAsync(TestTimeout));
					Assert.Contains(callbackFailure, error.Flatten().InnerExceptions);
					Assert.True(poll.Ended.Task.IsCompleted);
					Assert.True(handle.WaitEnded.Task.IsCompleted);
					Assert.False(handle.Disposed);
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its wait cleanup both failed.", testFailure, cleanupFailure);
				}
			}
		}

		sealed class ProcessHandle : IAwaitableProcessHandle
		{
			public TaskCompletionSource<int> Exit { get; } = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource CancellationObserved { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource AllowCleanup { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource WaitEnded { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool HoldCleanup { get; init; }
			public Exception? CleanupFailure { get; init; }
			public bool Disposed { get; private set; }

			public async Task<int> WaitForExitAsync(CancellationToken ct)
			{
				try
				{
					return await Exit.Task.WaitAsync(ct);
				}
				catch (OperationCanceledException) when (ct.IsCancellationRequested)
				{
					CancellationObserved.TrySetResult();
					if (HoldCleanup)
					{
						await AllowCleanup.Task;
					}
					if (CleanupFailure != null)
					{
						throw CleanupFailure;
					}
					throw;
				}
				finally
				{
					WaitEnded.TrySetResult();
				}
			}

			public ValueTask DisposeAsync()
			{
				Disposed = true;
				return ValueTask.CompletedTask;
			}
		}

		sealed class PollWait
		{
			public TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource Tick { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource CancellationObserved { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource AllowCleanup { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource Ended { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool HoldCleanup { get; init; }
			public Exception? CancellationFailure { get; init; }
			public Exception? CleanupFailure { get; init; }

			public async Task WaitAsync(CancellationToken ct)
			{
				using CancellationTokenRegistration registration = ct.Register(() =>
				{
					if (CancellationFailure != null)
					{
						throw CancellationFailure;
					}
				});
				Started.TrySetResult();
				try
				{
					await Tick.Task.WaitAsync(ct);
				}
				catch (OperationCanceledException) when (ct.IsCancellationRequested)
				{
					CancellationObserved.TrySetResult();
					if (HoldCleanup)
					{
						await AllowCleanup.Task;
					}
					if (CleanupFailure != null)
					{
						throw CleanupFailure;
					}
					throw;
				}
				finally
				{
					Ended.TrySetResult();
				}
			}
		}

		sealed class DirectProcessHandle : IAwaitableProcessHandle
		{
			public TaskCompletionSource<int> Exit { get; } = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			public Task<int> WaitForExitAsync(CancellationToken ct) => Exit.Task;
			public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		}
	}
}
