// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	sealed partial class ToolboxSentry : IBugReportSender
	{
		public string Destination => "Sentry";

		internal bool CanReportBugs => _hub?.IsEnabled == true && _options != null
			&& _options.Transport is not DryRunTransport && Volatile.Read(ref _disposed) == 0;

		public async Task<string> SendAsync(BugReportRequest report, CancellationToken cancellationToken)
		{
			if (!CanReportBugs || _hub == null || _options == null)
			{
				throw new InvalidOperationException(_options?.Transport is DryRunTransport
					? "Bug reporting is unavailable while Sentry is in dry-run mode."
					: "Bug reporting is unavailable in this deployment.");
			}
			cancellationToken.ThrowIfCancellationRequested();

			byte[] logBytes;
			await using (FileStream log = new FileStream(report.LogPath, FileMode.Open, FileAccess.Read,
				FileShare.ReadWrite | FileShare.Delete, bufferSize: 4096, FileOptions.Asynchronous | FileOptions.SequentialScan))
			{
				long length = log.Length;
				if (length == 0)
				{
					throw new InvalidOperationException("The log is empty. Retry after Toolbox has written diagnostics.");
				}
				if (length > _options.MaxAttachmentSize || length > Array.MaxLength)
				{
					throw new InvalidOperationException("The log is too large to attach. Use Log to share it manually.");
				}
				logBytes = new byte[(int)length];
				await log.ReadExactlyAsync(logBytes.AsMemory(), cancellationToken);
			}

			cancellationToken.ThrowIfCancellationRequested();
			if (!CanReportBugs)
			{
				throw new InvalidOperationException("Bug reporting is no longer available.");
			}

			Scope scope = new Scope(_options);
			scope.SetTag("operation", "bug.report");
			scope.Contexts["bug_report"] = new Dictionary<string, object> { ["diagnostics"] = report.Diagnostics };
			scope.AddAttachment(logBytes, "Log.txt", contentType: "text/plain");
			SentryId reference = _hub.CaptureFeedback(new SentryFeedback(report.Description), out CaptureFeedbackResult result, scope);
			if (result != CaptureFeedbackResult.Success || reference == SentryId.Empty)
			{
				throw new InvalidOperationException("The bug report could not be queued. Retry the report.");
			}
			return reference.ToString();
		}

		internal static SentryEvent? FilterFeedbackEvent(SentryEvent sentryEvent)
		{
			string? message = sentryEvent.Contexts.Feedback?.Message;
			if (String.IsNullOrWhiteSpace(message) || message.EnumerateRunes().Count() > BugReportRequest.DescriptionCharacterLimit)
			{
				return null;
			}
			return FilterEvent(sentryEvent);
		}
	}
}
