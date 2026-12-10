// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Linq;
using System.Threading.Tasks;
using Jupiter.Common;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Primitives;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Serilog;
using Serilog.Context;
using Serilog.Core;
using Serilog.Events;

namespace Jupiter.Tests.Unit;

[TestClass]
public class RequestLogContextTests
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(null, null, null)]
	[DataRow("primary", null, "primary")]
	[DataRow("primary", "secondary", "primary")]
	[DataRow(null, "secondary", null)]
	[DataRow("", "secondary", null)]
	[DataRow(" \t", "secondary", null)]
	[DataRow(" primary ", "secondary", " primary ")]
	public async Task PreservesExistingSessionHeaderPrecedenceAsync(string? primary, string? secondary, string? expected)
	{
		CapturingSink sink = new CapturingSink();
		await using Logger logger = new LoggerConfiguration().Enrich.FromLogContext().WriteTo.Sink(sink).CreateLogger();
		DefaultHttpContext context = new DefaultHttpContext();
		context.Request.Headers["x-ue-session"] = primary;
		context.Request.Headers["ue-session"] = secondary;
		RequestLogContextMiddleware middleware = new RequestLogContextMiddleware(_ =>
		{
			logger.Information("Request log");
			return Task.CompletedTask;
		});

		await middleware.InvokeAsync(context);

		Assert.AreEqual(expected, ((ScalarValue)sink.Events.Single().Properties["ue-session"]).Value);
		Assert.AreEqual(0, context.Items.Count);
	}

	[TestMethod]
	public async Task PreservesMultipleValuesAndExplicitLogPropertiesAsync()
	{
		CapturingSink sink = new CapturingSink();
		await using Logger logger = new LoggerConfiguration().Enrich.FromLogContext().WriteTo.Sink(sink).CreateLogger();
		DefaultHttpContext context = new DefaultHttpContext();
		context.Request.Headers["x-ue-session"] = new StringValues(new[] { "first", "second" });
		RequestLogContextMiddleware middleware = new RequestLogContextMiddleware(_ =>
		{
			logger.Information("Request log");
			logger.ForContext("ue-session", "explicit").Information("Explicit property");
			return Task.CompletedTask;
		});

		await middleware.InvokeAsync(context);

		LogEvent[] events = sink.Events.ToArray();
		Assert.AreEqual("first,second", ((ScalarValue)events[0].Properties["ue-session"]).Value);
		Assert.AreEqual("explicit", ((ScalarValue)events[1].Properties["ue-session"]).Value);
	}

	[TestMethod]
	public async Task ConcurrentRequestsAndWorkersLogWithoutAccessingHttpContextAsync()
	{
		CapturingSink sink = new CapturingSink();
		await using Logger logger = new LoggerConfiguration().Enrich.FromLogContext().WriteTo.Sink(sink).CreateLogger();
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		Task[] requests = new Task[16];
		for (int index = 0; index < requests.Length; index++)
		{
			string session = "session-" + index;
			HeaderDictionary headers = new HeaderDictionary { ["x-ue-session"] = session };
			Mock<HttpRequest> request = new Mock<HttpRequest>(MockBehavior.Strict);
			request.SetupGet(value => value.Headers).Returns(headers);
			Mock<HttpContext> context = new Mock<HttpContext>(MockBehavior.Strict);
			context.SetupGet(value => value.Request).Returns(request.Object);
			RequestLogContextMiddleware middleware = new RequestLogContextMiddleware(async _ =>
			{
				// Any request access after capture, including logging from worker tasks, fails this test.
				context.SetupGet(value => value.Request).Throws(new InvalidOperationException("Request accessed after capture"));
				await release.Task.WaitAsync(s_timeout);
				await Parallel.ForEachAsync(Enumerable.Range(0, 64), async (worker, token) =>
				{
					await Task.Yield();
					logger.Information("Worker for {ExpectedSession}", session);
				});
			});
			requests[index] = middleware.InvokeAsync(context.Object);
		}
		release.SetResult();
		await Task.WhenAll(requests).WaitAsync(s_timeout);
		logger.Information("Outside request");

		LogEvent[] events = sink.Events.ToArray();
		Assert.AreEqual(16 * 64 + 1, events.Length);
		foreach (LogEvent logEvent in events.Where(value => value.Properties.ContainsKey("ExpectedSession")))
		{
			Assert.AreEqual(((ScalarValue)logEvent.Properties["ExpectedSession"]).Value, ((ScalarValue)logEvent.Properties["ue-session"]).Value);
		}
		Assert.IsFalse(events[^1].Properties.ContainsKey("ue-session"));
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	public async Task RestoresOuterContextAfterCompletionFailureOrCancellationAsync(int outcome)
	{
		CapturingSink sink = new CapturingSink();
		await using Logger logger = new LoggerConfiguration().Enrich.FromLogContext().WriteTo.Sink(sink).CreateLogger();
		using IDisposable outerScope = LogContext.PushProperty("ue-session", "outer");
		DefaultHttpContext context = new DefaultHttpContext();
		context.Request.Headers["x-ue-session"] = "request";
		RequestLogContextMiddleware middleware = new RequestLogContextMiddleware(async _ =>
		{
			await Task.Yield();
			logger.Information("Inside request");
			if (outcome == 1)
			{
				throw new InvalidOperationException("Request failed");
			}
			if (outcome == 2)
			{
				throw new OperationCanceledException("Request canceled");
			}
		});

		Task invocation = middleware.InvokeAsync(context);
		if (outcome == 1)
		{
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => invocation);
		}
		else if (outcome == 2)
		{
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => invocation);
		}
		else
		{
			await invocation;
		}
		logger.Information("Outside request");

		LogEvent[] events = sink.Events.ToArray();
		Assert.AreEqual("request", ((ScalarValue)events[0].Properties["ue-session"]).Value);
		Assert.AreEqual("outer", ((ScalarValue)events[1].Properties["ue-session"]).Value);
	}

	private sealed class CapturingSink : ILogEventSink
	{
		public ConcurrentQueue<LogEvent> Events { get; } = new ConcurrentQueue<LogEvent>();

		public void Emit(LogEvent logEvent)
		{
			Events.Enqueue(logEvent);
		}
	}
}
