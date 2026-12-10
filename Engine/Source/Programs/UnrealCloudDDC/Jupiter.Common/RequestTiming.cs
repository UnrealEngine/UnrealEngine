// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using Microsoft.AspNetCore.Http;

namespace Jupiter.Common;

/// <summary>Provides response timings without retaining or accessing the HTTP request.</summary>
public sealed class RequestTiming
{
	private readonly AsyncLocal<Collector?> _current = new();

	/// <summary>Establishes a collector for the downstream request pipeline.</summary>
	public IDisposable BeginRequest(IServerTiming serverTiming)
	{
		Collector? previous = _current.Value;
		Collector collector = new(serverTiming);
		_current.Value = collector;
		return new RequestScope(this, collector, previous);
	}

	/// <summary>Measures foreground work, or returns null outside an active request.</summary>
	public IDisposable? CreateScope(string name, string? description)
	{
		return _current.Value?.CreateScope(name, description);
	}

	private sealed class Collector(IServerTiming serverTiming)
	{
		private readonly Lock _sync = new();
		private IServerTiming? _serverTiming = serverTiming;

		public IDisposable? CreateScope(string name, string? description)
		{
			lock (_sync)
			{
				return _serverTiming == null ? null : new MetricScope(this, name, description);
			}
		}

		public void Record(string name, double duration, string? description)
		{
			lock (_sync)
			{
				_serverTiming?.AddServerTimingMetric(name, duration, description);
			}
		}

		public void Complete()
		{
			lock (_sync)
			{
				// Invalidate the collector in every inherited execution context, including existing metric scopes.
				_serverTiming = null;
			}
		}
	}

	private sealed class MetricScope(Collector collector, string name, string? description) : IDisposable
	{
		private readonly long _started = Stopwatch.GetTimestamp();
		private Collector? _collector = collector;

		public void Dispose()
		{
			Interlocked.Exchange(ref _collector, null)?.Record(name, Stopwatch.GetElapsedTime(_started).TotalMilliseconds, description);
		}
	}

	private sealed class RequestScope(RequestTiming owner, Collector collector, Collector? previous) : IDisposable
	{
		private Collector? _collector = collector;

		public void Dispose()
		{
			Collector? current = Interlocked.Exchange(ref _collector, null);
			if (current != null)
			{
				current.Complete();
				owner._current.Value = previous;
			}
		}
	}
}

/// <summary>Captures response instrumentation before entering the request pipeline.</summary>
public sealed class RequestTimingMiddleware(RequestDelegate next)
{
	public async Task InvokeAsync(HttpContext context, RequestTiming requestTiming, IServerTiming serverTiming)
	{
		using IDisposable scope = requestTiming.BeginRequest(serverTiming);
		await next(context);
	}
}
