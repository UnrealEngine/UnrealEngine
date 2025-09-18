// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Text.RegularExpressions;

#nullable enable

namespace AutomationUtils.Matchers
{
	/// <summary>
	/// Matcher log output from zen cli in plain progress
	/// </summary>
	class ZenCliEventMatcher : ILogEventMatcher
	{
		static readonly Regex s_pattern = new Regex(
			@"\[.*\]\s?\[(?<severity>warning|error|info)\]\s?(\[(?<file>\S+)\:(?<line>\d+)\])?(?<message>.*)");

		static readonly Regex s_HttpErrorPattern = new Regex(
			@"Error: Operation failed due to a http error: (?<message>.*)\((?<http_error>\d+)\)");
		public LogEventMatch? Match(ILogCursor input)
		{
			// Disabling log matching as we want to exclusivley rely on exit code to determine if the zen cli invoke failed.
			// Ideally we could annotate these lines without impact process success state in Horde
			/*if (input.TryMatch(s_pattern, out Match? match))
			{
				LogEventBuilder builder = new LogEventBuilder(input);
				builder.Annotate(match.Groups["severity"], LogEventMarkup.Severity);
				string file = match.Groups["file"].Value;
				string line = match.Groups["line"].Value;
				if (!string.IsNullOrEmpty(file) && !string.IsNullOrEmpty(line))
				{
					builder.AnnotateSourceFile(match.Groups["file"], "");
					builder.Annotate(match.Groups["line"], LogEventMarkup.LineNumber);
				}

				LogLevel level = match.Groups["severity"].Value switch
				{
					"error" => LogLevel.Warning,
					"warning" => LogLevel.Information, // we do not want to annotate warnings from zencli as warnings as that causes too much noise - handled retries are warnings but failed retries are already errors
					_ => LogLevel.Information,
				};

				return builder.ToMatch(LogEventPriority.High, level, KnownLogEvents.ZenCli_Event);
			}*/

			// Error: Operation failed due to a http error: Failed putting build part: JupiterSession::PutBuildBlob: HTTP error 504 Gateway Timeout ({"error_code": 504}) (504)
			if (input.TryMatch(s_HttpErrorPattern, out Match? httpMatch))
			{
				LogEventBuilder builder = new LogEventBuilder(input);
				string httpErrorString = httpMatch.Groups["http_error"].Value;
				int httpError = int.Parse(httpErrorString);

				// http error codes that we will retry
				if (httpError is 502 or 504)
				{
					return builder.ToMatch(LogEventPriority.High, LogLevel.Warning, KnownLogEvents.ZenCli_Event);
				}
			}

			return null;
		}
	}
}

