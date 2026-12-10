// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the read side of a journey's output (Decision 9): <c>output.log</c> is the sole source every reader goes to,
	/// live or long finished, so the read opens the file the way a live journey's own writer leaves room for
	/// (<c>FileShare.ReadWrite</c>) and survives the partial last line a batched flush can leave behind.
	/// </summary>
	public class JourneyOutputReaderTests
	{
		[Fact]
		public void A_journey_with_no_log_reads_empty()
		{
			using TempDirectory journeyDir = new TempDirectory();

			// A journey has no folder at all until it starts running (D-A-17), so an absent log is the normal pre-run
			// state, not a fault.
			Assert.Empty(JourneyOutputReader.Read(journeyDir.Root));
		}

		[Fact]
		public void The_lines_read_back_in_order_with_the_stream_that_wrote_them()
		{
			using TempDirectory journeyDir = new TempDirectory();
			Write(journeyDir, new OutputLine("first", OutputSource.StdOut), new OutputLine("second", OutputSource.StdErr));

			Assert.Equal(
				new[] { new OutputLine("first", OutputSource.StdOut), new OutputLine("second", OutputSource.StdErr) },
				JourneyOutputReader.Read(journeyDir.Root));
		}

		[Fact]
		public void A_half_written_last_line_costs_that_line_and_not_the_log()
		{
			using TempDirectory journeyDir = new TempDirectory();
			Write(journeyDir, new OutputLine("first", OutputSource.StdOut));

			// What a flush landing mid-line leaves on disk: a truncated JSON object with no newline after it.
			string truncated = JsonSerializer.Serialize(new OutputLine("second", OutputSource.StdOut), UnrealOnboardJson.LogOptions);
			File.AppendAllText(JourneyPaths.OutputLog(journeyDir.Root).FullName, truncated[..(truncated.Length / 2)]);

			Assert.Equal(new[] { "first" }, JourneyOutputReader.Read(journeyDir.Root).Select(line => line.Text));
		}

		[Fact]
		public void A_log_its_journey_still_holds_open_for_writing_is_readable()
		{
			using TempDirectory journeyDir = new TempDirectory();

			// The live case: the running journey's own writer holds the file open, exactly as JourneyExecution's log does
			// between flushes. A read that does not share write access cannot open it at all.
			using StreamWriter writer = new StreamWriter(JourneyPaths.OutputLog(journeyDir.Root).FullName, append: true);
			writer.WriteLine(JsonSerializer.Serialize(new OutputLine("live", OutputSource.StdOut), UnrealOnboardJson.LogOptions));
			writer.Flush();

			Assert.Equal(new[] { "live" }, JourneyOutputReader.Read(journeyDir.Root).Select(line => line.Text));
		}

		static void Write(TempDirectory journeyDir, params OutputLine[] lines)
			=> File.WriteAllLines(
				JourneyPaths.OutputLog(journeyDir.Root).FullName,
				lines.Select(line => JsonSerializer.Serialize(line, UnrealOnboardJson.LogOptions)));

		// A throwaway journey folder, cleaned up on dispose.
		sealed class TempDirectory : IDisposable
		{
			public DirectoryReference Root { get; }

			public TempDirectory()
			{
				Root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-outputlog-{Guid.NewGuid():N}"));
				DirectoryReference.CreateDirectory(Root);
			}

			public void Dispose()
			{
				try
				{
					Directory.Delete(Root.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}
	}
}
