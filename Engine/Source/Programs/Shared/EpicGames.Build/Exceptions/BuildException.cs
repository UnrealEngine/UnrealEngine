// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

// This namespace is intentional for backwards compatibility.
// BuildException will eventually be marked Obsolete in favor of BuildLogEventException
namespace UnrealBuildTool
{
	/// <summary>
	/// Base class for exceptions thrown by UnrealBuildTool and AutomationTool
	/// </summary>
	[SuppressMessage("Naming", "CA1724:Type names should not match namespaces", Justification = "Renaming would break public api")]
	public class BuildException : Exception
	{
		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="message">The error message to display.</param>
		public BuildException(string message)
			: base(message)
		{
		}

		/// <summary>
		/// Constructor which wraps another exception
		/// </summary>
		/// <param name="innerException">An inner exception to wrap</param>
		/// <param name="message">The error message to display.</param>
		public BuildException(Exception? innerException, string message)
			: base(message, innerException)
		{
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="format">Formatting string for the error message</param>
		/// <param name="arguments">Arguments for the formatting string</param>
		public BuildException(string format, params object?[] arguments)
			: base(String.Format(format, arguments))
		{
		}

		/// <summary>
		/// Constructor which wraps another exception
		/// </summary>
		/// <param name="innerException">The inner exception being wrapped</param>
		/// <param name="format">Format for the message string</param>
		/// <param name="arguments">Format arguments</param>
		public BuildException(Exception innerException, string format, params object?[] arguments)
			: base(String.Format(format, arguments), innerException)
		{
		}

		/// <summary>
		/// Log BuildException with a provided ILogger
		/// </summary>
		/// <param name="logger">The ILogger to use to log this exception</param>
		public virtual void LogException(ILogger logger)
		{
			logger.LogError(this, "{Ex}", ExceptionUtils.FormatException(this));
			logger.LogDebug(this, "{Ex}", ExceptionUtils.FormatExceptionDetails(this));
		}

		/// <summary>
		/// Returns the string representing the exception. Our build exceptions do not show the callstack since they are used to report known error conditions.
		/// </summary>
		/// <returns>Message for the exception</returns>
		public override string ToString()
		{
			return Message;
		}
	}
}

