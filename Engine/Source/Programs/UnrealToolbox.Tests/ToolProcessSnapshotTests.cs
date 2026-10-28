// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolProcessSnapshotTests
	{
		static string Executable(string directory = "configured") => Path.GetFullPath(Path.Combine(Path.GetTempPath(), "ToolRuntime", directory, "Tool"));

		[Fact]
		public void SameNameAtAnotherPathDoesNotCountAsTheApplication()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Executable("other")) }, false);
			Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[expected]);
		}

		[Fact]
		public void ExactExecutableCountsEvenWhenTheProcessNameChanges()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("renamed", expected) }, false);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
		}

		[Theory]
		[InlineData(true, ToolRuntimeStatus.Running)]
		[InlineData(false, ToolRuntimeStatus.NotRunning)]
		public void ExecutablePathComparisonFollowsThePlatform(bool isWindows, ToolRuntimeStatus expectedStatus)
		{
			string expected = Executable("configured");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Executable("CONFIGURED")) }, isWindows);
			Assert.Equal(expectedStatus, statuses[expected]);
		}

		[Theory]
		[InlineData("Tool", ToolRuntimeStatus.Unknown)]
		[InlineData("Other", ToolRuntimeStatus.NotRunning)]
		[InlineData(null, ToolRuntimeStatus.Unknown)]
		public void InspectionFailuresAffectOnlyPossibleMatches(string? name, ToolRuntimeStatus expectedStatus)
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo(name, null) }, false);
			Assert.Equal(expectedStatus, statuses[expected]);
		}

		[Fact]
		public void ConfirmedProcessRemainsRunningWhenAnotherInstanceCannotBeInspected()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected }, new[]
			{
				new ToolProcessSnapshot.ProcessInfo("Tool", expected),
				new ToolProcessSnapshot.ProcessInfo("Tool", null),
				new ToolProcessSnapshot.ProcessInfo(null, null),
			}, false);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
		}

		[Fact]
		public void PassiveReadersShareOneSnapshotAndSafetyChecksRefreshIt()
		{
			int reads = 0;
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ =>
			{
				Interlocked.Increment(ref reads);
				return Array.Empty<ToolProcessSnapshot.ProcessInfo>();
			});
			Parallel.For(0, 20, _ => snapshot.Observe(false, CancellationToken.None));
			Assert.Equal(1, reads);
			snapshot.Observe(true, CancellationToken.None);
			Assert.Equal(2, reads);
		}

		[Fact]
		public void EnumerationFailureReportsUnknownAndCancellationIsHonoredForCachedReads()
		{
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => throw new Win32Exception(5));
			string expected = Executable();
			Assert.Equal(ToolRuntimeStatus.Unknown, snapshot.Read(new[] { expected }, CancellationToken.None)[expected]);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			Assert.Throws<OperationCanceledException>(() => snapshot.Observe(false, cancellation.Token));
		}

		[Fact]
		public void NativeSnapshotFindsTheCurrentProcessWithoutALaunchRecord()
		{
			string executable = Assert.IsType<string>(Environment.ProcessPath);
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot();
			Assert.Equal(ToolRuntimeStatus.Running, snapshot.Read(new[] { executable }, CancellationToken.None)[executable]);
		}
	}
}
