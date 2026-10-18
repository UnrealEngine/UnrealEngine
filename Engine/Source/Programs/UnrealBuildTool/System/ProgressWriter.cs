// Copyright Epic Games, Inc. All Rights Reserved.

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
		internal static bool s_bWriteMarkup = false;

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
		/// Constructor
		/// </summary>
		/// <param name="InMessage">The message to display before the progress percentage</param>
		/// <param name="bInUpdateStatus">Whether to write messages to the console</param>
		/// <param name="InLogger">Logger for output</param>
		public ProgressWriter(string InMessage, bool bInUpdateStatus, ILogger InLogger)
		{
			_message = InMessage;
			_logger = InLogger;
			if (bInUpdateStatus)
			{
				_status = new LogStatusScope(InMessage);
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
		/// <param name="Numerator">Numerator for the progress fraction</param>
		/// <param name="Denominator">Denominator for the progress fraction</param>
		public void Write(int Numerator, int Denominator)
		{
			float progressValueFloat = Denominator > 0 ? ((float)Numerator / (float)Denominator) : 1.0f;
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

					if (s_bWriteMarkup)
					{
						_logger.LogInformation("@progress '{Message}' {ProgressString}", _message, progressString);
					}
					_status?.SetProgress(progressString);
				}
			}
		}
	}
}
