// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase
{
	/// <summary>
	/// Implementation of <see cref="UnrealBuildTool.BuildException"/> that captures a full structured logging event.
	/// </summary>
	/// <param name="innerException">The inner exception</param>
	/// <param name="logEvent">Event to construct from</param>
	public class BuildLogEventException(Exception? innerException, LogEvent logEvent) : UnrealBuildTool.BuildException(innerException, logEvent.ToString())
	{
		/// <summary>
		/// The event object
		/// </summary>
		public LogEvent Event { get; } = logEvent;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="logEvent">Event to construct from</param>
		public BuildLogEventException(LogEvent logEvent)
			: this(null, logEvent)
		{
		}

		/// <inheritdoc/>
		public BuildLogEventException(string format, params object[] arguments)
			: this(LogEvent.Create(LogLevel.Error, format, arguments))
		{
		}

		/// <inheritdoc/>
		public BuildLogEventException(Exception? innerException, string format, params object[] arguments)
			: this(innerException, LogEvent.Create(LogLevel.Error, default, innerException, format, arguments))
		{
		}

		/// <summary>
		/// Constructor which wraps another exception
		/// </summary>
		/// <param name="eventId">Event id for the error</param>
		/// <param name="innerException">Inner exception to wrap</param>
		/// <param name="format">Structured logging format string</param>
		/// <param name="arguments">Argument objects</param>
		public BuildLogEventException(Exception? innerException, EventId eventId, string format, params object[] arguments)
			: this(innerException, LogEvent.Create(LogLevel.Error, eventId, innerException, format, arguments))
		{
		}

		/// <inheritdoc/>
		public override void LogException(ILogger logger)
		{
			logger.Log(Event.Level, Event.Id, Event, this, (s, e) => s.ToString());
			logger.LogDebug(Event.Id, this, "{Ex}", ExceptionUtils.FormatExceptionDetails(this));
		}
	}
}
