// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using UnrealGameSync.P4X;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The output of p4x as it writes it to a pipe: log lines end with a line feed, its status line is rewritten after a
/// carriage return
/// </summary>
public class P4XOutputParserTests
{
	/// <summary>
	/// Log lines and statuses are told apart, without the terminal's escape sequences
	/// </summary>
	[Fact]
	public void SplitsLinesAndStatuses()
	{
		List<string> lines = [];
		List<string> statuses = [];
		P4XOutputParser parser = new P4XOutputParser(lines.Add, statuses.Add);

		parser.Append("\x1b[?25l");
		parser.Append("\rListing the files...\x1b[K");
		parser.Append("\rDownloading 10 files\x1b[K");
		parser.Append("\rSynced to 61000000\x1b[K\n");
		parser.Append("\r\x1b[K");
		parser.Append("\rOperation Succeeded (1.2s)\x1b[K\n\x1b[?25h");
		parser.Flush();

		Assert.Equal(["Synced to 61000000", "Operation Succeeded (1.2s)"], lines);
		Assert.Equal(["Listing the files...", "Downloading 10 files"], statuses);
	}

	/// <summary>
	/// Text split anywhere between reads makes the same lines
	/// </summary>
	[Fact]
	public void JoinsPieces()
	{
		List<string> lines = [];
		List<string> statuses = [];
		P4XOutputParser parser = new P4XOutputParser(lines.Add, statuses.Add);

		foreach (char character in "\rDownloading\x1b[K\rSynced to 5 (é)\x1b[K\n")
		{
			parser.Append([character]);
		}
		parser.Flush();

		Assert.Equal(["Downloading"], statuses);
		Assert.Equal(["Synced to 5 (é)"], lines);
	}

	/// <summary>
	/// The standard output of p4x is in text mode, so a pipe gets "\r\n" for each line feed: still the end of a log line,
	/// also when the "\r" and the "\n" come in separate reads
	/// </summary>
	[Fact]
	public void TreatsCarriageReturnLineFeedAsLineEnd()
	{
		List<string> lines = [];
		List<string> statuses = [];
		P4XOutputParser parser = new P4XOutputParser(lines.Add, statuses.Add);

		foreach (char character in "\rSyncing E:\\devel\\fn2\x1b[K\r\n\rPreparing the change\x1b[K\rOperation Succeeded (0.886 s)\x1b[K\r\n")
		{
			parser.Append([character]);
		}
		parser.Flush();

		Assert.Equal(["Syncing E:\\devel\\fn2", "Operation Succeeded (0.886 s)"], lines);
		Assert.Equal(["Preparing the change"], statuses);
	}

	/// <summary>
	/// Text after the last line feed is a line once the output ends
	/// </summary>
	[Fact]
	public void FlushesLastLine()
	{
		List<string> lines = [];
		P4XOutputParser parser = new P4XOutputParser(lines.Add, _ => { });
		parser.Append("The p4x service isn't running");
		Assert.Empty(lines);
		parser.Flush();
		Assert.Equal(["The p4x service isn't running"], lines);
	}
}
