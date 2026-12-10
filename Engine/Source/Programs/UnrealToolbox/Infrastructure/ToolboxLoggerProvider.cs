// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Adds diagnostic context while preserving structured events for the process-owned Epic logger.
	/// </summary>
	sealed class ToolboxLoggerProvider : ILoggerProvider
	{
		readonly ILogger _inner;
		readonly ToolboxSentry _sentry;
		readonly LoggerExternalScopeProvider _scopes = new LoggerExternalScopeProvider();

		public ToolboxLoggerProvider(ILogger inner, ToolboxSentry? sentry = null)
		{
			_inner = inner;
			_sentry = sentry ?? ToolboxSentry.Disabled;
		}

		public ILogger CreateLogger(string categoryName) => new ExceptionLogger(_inner, _scopes, categoryName, _sentry);

		// Program owns the shared logger and its files across application lifetimes.
		public void Dispose() { }

		internal static string FormatMessage(DateTimeOffset timestamp, LogLevel level, string category, string message, Exception? exception)
		{
			string prefix = FormattableString.Invariant($"[{timestamp:O}] [{level}] [{category}] ");
			string text = exception == null ? message : $"{message}{Environment.NewLine}{exception}";
			return prefix + text.ReplaceLineEndings("\n").Replace("\n", "\n" + prefix, StringComparison.Ordinal);
		}

		sealed class ExceptionLogger : ILogger
		{
			readonly ILogger _inner;
			readonly ToolboxSentry _sentry;
			readonly string _category;
			readonly LoggerExternalScopeProvider _scopes;

			public ExceptionLogger(ILogger inner, LoggerExternalScopeProvider scopes, string category, ToolboxSentry sentry)
			{
				_inner = inner;
				_category = category;
				_sentry = sentry;
				_scopes = scopes;
			}

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => _scopes.Push(state);

			public bool IsEnabled(LogLevel logLevel) => _inner.IsEnabled(logLevel) || _sentry.IsLogEnabled(_category, logLevel);

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (!IsEnabled(logLevel))
				{
					return;
				}

				// Epic scopes are shared across threads. Capture .NET scopes on this event instead.
				LogEvent source = LogEvent.FromState(logLevel, eventId, state, exception, formatter);
				// LogEvent JSON omits the UTC kind. Avoid converting its timestamp from local time.
				DateTimeOffset timestamp = new DateTimeOffset(DateTime.SpecifyKind(source.Time, DateTimeKind.Utc));
				LogEvent logEvent = new LogEvent(source.Time, source.Frame, source.Level, source.Id, source.LineIndex, source.LineCount,
					source.Message, source.Format, new[] { new KeyValuePair<string, object?>("Category", _category) }, source.Exception);
				if (source.Properties != null)
				{
					logEvent.AddProperties(source.Properties);
				}
				_scopes.ForEachScope((scope, entry) =>
				{
					if (scope is IEnumerable<KeyValuePair<string, object?>> properties)
					{
						entry.AddProperties(properties);
					}
				}, logEvent);
				if (_inner.IsEnabled(logLevel))
				{
					// Keep caller formatting outside the logging I/O failure boundary.
					string text = FormatMessage(timestamp, logLevel, _category, formatter(state, exception), exception);
					try
					{
						_inner.Log(logLevel, eventId, logEvent, exception, (_, _) => text);
					}
					catch (Exception error) when (error is IOException or UnauthorizedAccessException)
					{
						// Diagnostic I/O failures must not interrupt application work or Sentry forwarding.
					}
				}
				_sentry.CaptureLog(_category, logEvent, exception);
			}
		}
	}
}
