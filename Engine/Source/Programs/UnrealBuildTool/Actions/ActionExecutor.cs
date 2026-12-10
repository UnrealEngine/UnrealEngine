// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.LogMatchers;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	abstract class ActionExecutor : IAsyncDisposable
	{
		public abstract string Name
		{
			get;
		}

		protected static double MemoryPerActionBytesOverride
		{
			get;
			private set;
		} = 0.0;

		readonly LogEventParser _parser;

		/// <summary>
		/// 1 once DisposeAsync has been called, since executors such as UBAExecutor throw if they're disposed twice.
		/// </summary>
		int _disposed;

		public ActionExecutor(ILogger logger)
		{
			_parser = new LogEventParser(logger);
			_parser.AddMatchers(LogMatcherCollections.UBTMatchers);
		}

		/// <summary>
		/// Releases the executor's resources. Calls after the first do nothing.
		/// </summary>
		/// <returns>Task that completes once the resources are released.</returns>
		public async ValueTask DisposeAsync()
		{
			if (Interlocked.Exchange(ref _disposed, 1) != 0)
			{
				return;
			}

			await DisposeAsyncCore();
			GC.SuppressFinalize(this);
		}

		/// <summary>
		/// Releases the executor's resources. Overrides must call the base implementation.
		/// </summary>
		/// <returns>Task that completes once the resources are released.</returns>
		protected virtual ValueTask DisposeAsyncCore()
		{
			_parser.Dispose();
			return ValueTask.CompletedTask;
		}

		/// <summary>
		/// Allow targets to override the expected amount of memory required for compiles, used to control the number
		/// of parallel action processes.
		/// </summary>
		/// <param name="memoryPerActionOverrideGB"></param>
		public static void SetMemoryPerActionOverride(double memoryPerActionOverrideGB)
		{
			MemoryPerActionBytesOverride = Math.Max(MemoryPerActionBytesOverride, memoryPerActionOverrideGB * 1024 * 1024 * 1024);
		}

		/// <summary>
		/// Execute the given actions
		/// </summary>
		/// <param name="actionsToExecute">Actions to be executed</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the build succeeded, false otherwise</returns>
		public abstract Task<bool> ExecuteActionsAsync(IEnumerable<LinkedAction> actionsToExecute, ILogger logger);

		/// <summary>
		/// When completed, get a populated telemetry event for this executor
		/// </summary>
		/// <returns></returns>
		public abstract TelemetryExecutorEvent? GetTelemetryEvent();

		/// <summary>
		/// Post a telemetry event if enabled
		/// </summary>
		public void PostTelemetryEvent()
		{
			TelemetryExecutorEvent? telemetryEvent = GetTelemetryEvent();
			if (telemetryEvent != null)
			{
				TelemetryService.Get().RecordEvent(telemetryEvent);
			}
		}

		/// <summary>
		/// Will verify that produced items exists on disk
		/// </summary>
		public virtual bool VerifyOutputs => true;

		protected void WriteToolOutput(string line, bool isError = false)
		{
			_ = isError; // Stream provenance is intentionally dropped at the semantic log parser boundary.
			lock (_parser)
			{
				// Stderr identifies the originating stream, not semantic severity. Compilers and
				// linkers commonly write warnings and status output there, so let the parser's
				// matchers classify the text and retain Information as the unmatched fallback.
				_parser.WriteLine(line);
			}
		}

		protected void FlushToolOutput()
		{
			lock (_parser)
			{
				_parser.Flush();
			}
		}
	}
}
