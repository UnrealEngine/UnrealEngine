// Copyright Epic Games, Inc. All Rights Reserved.

using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests;

[TestClass]
public class GlobalSingleInstanceMutexTests
{
	[TestMethod]
	public async Task AcquiringGlobalMutexBlocksCorrectlyAsync()
	{
		const string MutexName = "EpicGames.Build.Tests.UnitTestMutex";
		GlobalSingleInstanceMutex? mutex1 = new(MutexName, true);

		try
		{
			Task mutex2Task = Task.Run(() =>
			{
				using GlobalSingleInstanceMutex mutex2 = new(MutexName, true);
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

	public TestContext TestContext { get; set; }
}
