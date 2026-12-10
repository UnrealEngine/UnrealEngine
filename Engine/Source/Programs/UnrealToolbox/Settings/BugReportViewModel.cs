// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class BugReportViewModel : ObservableObject, IDisposable
	{
		readonly IBugReportSender _sender;
		readonly IToolboxPluginHost _host;
		readonly ILogger<BugReportViewModel> _logger;
		readonly CancellationTokenSource _stopping = new CancellationTokenSource();
		string? _reportId;
		bool _disposed;

		[ObservableProperty]
		[NotifyCanExecuteChangedFor(nameof(SendCommand))]
		[NotifyPropertyChangedFor(nameof(DescriptionLengthText))]
		[NotifyPropertyChangedFor(nameof(ShowDescriptionLength))]
		[NotifyPropertyChangedFor(nameof(IsDescriptionTooLong))]
		[NotifyPropertyChangedFor(nameof(DescriptionError))]
		string _description = String.Empty;

		[ObservableProperty]
		[NotifyCanExecuteChangedFor(nameof(SendCommand))]
		[NotifyPropertyChangedFor(nameof(CanEditDescription))]
		bool _isBusy;

		[ObservableProperty]
		string _status = String.Empty;

		public string Destination => _sender.Destination;
		public string LogPath { get; }
		public string Diagnostics { get; }
		public bool CanEditDescription => !IsBusy && _reportId == null;
		public string SendLabel => _reportId == null ? "Send report" : "Report queued";
		int DescriptionLength => BugReportRequest.WrapFirstLine((Description ?? String.Empty).Trim()).EnumerateRunes().Count();
		public string DescriptionLengthText => $"{DescriptionLength} / {BugReportRequest.DescriptionCharacterLimit}";
		public bool ShowDescriptionLength => DescriptionLength >= 3687;
		public bool IsDescriptionTooLong => DescriptionLength > BugReportRequest.DescriptionCharacterLimit;
		public string DescriptionError => IsDescriptionTooLong ? "Shorten your message to 4096 characters or fewer." : String.Empty;

		public BugReportViewModel(IBugReportSender sender, IToolboxPluginHost host, string logPath, string diagnostics, ILogger<BugReportViewModel> logger)
		{
			_sender = sender;
			_host = host;
			LogPath = logPath;
			Diagnostics = diagnostics;
			_logger = logger;
		}

		bool CanSend() => !_disposed && !IsBusy && _reportId == null && !String.IsNullOrWhiteSpace(Description) && !IsDescriptionTooLong;

		[RelayCommand(CanExecute = nameof(CanSend))]
		async Task SendAsync()
		{
			IsBusy = true;
			Status = "Preparing your report for Sentry...";
			try
			{
				string reportId = await _sender.SendAsync(new BugReportRequest(Description, LogPath, Diagnostics), _stopping.Token);
				if (String.IsNullOrWhiteSpace(reportId))
				{
					throw new InvalidOperationException("Sentry did not accept the report. Try again.");
				}
				_reportId = reportId;
				Status = $"Report queued for Sentry with Log.txt. Reference: {reportId}.";
			}
			catch (OperationCanceledException) when (_stopping.IsCancellationRequested)
			{
				Status = "Report submission was cancelled.";
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to complete the user-requested bug report");
				Status = exception.Message;
			}
			finally
			{
				IsBusy = false;
				OnPropertyChanged(nameof(SendLabel));
				SendCommand.NotifyCanExecuteChanged();
			}
		}

		[RelayCommand]
		void ShowLog()
		{
			try
			{
				_host.RevealInFileBrowser(LogPath);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to reveal the bug report log");
				Status = "The log file could not be shown. Check that the file still exists.";
			}
		}

		public void Dispose()
		{
			if (!_disposed)
			{
				_disposed = true;
				_stopping.Cancel();
				_stopping.Dispose();
			}
		}
	}
}
