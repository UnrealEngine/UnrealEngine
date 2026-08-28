// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Preserves exception details in the text output of the Epic logger.
	/// </summary>
	sealed class ToolboxLoggerProvider : ILoggerProvider
	{
		readonly ILoggerProvider _inner;

		public ToolboxLoggerProvider(ILoggerProvider inner)
		{
			_inner = inner;
		}

		public ILogger CreateLogger(string categoryName) => new ExceptionLogger(_inner.CreateLogger(categoryName));

		public void Dispose() => _inner.Dispose();

		sealed class ExceptionLogger : ILogger
		{
			readonly ILogger _inner;

			public ExceptionLogger(ILogger inner)
			{
				_inner = inner;
			}

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => _inner.BeginScope(state);

			public bool IsEnabled(LogLevel logLevel) => _inner.IsEnabled(logLevel);

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (!IsEnabled(logLevel))
				{
					return;
				}

				// The Epic text sink writes only the formatter result. Keep the original
				// state and exception for structured sinks, and include the stack in text.
				_inner.Log(logLevel, eventId, state, exception, (value, error) => error == null
					? formatter(value, error)
					: $"{formatter(value, error)}{Environment.NewLine}{error}");
			}
		}
	}
}
