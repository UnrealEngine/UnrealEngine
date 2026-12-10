// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase
{
	/// <summary>
	/// Implementation of <see cref="BuildLogEventException"/> that will return a unique exit code.
	/// </summary>
	public class CompilationResultException : BuildLogEventException
	{
		/// <summary>
		/// The exit code associated with this exception
		/// </summary>
		public CompilationResult Result { get; }

		readonly bool _hasMessage = true;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="result">The resulting exit code</param>
		public CompilationResultException(CompilationResult result)
			: base(LogEvent.Create(LogLevel.Error, "{CompilationResult}", result))
		{
			_hasMessage = false;
			Result = result;
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="result">The resulting exit code</param>
		/// <param name="logEvent">Event to construct from</param>
		public CompilationResultException(CompilationResult result, LogEvent logEvent)
			: base(logEvent)
		{
			Result = result;
		}

		/// <summary>
		/// Constructor which wraps another exception
		/// </summary>
		/// <param name="result">The resulting exit code</param>
		/// <param name="innerException">The inner exception</param>
		/// <param name="logEvent">Event to construct from</param>
		public CompilationResultException(CompilationResult result, Exception? innerException, LogEvent logEvent)
			: base(innerException, logEvent)
		{
			Result = result;
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="result">The resulting exit code</param>
		/// <param name="eventId">Event id for the error</param>
		/// <param name="format">Formatting string for the error message</param>
		/// <param name="arguments">Arguments for the formatting string</param>
		public CompilationResultException(CompilationResult result, EventId eventId, string format, params object[] arguments)
			: base(LogEvent.Create(LogLevel.Error, eventId, format, arguments))
		{
			Result = result;
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="result">The resulting exit code</param>
		/// <param name="format">Formatting string for the error message</param>
		/// <param name="arguments">Arguments for the formatting string</param>
		public CompilationResultException(CompilationResult result, string format, params object[] arguments)
			: base(LogEvent.Create(LogLevel.Error, format, arguments))
		{
			Result = result;
		}

		/// <summary>
		/// Constructor which wraps another exception
		/// </summary>
		/// <param name="result">The resulting exit code</param>
		/// <param name="innerException">The inner exception being wrapped</param>
		/// <param name="format">Format for the message string</param>
		/// <param name="arguments">Format arguments</param>
		public CompilationResultException(CompilationResult result, Exception? innerException, string format, params object[] arguments)
			: base(innerException, LogEvent.Create(LogLevel.Error, default, innerException, format, arguments))
		{
			Result = result;
		}

		/// <summary>
		/// Constructor which wraps another exception
		/// </summary>
		/// <param name="result">The resulting exit code</param>
		/// <param name="eventId">Event id for the error</param>
		/// <param name="innerException">Inner exception to wrap</param>
		/// <param name="format">Structured logging format string</param>
		/// <param name="arguments">Argument objects</param>
		public CompilationResultException(CompilationResult result, Exception? innerException, EventId eventId, string format, params object[] arguments)
			: base(innerException, LogEvent.Create(LogLevel.Error, eventId, innerException, format, arguments))
		{
			Result = result;
		}

		/// <inheritdoc/>
		public override void LogException(ILogger logger)
		{
			if (_hasMessage)
			{
				LogEvent logEvent = GetEventWithContext();
				logger.Log(logEvent.Level, logEvent.Id, logEvent, this, (s, e) => s.ToString());
			}
			logger.LogDebug(Event.Id, this, "{Ex}", ExceptionUtils.FormatExceptionDetails(this));
		}
	}
}
