// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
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
		public void ParentDirectoryJunctionIdentifiesTheRunningApplication()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses an NTFS junction, which needs no symbolic link privilege.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-process-junction-");
			string physicalDirectory = Path.Combine(directory.FullName, "physical");
			string junction = Path.Combine(directory.FullName, "registered");
			try
			{
				Directory.CreateDirectory(physicalDirectory);
				string physicalExecutable = Path.Combine(physicalDirectory, "ChatGPT.exe");
				File.WriteAllText(physicalExecutable, "fixture");
				ProcessStartInfo startInfo = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "cmd.exe"))
				{
					ArgumentList = { "/d", "/c", "mklink", "/J", junction, physicalDirectory },
					UseShellExecute = false,
					CreateNoWindow = true,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
				};
				using Process mklink = Process.Start(startInfo) ?? throw new InvalidOperationException("The junction helper did not start.");
				Assert.True(mklink.WaitForExit(10000), "The junction helper did not exit.");
				Assert.True(mklink.ExitCode == 0, mklink.StandardError.ReadToEnd());
				string registeredExecutable = Path.Combine(junction, "ChatGPT.exe");
				Assert.True(File.Exists(registeredExecutable));
				ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", physicalExecutable) });
				Assert.Equal(ToolRuntimeStatus.Running, snapshot.Read(new[] { registeredExecutable }, CancellationToken.None)[registeredExecutable]);
			}
			finally
			{
				if (Directory.Exists(junction))
				{
					Directory.Delete(junction);
				}
				directory.Delete(true);
			}
		}

		[Fact]
		public void SeparateSameNameFilesDoNotCountAsTheApplication()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-process-separate-");
			try
			{
				string configuredDirectory = Directory.CreateDirectory(Path.Combine(directory.FullName, "configured")).FullName;
				string otherDirectory = Directory.CreateDirectory(Path.Combine(directory.FullName, "other")).FullName;
				string expected = Path.Combine(configuredDirectory, "ChatGPT.exe");
				string other = Path.Combine(otherDirectory, "ChatGPT.exe");
				File.WriteAllText(expected, "fixture");
				File.WriteAllText(other, "fixture");
				ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", other) });
				Assert.Equal(ToolRuntimeStatus.NotRunning, snapshot.Read(new[] { expected }, CancellationToken.None)[expected]);
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public void ExactMatchesStayRunningAndUnrelatedProcessesAreNotResolved()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> exact = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("renamed", expected) }, true,
				_ => throw new InvalidOperationException("The configured executable identity is unavailable."));
			Assert.Equal(ToolRuntimeStatus.Running, exact[expected]);
			IReadOnlyDictionary<string, ToolRuntimeStatus> unrelated = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Path.Combine(Path.GetDirectoryName(expected)!, "Other")) }, true,
				path => path == expected ? path : throw new InvalidOperationException("An unrelated executable needs no final path lookup."));
			Assert.Equal(ToolRuntimeStatus.NotRunning, unrelated[expected]);
		}

		[Fact]
		public void EachRelevantPathIsResolvedOncePerMatch()
		{
			string expected = Executable();
			string other = Executable("other");
			string physical = Executable("physical");
			Dictionary<string, int> calls = new Dictionary<string, int>(ToolProcessSnapshot.PathComparer);
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected, other },
				Enumerable.Repeat(new ToolProcessSnapshot.ProcessInfo("Tool", physical), 20), true, path =>
				{
					calls[path] = calls.GetValueOrDefault(path) + 1;
					return path == expected ? physical : path;
				});
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
			Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[other]);
			Assert.Equal(3, calls.Count);
			Assert.All(calls.Values, count => Assert.Equal(1, count));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void RelevantFinalPathFailureRemainsUnknown(bool configuredPathFails)
		{
			string expected = Executable();
			string processPath = Executable("physical");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", processPath) }, true, path =>
				{
					if (path == (configuredPathFails ? expected : processPath))
					{
						throw new IOException("The relevant executable is unavailable.");
					}
					return path;
				});
			Assert.Equal(ToolRuntimeStatus.Unknown, statuses[expected]);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void FinalPathFailureCannotOverrideAnExactRunningProcess(bool failureFirst)
		{
			string expected = Executable();
			ToolProcessSnapshot.ProcessInfo exact = new ToolProcessSnapshot.ProcessInfo("Tool", expected);
			ToolProcessSnapshot.ProcessInfo other = new ToolProcessSnapshot.ProcessInfo("Tool", Executable("unavailable"));
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				failureFirst ? new[] { other, exact } : new[] { exact, other }, true,
				_ => throw new UnauthorizedAccessException("The candidate cannot be inspected."));
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
		}

		[Fact]
		public void ExactAndAliasedTargetsBothIdentifyTheSameRunningProcess()
		{
			string expected = Executable();
			string physical = Executable("physical");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { physical, expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", physical) }, true, _ => physical);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[physical]);
		}

		[Fact]
		public void FinalPathResolutionDoesNotSwallowCancellation()
		{
			string expected = Executable();
			Assert.Throws<OperationCanceledException>(() => ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Executable("physical")) }, true,
				_ => throw new OperationCanceledException()));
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
