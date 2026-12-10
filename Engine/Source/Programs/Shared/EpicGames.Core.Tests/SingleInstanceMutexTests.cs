// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
public class SingleInstanceMutexTests
{
#pragma warning disable CA1849 // Intentionally testing the synchronous code paths.
	[TestMethod]
	public async Task AcquiringGlobalMutexSynchronouslyBlocksCorrectlyAsync()
	{
		const string MutexName = "EpicGames.Build.Tests.UnitTestMutex0";
		IDisposable? mutex1 = SingleInstanceMutex.Acquire(MutexName);

		try
		{
			Task mutex2Task = Task.Run(() =>
			{
				using IDisposable mutex2 = SingleInstanceMutex.Acquire(MutexName);
			}, TestContext.CancellationToken);

			// We should get the delay task back because the mutex 2 task should be blocked acquiring the mutex.
			Task delayTask = Task.Delay(200, TestContext.CancellationToken);
			Task finishedTask = await Task.WhenAny(mutex2Task, delayTask);

			Assert.AreSame(delayTask, finishedTask);

			// Dispose of the first mutex so the second one can acquire it.
			mutex1.Dispose();
			mutex1 = null;

			delayTask = Task.Delay(200, TestContext.CancellationToken);
			finishedTask = await Task.WhenAny(mutex2Task, delayTask);
			await finishedTask;

			// We should get the mutex 2 task as it should have been able to acquire the mutex and free it again.
			Assert.AreSame(mutex2Task, finishedTask);
		}
		finally
		{
			mutex1?.Dispose();
		}
	}
#pragma warning restore CA1849

	[TestMethod]
	public async Task AcquiringGlobalMutexAsynchronouslyBlocksCorrectlyAsync()
	{
		const string MutexName = "EpicGames.Build.Tests.UnitTestMutex1";
		IDisposable? mutex1 = await SingleInstanceMutex.AcquireAsync(MutexName, TestContext.CancellationToken);

		try
		{
			Task<IDisposable> mutex2Task = SingleInstanceMutex.AcquireAsync(MutexName, TestContext.CancellationToken);

			// We should get the delay task back because the mutex 2 task should be blocked acquiring the mutex.
			Task delayTask = Task.Delay(200, TestContext.CancellationToken);
			Task finishedTask = await Task.WhenAny(mutex2Task, delayTask);

			Assert.AreSame(delayTask, finishedTask);

			// Dispose of the first mutex so the second one can acquire it.
			mutex1.Dispose();
			mutex1 = null;

			delayTask = Task.Delay(200, TestContext.CancellationToken);
			finishedTask = await Task.WhenAny(mutex2Task, delayTask);
			await finishedTask;

			// We should get the mutex 2 task as it should have been able to acquire the mutex and free it again.
			Assert.AreSame(mutex2Task, finishedTask);

			(await mutex2Task).Dispose();
		}
		finally
		{
			mutex1?.Dispose();
		}
	}

	[TestMethod]
	public async Task AcquiringGlobalMutexAsynchronouslyCancelsCorrectlyAsync()
	{
		const string MutexName = "EpicGames.Build.Tests.UnitTestMutex2";
		IDisposable? mutex1 = await SingleInstanceMutex.AcquireAsync(MutexName, TestContext.CancellationToken);

		try
		{
			using (CancellationTokenSource cancellationTokenSource = new())
			{
				Task mutex2Task = SingleInstanceMutex.AcquireAsync(MutexName, cancellationTokenSource.Token);

				// We should get the delay task back because the mutex 2 task should be blocked acquiring the mutex.
				Task delayTask = Task.Delay(200, TestContext.CancellationToken);
				Task finishedTask = await Task.WhenAny(mutex2Task, delayTask);

				Assert.AreSame(delayTask, finishedTask);

				await cancellationTokenSource.CancelAsync();

				await Assert.ThrowsAsync<OperationCanceledException>(async () => await mutex2Task);

				// Dispose of the first mutex.
				mutex1.Dispose();
				mutex1 = null;

				// Prove that the task was properly cancelled and we can acquire the mutex now.
				mutex1 = await SingleInstanceMutex.AcquireAsync(MutexName, TestContext.CancellationToken);
			}
		}
		finally
		{
			mutex1?.Dispose();
		}
	}

	[TestMethod]
	public void TryAcquiringGlobalMutex()
	{
		const string MutexName = "EpicGames.Build.Tests.UnitTestMutex3";
		IDisposable? mutex1 = null;
		IDisposable? mutex2 = null;

		try
		{
			bool didAcquire = SingleInstanceMutex.TryAcquire(MutexName, out mutex1);
			Assert.IsTrue(didAcquire);
			Assert.IsNotNull(mutex1);

			didAcquire = SingleInstanceMutex.TryAcquire(MutexName, out mutex2);
			Assert.IsFalse(didAcquire);
			Assert.IsNull(mutex2);
		}
		finally
		{
			mutex1?.Dispose();
			mutex2?.Dispose();
		}
	}

	[TestMethod]
	public async Task DisposingGlobalMutexReleasesOwnershipBeforeReturningAsync()
	{
		for (int iteration = 0; iteration < 32; iteration++)
		{
			string mutexName = $"EpicGames.Core.Tests.DisposeMutex-{Guid.NewGuid():N}";
			// Keep the named object alive and observe it directly. AcquireAsync accepts abandonment.
			using Mutex observer = new(false, mutexName);
			IDisposable mutex = await SingleInstanceMutex.AcquireAsync(mutexName, TestContext.CancellationToken);
			mutex.Dispose();

			bool acquired = false;
			try
			{
#pragma warning disable CA1849 // Check immediate availability and release on this same thread.
				acquired = observer.WaitOne(0);
#pragma warning restore CA1849
				Assert.IsTrue(acquired, "Dispose returned before releasing the mutex.");
			}
			catch (AbandonedMutexException)
			{
				acquired = true;
				Assert.Fail("Dispose abandoned the mutex instead of releasing it.");
			}
			finally
			{
				if (acquired)
				{
					observer.ReleaseMutex();
				}
			}
		}
	}

	[TestMethod]
	public async Task DisposingAcquiredGlobalMutexTwiceIsHarmlessAsync()
	{
		using IDisposable mutex = await SingleInstanceMutex.AcquireAsync($"EpicGames.Core.Tests.DisposeTwice-{Guid.NewGuid():N}", TestContext.CancellationToken);

		// The using declaration disposes it again at scope exit.
		mutex.Dispose();
	}

	[TestMethod]
	public void DisposingUnacquiredGlobalMutexTwiceIsHarmless()
	{
		using SingleInstanceMutex mutex = new();

		// The using declaration disposes it again at scope exit.
		mutex.Dispose();
	}

	public TestContext TestContext { get; set; }
}
