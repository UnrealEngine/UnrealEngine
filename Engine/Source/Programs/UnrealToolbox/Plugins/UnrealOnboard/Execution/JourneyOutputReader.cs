// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Reads a journey's output back from its <c>output.log</c> — what an earlier process's run left on disk. Read once,
/// when a past journey is loaded from its folder, to seed the <see cref="Journey.Output"/> its readers subscribe to; a
/// journey this process holds has its output in that store already and is never read from disk.
/// </summary>
static class JourneyOutputReader
{
	/// <summary>
	/// The lines <c>output.log</c> holds, in the order they were written. Empty when there is no log yet: a journey has
	/// no folder at all until it starts running (D-A-17).
	/// </summary>
	public static IReadOnlyList<OutputLine> Read(DirectoryReference journeyDir)
	{
		FileReference file = JourneyPaths.OutputLog(journeyDir);
		if (!FileReference.Exists(file))
		{
			return Array.Empty<OutputLine>();
		}

		// FileShare.ReadWrite: a running journey holds its log open for writing, and a read that does not share write
		// access cannot open the file at all — the live case is the common one, not the exception.
		List<OutputLine> lines = new List<OutputLine>();
		using FileStream stream = new FileStream(file.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
		using StreamReader reader = new StreamReader(stream);
		while (reader.ReadLine() is string text)
		{
			if (text.Length == 0)
			{
				continue;
			}
			try
			{
				if (JsonSerializer.Deserialize<OutputLine>(text, UnrealOnboardJson.LogOptions) is OutputLine line)
				{
					lines.Add(line);
				}
			}
			catch (JsonException)
			{
				// A line the writer's batching left half-written, or a corrupt one, costs that line and not the whole log.
			}
		}
		return lines;
	}
}
