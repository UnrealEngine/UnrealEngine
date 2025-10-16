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
		static readonly Regex s_HttpOperationErrorPattern = new Regex(
			@"Error: Operation failed due to a http error: (?<message>.*)\((?<http_error>\d+)\)");

		static readonly Regex s_HttpRequestErrorPattern = new Regex(
			@"HttpClient request failed.*?""error_code"": (?<http_error>\d+)");

		static readonly Regex s_HttpRequestJsonErrorPattern = new Regex(
			@"HttpClient request failed.*? Status: (?<http_error>\d+), Error: \'");

		public LogEventMatch? Match(ILogCursor input)
		{
			// Error: Operation failed due to a http error: Failed putting build part: JupiterSession::PutBuildBlob: HTTP error 504 Gateway Timeout ({"error_code": 504}) (504)
			// HttpClient request failed (session: guid): Url: url, Status: 504, Error: '' (0), Bytes: 0/19 (Up/Down), Elapsed: 1m00s, Response: '{\"error_code\": 504}', Reason: 'Gateway Time-out'
			Match? httpMatch;
			if (input.TryMatch(s_HttpOperationErrorPattern, out httpMatch) || input.TryMatch(s_HttpRequestErrorPattern, out httpMatch) || input.TryMatch(s_HttpRequestJsonErrorPattern, out httpMatch))
			{
				LogEventBuilder builder = new LogEventBuilder(input);
				string httpError = httpMatch.Groups["http_error"].Value;

				// http error codes that we will retry
				if (httpError is "502" or "504")
				{
					return builder.ToMatch(LogEventPriority.High, LogLevel.Information, KnownLogEvents.ZenCli_Event);
				}
			}

			return null;
		}
	}
}

