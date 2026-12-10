// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class MsiInvocationTests
	{
		const string ProductCodeD = "11111111-2222-4333-8444-555555555555";
		const string ProductCodeB = "{11111111-2222-4333-8444-555555555555}";

		[Fact]
		public void InstallCommandUsesSystemMsiexecAndExactPackageArguments()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows Installer executable resolution.");

			FileReference packageFile = new FileReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "sample.msi"));

			ToolCommand command = MsiInvocation.CreateInstallCommand(packageFile);

			Assert.Equal(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "msiexec.exe"), command.FileName);
			Assert.True(Path.IsPathFullyQualified(command.FileName));
			Assert.Equal(new[] { "/I", packageFile.FullName, "/norestart" }, command.Arguments);
		}

		[Fact]
		public void UninstallCommandUsesCanonicalProductCodeAndExactArguments()
		{
			ToolCommand command = MsiInvocation.CreateUninstallCommand(ProductCodeB);

			Assert.Equal(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "msiexec.exe"), command.FileName);
			Assert.Equal(new[] { "/x", ProductCodeB, "/norestart" }, command.Arguments);
		}

		[Fact]
		public void UninstallCommandCanonicalizesDProductCode()
		{
			ToolCommand command = MsiInvocation.CreateUninstallCommand(ProductCodeD);

			Assert.Equal(new[] { "/x", ProductCodeB, "/norestart" }, command.Arguments);
		}

		[Fact]
		public void InvalidUninstallProductCodeIsRejected()
		{
			Assert.Throws<ArgumentException>(() => MsiInvocation.CreateUninstallCommand("not-a-product-code"));
		}

		[Fact]
		public async Task ExitCode1602IsReportedAsCancellation()
		{
			MsiProcessResult result = await MsiInvocation.RunProcessAsync(
				CancellationToken.None,
				() => true,
				() => Task.CompletedTask,
				() => { },
				() => 1602);

			Assert.True(result.ProcessStarted);
			Assert.True(result.TerminalExitObserved);
			Assert.True(result.Cancelled);
			Assert.Equal(1602, result.ExitCode);
			Assert.Null(result.Failure);
		}

		[Fact]
		public async Task FalseStartIsReportedAsFailure()
		{
			MsiProcessResult result = await MsiInvocation.RunProcessAsync(
				CancellationToken.None,
				() => false,
				() => Task.CompletedTask,
				() => { },
				() => 0);

			Assert.False(result.ProcessStarted);
			Assert.False(result.TerminalExitObserved);
			Assert.False(result.Cancelled);
			Assert.Null(result.ExitCode);
			Assert.IsType<InvalidOperationException>(result.Failure);
		}

		[Fact]
		public async Task UacDismissalStartExceptionIsReportedAsCancellation()
		{
			Win32Exception expected = new Win32Exception(1223);

			MsiProcessResult result = await MsiInvocation.RunProcessAsync(
				CancellationToken.None,
				() => throw expected,
				() => Task.CompletedTask,
				() => { },
				() => 0);

			Assert.False(result.ProcessStarted);
			Assert.False(result.TerminalExitObserved);
			Assert.True(result.Cancelled);
			Assert.Null(result.ExitCode);
			Assert.Same(expected, result.Failure);
		}

		[Fact]
		public async Task OrdinaryStartExceptionIsReportedAsFailure()
		{
			InvalidOperationException expected = new InvalidOperationException("start failed");

			MsiProcessResult result = await MsiInvocation.RunProcessAsync(
				CancellationToken.None,
				() => throw expected,
				() => Task.CompletedTask,
				() => { },
				() => 0);

			Assert.False(result.ProcessStarted);
			Assert.False(result.TerminalExitObserved);
			Assert.False(result.Cancelled);
			Assert.Same(expected, result.Failure);
		}

		[Fact]
		public async Task CancellationBeforeStartDoesNotInvokeProcess()
		{
			CancellationTokenSource cancellationSource = new CancellationTokenSource();
			cancellationSource.Cancel();
			bool startCalled = false;

			MsiProcessResult result = await MsiInvocation.RunProcessAsync(
				cancellationSource.Token,
				() =>
				{
					startCalled = true;
					return true;
				},
				() => Task.CompletedTask,
				() => { },
				() => 0);

			Assert.False(startCalled);
			Assert.False(result.ProcessStarted);
			Assert.False(result.TerminalExitObserved);
			Assert.True(result.Cancelled);
			Assert.Null(result.ExitCode);
			Assert.Null(result.Failure);
		}

		[Fact]
		public async Task CancellationAfterStartStillWaitsForTerminalExit()
		{
			CancellationTokenSource cancellationSource = new CancellationTokenSource();
			TaskCompletionSource<bool> waitForExit = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			bool waitCalled = false;

			Task<MsiProcessResult> resultTask = MsiInvocation.RunProcessAsync(
				cancellationSource.Token,
				() => true,
				() =>
				{
					waitCalled = true;
					return waitForExit.Task;
				},
				() => { },
				() => 0);

			cancellationSource.Cancel();
			Assert.False(resultTask.IsCompleted);
			waitForExit.SetResult(true);
			MsiProcessResult result = await resultTask;

			Assert.True(waitCalled);
			Assert.True(result.ProcessStarted);
			Assert.True(result.TerminalExitObserved);
			Assert.False(result.Cancelled);
			Assert.Equal(0, result.ExitCode);
		}

		[Fact]
		public async Task AsyncWaitFailureFallsBackToSynchronousWaitUntilExit()
		{
			TaskCompletionSource<bool> asyncWaitStarted = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> asyncWaitFailure = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> synchronousWaitEntered = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> synchronousWaitRelease = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);

			Task<MsiProcessResult> resultTask = MsiInvocation.RunProcessAsync(
				CancellationToken.None,
				() => true,
				() =>
				{
					asyncWaitStarted.SetResult(true);
					return asyncWaitFailure.Task;
				},
				() =>
				{
					synchronousWaitEntered.SetResult(true);
					synchronousWaitRelease.Task.GetAwaiter().GetResult();
				},
				() => 0);

			await asyncWaitStarted.Task;
			asyncWaitFailure.SetException(new InvalidOperationException("async wait failed"));
			await synchronousWaitEntered.Task;
			Assert.False(resultTask.IsCompleted);
			synchronousWaitRelease.SetResult(true);

			MsiProcessResult result = await resultTask;

			Assert.True(result.ProcessStarted);
			Assert.True(result.TerminalExitObserved);
			Assert.Equal(0, result.ExitCode);
			Assert.Null(result.Failure);
		}

		[Fact]
		public async Task BothWaitFailuresReturnStartedUnobservedExitWithAggregateFailure()
		{
			InvalidOperationException asyncFailure = new InvalidOperationException("async wait failed");
			InvalidOperationException synchronousFailure = new InvalidOperationException("sync wait failed");
			CancellationTokenSource cancellationSource = new CancellationTokenSource();

			MsiProcessResult result = await MsiInvocation.RunProcessAsync(
				cancellationSource.Token,
				() =>
				{
					cancellationSource.Cancel();
					return true;
				},
				() => Task.FromException(asyncFailure),
				() => throw synchronousFailure,
				() => 0);

			Assert.True(result.ProcessStarted);
			Assert.False(result.TerminalExitObserved);
			Assert.False(result.Cancelled);
			Assert.Null(result.ExitCode);
			AggregateException aggregate = Assert.IsType<AggregateException>(result.Failure);
			Assert.Contains(asyncFailure, aggregate.InnerExceptions);
			Assert.Contains(synchronousFailure, aggregate.InnerExceptions);
		}

		[Fact]
		public async Task ExitCodeRetrievalFailureIsReportedAfterTerminalExit()
		{
			InvalidOperationException expected = new InvalidOperationException("exit code failed");

			MsiProcessResult result = await MsiInvocation.RunProcessAsync(
				CancellationToken.None,
				() => true,
				() => Task.CompletedTask,
				() => { },
				() => throw expected);

			Assert.True(result.ProcessStarted);
			Assert.True(result.TerminalExitObserved);
			Assert.False(result.Cancelled);
			Assert.Null(result.ExitCode);
			Assert.Same(expected, result.Failure);
		}
	}
}
