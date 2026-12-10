// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.AspNetCore.Http;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class BackgroundTaskTests
{
	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task WorkIsIsolatedWhileTraceCorrelationAndCallerContextArePreservedAsync(bool alreadySuppressed)
	{
		using ActivityListener listener = new()
		{
			ShouldListenTo = source => source.Name is "UnrealCloudDDC" or "request-isolation-tests",
			Sample = (ref ActivityCreationOptions<ActivityContext> _) => ActivitySamplingResult.AllData
		};
		ActivitySource.AddActivityListener(listener);
		using ActivitySource source = new("request-isolation-tests");
		using Activity request = source.StartActivity("request")!;
		request.AddBaggage("request-only", "value");
		ActivityTraceId traceId = request.TraceId;
		ActivitySpanId spanId = request.SpanId;
		HttpContextAccessor httpContextAccessor = new();
		DefaultHttpContext context = new();
		httpContextAccessor.HttpContext = context;
		RequestTiming timing = new();
		using IDisposable requestTiming = timing.BeginRequest(new ServerTiming());
		AsyncLocal<string?> requestValue = new() { Value = "request-only" };
		try
		{
			async Task WorkAsync()
			{
				await Task.Yield();
				Assert.IsNull(httpContextAccessor.HttpContext);
				Assert.IsNull(requestValue.Value);
				Assert.IsNull(timing.CreateScope("background", null));
				Activity? activity = Activity.Current;
				Assert.IsNotNull(activity);
				Assert.AreEqual(traceId, activity.TraceId);
				Assert.AreEqual(spanId, activity.ParentSpanId);
				Assert.AreEqual("background.test", activity.OperationName);
				Assert.IsNull(activity.GetBaggageItem("request-only"));
			}

			Task work;
			if (alreadySuppressed)
			{
				using (ExecutionContext.SuppressFlow())
				{
					work = BackgroundTask.Run("background.test", WorkAsync);
					Assert.IsTrue(ExecutionContext.IsFlowSuppressed());
				}
			}
			else
			{
				work = BackgroundTask.Run("background.test", WorkAsync);
			}
			await work.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.IsFalse(ExecutionContext.IsFlowSuppressed());
			Assert.AreSame(context, httpContextAccessor.HttpContext);
			Assert.AreSame(request, Activity.Current);
			Assert.AreEqual("request-only", requestValue.Value);
			using IDisposable? foregroundTiming = timing.CreateScope("foreground", null);
			Assert.IsNotNull(foregroundTiming);
		}
		finally
		{
			httpContextAccessor.HttpContext = null;
		}
	}
}
