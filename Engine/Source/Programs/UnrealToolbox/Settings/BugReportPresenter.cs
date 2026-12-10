// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	sealed class BugReportPresenter
	{
		readonly IBugReportSender _sender;
		readonly IToolboxPluginHost _host;
		readonly ILogger<BugReportViewModel> _logger;
		readonly ToolboxDiagnosticsInfoProvider? _diagnostics;
		IToolboxWindow? _window;

		public BugReportPresenter(IBugReportSender sender, IToolboxPluginHost host, ILogger<BugReportViewModel> logger,
			ToolboxDiagnosticsInfoProvider? diagnostics = null)
		{
			_sender = sender;
			_host = host;
			_logger = logger;
			_diagnostics = diagnostics;
		}

		public void Open()
		{
			if (_window != null)
			{
				_window.Activate();
				return;
			}

			BugReportViewModel viewModel = new BugReportViewModel(_sender, _host, Program.LogFile.FullName,
				_diagnostics?.GetCopyText() ?? $"AppVersion: {App.GetAppVersion()}", _logger);
			IToolboxWindow window = _host.ShowWindow(new BugReportView(viewModel), "Report bug");
			_window = window;
			window.Closed += () =>
			{
				viewModel.Dispose();
				_window = null;
			};
		}
	}
}
