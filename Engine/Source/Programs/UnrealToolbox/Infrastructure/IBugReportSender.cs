// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;

namespace UnrealToolbox
{
	interface IBugReportSender
	{
		string Destination { get; }
		Task<string> SendAsync(BugReportRequest report, CancellationToken cancellationToken);
	}

	sealed class BugReportRequest
	{
		public const int FirstLineCharacterLimit = 81;
		public const int DescriptionCharacterLimit = 4096;

		public string Description { get; }
		public string LogPath { get; }
		public string Diagnostics { get; }

		public BugReportRequest(string description, string logPath, string diagnostics)
		{
			ArgumentException.ThrowIfNullOrWhiteSpace(description);
			ArgumentException.ThrowIfNullOrWhiteSpace(logPath);
			Description = WrapFirstLine(description.Trim());
			if (Description.EnumerateRunes().Count() > DescriptionCharacterLimit)
			{
				throw new ArgumentException("Shorten your message to 4096 characters or fewer.", nameof(description));
			}
			LogPath = logPath;
			Diagnostics = diagnostics;
		}

		internal static string WrapFirstLine(string text)
		{
			int lineEnd = text.AsSpan().IndexOfAny('\r', '\n');
			string firstLine = lineEnd < 0 ? text : text[..lineEnd];
			int[] characters = StringInfo.ParseCombiningCharacters(firstLine);
			return characters.Length > FirstLineCharacterLimit ? text.Insert(characters[FirstLineCharacterLimit], "\n") : text;
		}
	}
}
