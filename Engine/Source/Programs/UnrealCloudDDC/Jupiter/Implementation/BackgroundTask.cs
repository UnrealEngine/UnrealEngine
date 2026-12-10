// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.Implementation;

/// <summary>Starts best-effort work with trace correlation but without ambient request state.</summary>
internal static class BackgroundTask
{
	private static readonly ActivitySource s_activitySource = new("UnrealCloudDDC");

	/// <remarks>The callback owns error handling and must capture only application services and owned data.</remarks>
	public static Task Run(string operationName, Func<Task> action)
	{
		ActivityContext parentContext = Activity.Current?.Context ?? default;

		async Task ExecuteAsync()
		{
			using Activity? activity = s_activitySource.StartActivity(operationName, ActivityKind.Internal, parentContext);
			activity?.SetTag("operation.name", operationName);
			await action();
		}

		if (ExecutionContext.IsFlowSuppressed())
		{
			return Task.Run(ExecuteAsync, CancellationToken.None);
		}

		// Restore flow on the scheduling thread; never hold AsyncFlowControl across an await.
		using AsyncFlowControl flow = ExecutionContext.SuppressFlow();
		return Task.Run(ExecuteAsync, CancellationToken.None);
	}
}
