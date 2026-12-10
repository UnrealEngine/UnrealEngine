// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace EpicGames.LogMatchers
{
	/// <summary>
	/// Matcher for docker errors
	/// </summary>
	internal partial class DockerEventMatcher : ILogEventMatcher
	{
		[GeneratedRegex(": no space left on device$")]
		private static partial Regex NoSpaceRegex();

		[GeneratedRegex(@"^update-alternatives: warning:")]
		private static partial Regex UpdateAlternativesRegex();

		[GeneratedRegex(@"^ERROR: failed to load ref: [a-z0-9]+: not found$")]
		private static partial Regex MissingCacheRefRegex();

		/// <inheritdoc/>
		public LogEventMatch? Match(ILogCursor cursor)
		{
			if (cursor.IsMatch(NoSpaceRegex()))
			{
				LogEventBuilder builder = new(cursor);
				return builder.ToMatch(LogEventPriority.Normal, LogLevel.Error, KnownLogEvents.Systemic_OutOfDiskSpace);
			}
			if (cursor.IsMatch(UpdateAlternativesRegex()))
			{
				LogEventBuilder builder = new(cursor);
				return builder.ToMatch(LogEventPriority.Normal, LogLevel.Information, KnownLogEvents.Systemic_Docker);
			}
			if (cursor.IsMatch(MissingCacheRefRegex()))
			{
				// BuildKit can rebuild missing cache references and still complete successfully.
				LogEventBuilder builder = new(cursor);
				return builder.ToMatch(LogEventPriority.Normal, LogLevel.Information, KnownLogEvents.Systemic_Docker);
			}
			return null;
		}
	}
}
