// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics;
using System.Threading.Tasks;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ProgramTests
	{
		[Fact]
		public void CloseWaitsForRunningInstanceToReleaseInstalledFiles()
		{
			string mutexName = $"UnrealToolbox-Test-{Guid.NewGuid()}";
			using SingleInstanceMutex runningInstance = new SingleInstanceMutex(mutexName);
			Assert.True(runningInstance.Wait(TimeSpan.Zero));

			Task<bool> closeTask = Task.Run(() => Program.WaitForCurrentInstanceToExit(mutexName, TimeSpan.FromSeconds(5)));
			try
			{
				Assert.False(closeTask.Wait(TimeSpan.FromMilliseconds(100)));

				runningInstance.Release();
				Assert.True(closeTask.Result);
			}
			finally
			{
				runningInstance.Release();
			}
		}

		[Fact]
		public void CloseDoesNotCompleteWhileTheRunningProcessIsStillAlive()
		{
			using Process runningProcess = Process.GetCurrentProcess();

			bool exited = Program.WaitForCurrentInstanceToExit(
				$"UnrealToolbox-Test-{Guid.NewGuid()}",
				TimeSpan.FromMilliseconds(100),
				new[] { runningProcess });

			Assert.False(exited);
		}
	}
}
