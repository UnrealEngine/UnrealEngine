// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using CommunityToolkit.Mvvm.ComponentModel;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	partial class JourneyViewModel
	{
		readonly ILogger? _exportLogger;

		[ObservableProperty]
		bool _isSavingLog;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasLogExportStatus))]
		string? _logExportStatus;

		public bool HasLogExportStatus => !String.IsNullOrEmpty(LogExportStatus);

		public async Task SaveReadableLogAsync(Func<Task<Stream?>> openDestinationAsync)
		{
			if (IsSavingLog)
			{
				return;
			}
			IReadOnlyList<OutputLine> snapshot = _journey.Output.Snapshot;
			if (snapshot.Count == 0)
			{
				LogExportStatus = "No output is available to save yet.";
				return;
			}
			IsSavingLog = true;
			LogExportStatus = null;
			try
			{
				await using Stream? destination = await openDestinationAsync();
				if (destination == null)
				{
					return;
				}
				if (!destination.CanWrite)
				{
					throw new IOException("The selected destination is not writable.");
				}
				await Task.Run(async () =>
				{
					if (destination.CanSeek)
					{
						destination.Position = 0;
						destination.SetLength(0);
					}
					await using StreamWriter writer = new StreamWriter(destination, new UTF8Encoding(false), 4096, leaveOpen: true);
					await writer.WriteLineAsync($"Journey: {DisplayName}");
					await writer.WriteLineAsync($"Journey ID: {Id}");
					await writer.WriteLineAsync("Available output at export start");
					await writer.WriteLineAsync();
					foreach (OutputLine line in snapshot)
					{
						if (LogOutputLineViewModel.FromOutput(line) is LogOutputLineViewModel message)
						{
							await writer.WriteLineAsync(message.DisplayText);
						}
					}
				});
				LogExportStatus = "Readable log saved.";
			}
			catch (OperationCanceledException)
			{
				LogExportStatus = "Log export cancelled.";
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException or NotSupportedException)
			{
				_exportLogger?.LogWarning(ex, "Unable to export readable log for journey {JourneyId}.", Id);
				LogExportStatus = "Could not save the readable log. Check the destination and try again.";
			}
			finally
			{
				IsSavingLog = false;
			}
		}
	}
}
