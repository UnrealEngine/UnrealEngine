// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Trace listeners")]
	public class ProgramLoggingTests
	{
		public static bool IsWindows => OperatingSystem.IsWindows();

		[Theory(Skip = "Uses Windows mandatory file locking.", SkipUnless = nameof(IsWindows))]
		[InlineData("Log.txt")]
		[InlineData("Log.json")]
		public void LockedLogBackupDoesNotPreventStartupOrLoseExistingLogs(string lockedFileName)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("ToolboxLogStartupTests-");
			try
			{
				string textLog = Path.Combine(directory.FullName, "Log.txt");
				string jsonLog = Path.Combine(directory.FullName, "Log.json");
				File.WriteAllText(textLog, "Previous text log");
				File.WriteAllText(jsonLog, "Previous JSON log");
				string output;
				using (FileStream lockedLog = File.Open(Path.Combine(directory.FullName, lockedFileName), FileMode.Open, FileAccess.Read, FileShare.Read))
				{
					output = CaptureOutput(() => Program.OpenApplicationLogs(() => Log.AddFileWriter("Startup logging regression", new FileReference(textLog))));
				}

				Assert.Contains("Unable to open application log files", output, StringComparison.Ordinal);
				Assert.Contains("System.IO.IOException", output, StringComparison.Ordinal);
				Assert.Contains(Directory.EnumerateFiles(directory.FullName, "Log*.txt"), file => File.ReadAllText(file) == "Previous text log");
				Assert.Contains(Directory.EnumerateFiles(directory.FullName, "Log*.json"), file => File.ReadAllText(file) == "Previous JSON log");
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void LogAccessDenialDoesNotPreventStartupAndReportsTheFailure()
		{
			UnauthorizedAccessException failure = new UnauthorizedAccessException("Log directory is not writable.");
			string output = CaptureOutput(() => Program.OpenApplicationLogs(() => throw failure));

			Assert.Contains("Unable to open application log files", output, StringComparison.Ordinal);
			Assert.Contains("System.UnauthorizedAccessException", output, StringComparison.Ordinal);
			Assert.Contains(failure.Message, output, StringComparison.Ordinal);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void InitialLogWriteFailureRemovesTheWriterAndPreservesRemainingSinks(bool failOnDispose)
		{
			FailingLogWriter writer = new FailingLogWriter { FailOnDispose = failOnDispose };
			using TextWriterTraceListener failedListener = new TextWriterTraceListener(writer);
			try
			{
				string output = CaptureOutput(() =>
				{
					Program.OpenApplicationLogs(() =>
					{
						Trace.Listeners.Add(failedListener);
						Log.Logger.LogInformation("Initializing application logs.");
					});

					Assert.DoesNotContain(failedListener, Trace.Listeners.Cast<TraceListener>());
					Assert.True(writer.IsDisposed);
					Log.Logger.LogInformation("Logging after startup recovery.");
				});

				Assert.Contains("Unable to open application log files", output, StringComparison.Ordinal);
				Assert.Contains("Initial log flush failed.", output, StringComparison.Ordinal);
				Assert.Contains("Logging after startup recovery.", output, StringComparison.Ordinal);
				if (failOnDispose)
				{
					Assert.Contains("Log writer disposal failed.", output, StringComparison.Ordinal);
				}
			}
			finally
			{
				Trace.Listeners.Remove(failedListener);
				writer.FailOnDispose = false;
			}
		}

		[Fact]
		public void SuccessfulLogInitializationKeepsItsWriter()
		{
			using StringWriter output = new StringWriter();
			using TextWriterTraceListener listener = new TextWriterTraceListener(output);
			try
			{
				Program.OpenApplicationLogs(() => Trace.Listeners.Add(listener));
				Assert.Contains(listener, Trace.Listeners.Cast<TraceListener>());
				Log.Logger.LogInformation("Logging after successful initialization.");
				Assert.Contains("Logging after successful initialization.", output.ToString(), StringComparison.Ordinal);
			}
			finally
			{
				Trace.Listeners.Remove(listener);
			}
		}

		[Fact]
		public void UnexpectedLogInitializationFailuresStillPropagate()
		{
			InvalidOperationException failure = new InvalidOperationException("Unexpected initialization failure.");

			Assert.Same(failure, Assert.Throws<InvalidOperationException>(() => Program.OpenApplicationLogs(() => throw failure)));
		}

		static string CaptureOutput(Action action)
		{
			using StringWriter output = new StringWriter();
			using TextWriterTraceListener listener = new TextWriterTraceListener(output);
			Trace.Listeners.Add(listener);
			try
			{
				action();
				return output.ToString();
			}
			finally
			{
				Trace.Listeners.Remove(listener);
			}
		}

		sealed class FailingLogWriter : StringWriter
		{
			public bool FailOnDispose { get; set; }
			public bool IsDisposed { get; private set; }

			public override void Flush() => throw new IOException("Initial log flush failed.");

			protected override void Dispose(bool disposing)
			{
				base.Dispose(disposing);
				if (disposing)
				{
					IsDisposed = true;
					if (FailOnDispose)
					{
						throw new IOException("Log writer disposal failed.");
					}
				}
			}
		}
	}
}
