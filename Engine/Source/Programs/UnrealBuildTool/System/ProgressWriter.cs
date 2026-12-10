// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Class to display an incrementing progress percentage. Handles progress markup and direct console output.
	/// </summary>
	public sealed class ProgressWriter : IDisposable
	{
		/// <summary>
		/// Global setting controlling whether to output markup
		/// </summary>
		internal static bool s_writeMarkup = false;

		/// <summary>
		/// Program status reported to the terminal
		/// </summary>
		static readonly ProgramStatus s_programStatus = new();

		/// <summary>
		/// Logger for output
		/// </summary>
		readonly ILogger _logger;

		/// <summary>
		/// The name to include with the status message
		/// </summary>
		readonly string _message;

		/// <summary>
		/// The inner scope object
		/// </summary>
		LogStatusScope? _status;

		/// <summary>
		/// The current progress message
		/// </summary>
		int _currentProgressValue = -1;

		private readonly Lock _lockObject = new();

		/// <summary>
		/// Reports the working state to the terminal
		/// </summary>
		static ProgressWriter()
		{
			s_programStatus.Report(ProgramStatusState.Working);
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inMessage">The message to display before the progress percentage</param>
		/// <param name="inUpdateStatus">Whether to write messages to the console</param>
		/// <param name="inLogger">Logger for output</param>
		public ProgressWriter(string inMessage, bool inUpdateStatus, ILogger inLogger)
		{
			_message = inMessage;
			_logger = inLogger;
			if (inUpdateStatus)
			{
				_status = new LogStatusScope(inMessage);
			}
			Write(0, 100);
		}

		/// <summary>
		/// Write the terminating newline
		/// </summary>
		public void Dispose()
		{
			_status?.Dispose();
			_status = null;
		}

		/// <summary>
		/// Writes the current progress
		/// </summary>
		/// <param name="numerator">Numerator for the progress fraction</param>
		/// <param name="denominator">Denominator for the progress fraction</param>
		public void Write(int numerator, int denominator)
		{
			float progressValueFloat = denominator > 0 ? ((float)numerator / (float)denominator) : 1.0f;
			int progressValue = (int)Math.Round(progressValueFloat * 100.0f);

			if (progressValue != _currentProgressValue)
			{
				lock (_lockObject)
				{
					if (progressValue <= _currentProgressValue)
					{
						return;
					}
					_currentProgressValue = progressValue;

					string progressString = $"{progressValue}%";

					if (s_writeMarkup)
					{
						_logger.LogInformation("@progress '{Message}' {ProgressString}", _message, progressString);
					}
					_status?.SetProgress(progressString);
					s_programStatus.Report(ProgramStatusState.Working, progressValue, _message);
				}
			}
		}

		/// <summary>
		/// Reports the final result of the run to the terminal
		/// </summary>
		/// <param name="result">Result of the run</param>
		internal static void ReportProgramStatus(CompilationResult result)
		{
			s_programStatus.ReportResult(result);
		}
	}
}
