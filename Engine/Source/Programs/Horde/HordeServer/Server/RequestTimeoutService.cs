// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeServer.Configuration;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Timeouts;
using Microsoft.AspNetCore.Routing;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace HordeServer.Server
{
	/// <summary>
	/// Supplies the options of the built-in request timeout middleware from <see cref="GlobalConfig.Timeouts"/>.
	///
	/// The middleware reads <see cref="CurrentValue"/> on every request, and the options are rebuilt whenever the config
	/// object changes, so config edits apply to the next request without a restart. The config is read without
	/// blocking: until the initial config has loaded, every request is treated as if the mode were
	/// <see cref="HttpTimeoutMode.Off"/>, so health checks and agent calls are never held up by a slow config load.
	/// </summary>
	public sealed class RequestTimeoutService : IOptionsMonitor<RequestTimeoutOptions>
	{
		record class CachedOptions(TimeoutsConfig? Config, RequestTimeoutOptions Options);

		readonly Func<TimeoutsConfig?> _getConfig;
		readonly Counter<int> _timeoutCounter;
		readonly ILogger _logger;
		volatile CachedOptions? _cachedOptions;

		/// <summary>
		/// Constructor
		/// </summary>
		public RequestTimeoutService(ConfigService configService, Meter meter, ILogger<RequestTimeoutService> logger)
			: this(() => configService.TryGetCurrentConfig(out GlobalConfig? globalConfig) ? globalConfig.Timeouts : null, meter, logger)
		{
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="getConfig">Returns the current config without blocking, or null if it has not loaded yet</param>
		/// <param name="meter">Meter for the timeout counter</param>
		/// <param name="logger">Logger</param>
		internal RequestTimeoutService(Func<TimeoutsConfig?> getConfig, Meter meter, ILogger logger)
		{
			_getConfig = getConfig;
			_timeoutCounter = meter.CreateCounter<int>("horde.http.request.timeouts", description: "Number of HTTP requests that ran past their time limit, by route and timeout mode.");
			_logger = logger;
		}

		/// <summary>
		/// Gets the current HTTP timeout config, or null if the config has not loaded yet
		/// </summary>
		public HttpTimeoutConfig? GetHttpTimeoutConfig()
			=> _getConfig()?.Http;

		/// <inheritdoc/>
		public RequestTimeoutOptions CurrentValue
		{
			get
			{
				TimeoutsConfig? config = _getConfig();

				CachedOptions? cachedOptions = _cachedOptions;
				if (cachedOptions == null || !ReferenceEquals(cachedOptions.Config, config))
				{
					cachedOptions = new CachedOptions(config, CreateOptions(config?.Http));
					_cachedOptions = cachedOptions;
				}
				return cachedOptions.Options;
			}
		}

		/// <inheritdoc/>
		public RequestTimeoutOptions Get(string? name)
			=> CurrentValue;

		/// <inheritdoc/>
		public IDisposable? OnChange(Action<RequestTimeoutOptions, string?> listener)
			=> null;

		RequestTimeoutOptions CreateOptions(HttpTimeoutConfig? config)
		{
			RequestTimeoutOptions options = new RequestTimeoutOptions();
			if (config != null && config.Mode == HttpTimeoutMode.Enforce)
			{
				options.DefaultPolicy = CreatePolicy(config.Timeout);
				options.AddPolicy(HttpTimeoutConfig.TransferPolicy, CreatePolicy(config.TransferTimeout));
			}
			else
			{
				// Endpoints naming a policy throw on every request if it is missing, so it must always be registered.
				// A null timeout passes the request straight through.
				options.AddPolicy(HttpTimeoutConfig.TransferPolicy, new RequestTimeoutPolicy());
			}
			return options;
		}

		RequestTimeoutPolicy CreatePolicy(TimeSpan timeout)
		{
			return new RequestTimeoutPolicy
			{
				Timeout = timeout,
				TimeoutStatusCode = StatusCodes.Status504GatewayTimeout,
				WriteTimeoutResponse = context => WriteTimeoutResponseAsync(context, timeout)
			};
		}

		async Task WriteTimeoutResponseAsync(HttpContext context, TimeSpan timeout)
		{
			ReportTimeout(context, timeout, HttpTimeoutMode.Enforce);

			LogEvent logEvent = LogEvent.Create(LogLevel.Warning, "Request exceeded the server time limit of {Timeout}", timeout);
			await context.Response.WriteAsJsonAsync(logEvent);
		}

		/// <summary>
		/// Logs and counts a request that ran past its time limit
		/// </summary>
		internal void ReportTimeout(HttpContext context, TimeSpan timeout, HttpTimeoutMode mode)
		{
			string route = GetRouteTemplate(context) ?? "(none)";
			string user = context.User?.GetUser() ?? "anonymous";
			string? traceId = Activity.Current?.TraceId.ToString();
			if (mode == HttpTimeoutMode.Enforce)
			{
				_logger.LogWarning("Request {Method} {Route} by {User} timed out (limit {Timeout}, trace {TraceId})", context.Request.Method, route, user, timeout, traceId);
			}
			else
			{
				_logger.LogWarning("Request {Method} {Route} by {User} is still running and would have timed out (limit {Timeout}, trace {TraceId})", context.Request.Method, route, user, timeout, traceId);
			}
			_timeoutCounter.Add(1, new KeyValuePair<string, object?>("route", route), new KeyValuePair<string, object?>("mode", mode.ToString()));
		}

		/// <summary>
		/// Gets the route template of the endpoint serving a request, with a leading slash
		/// </summary>
		internal static string? GetRouteTemplate(HttpContext context)
		{
			string? route = (context.GetEndpoint() as RouteEndpoint)?.RoutePattern.RawText;
			if (route != null && (route.Length == 0 || route[0] != '/'))
			{
				route = "/" + route;
			}
			return route;
		}
	}

	/// <summary>
	/// Applies the parts of <see cref="HttpTimeoutConfig"/> the built-in request timeout middleware does not handle: route
	/// exemptions, <see cref="HttpTimeoutMode.LogOnly"/> logging, and timeouts after the response has started. Must run
	/// directly after the request timeout middleware.
	/// </summary>
	public sealed class RequestTimeoutMiddleware
	{
		readonly RequestDelegate _next;
		readonly RequestTimeoutService _requestTimeoutService;
		readonly ILogger _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		public RequestTimeoutMiddleware(RequestDelegate next, RequestTimeoutService requestTimeoutService, ILogger<RequestTimeoutMiddleware> logger)
		{
			_next = next;
			_requestTimeoutService = requestTimeoutService;
			_logger = logger;
		}

		/// <summary>
		/// Invoked by the ASP.NET pipeline
		/// </summary>
		public async Task InvokeAsync(HttpContext context)
		{
			HttpTimeoutConfig? config = _requestTimeoutService.GetHttpTimeoutConfig();
			if (config == null || config.Mode == HttpTimeoutMode.Off)
			{
				await _next(context);
				return;
			}

			// The timeout middleware has already started the timer; disabling it here leaves a short window in which it can still expire
			if (IsExempt(context, config))
			{
				context.Features.Get<IHttpRequestTimeoutFeature>()?.DisableTimeout();
				await _next(context);
				return;
			}

			if (config.Mode == HttpTimeoutMode.LogOnly)
			{
				await InvokeLogOnlyAsync(context, config);
			}
			else
			{
				await InvokeEnforceAsync(context, config);
			}
		}

		async Task InvokeLogOnlyAsync(HttpContext context, HttpTimeoutConfig config)
		{
			TimeSpan? timeout = GetTimeout(context.GetEndpoint(), config);
			if (timeout == null)
			{
				await _next(context);
				return;
			}

			// Report as soon as the limit passes rather than when the request completes, since runaway requests may never complete.
			// The callback runs on a timer thread, where an exception would terminate the process.
			using CancellationTokenSource timeoutCts = new CancellationTokenSource(timeout.Value);
			using CancellationTokenRegistration registration = timeoutCts.Token.Register(() =>
			{
				try
				{
					_requestTimeoutService.ReportTimeout(context, timeout.Value, HttpTimeoutMode.LogOnly);
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to report request running past its time limit: {Message}", ex.Message);
				}
			});
			await _next(context);
		}

		async Task InvokeEnforceAsync(HttpContext context, HttpTimeoutConfig config)
		{
			IHttpRequestTimeoutFeature? feature = context.Features.Get<IHttpRequestTimeoutFeature>();
			try
			{
				await _next(context);
			}
			catch (OperationCanceledException) when (feature != null && feature.RequestTimeoutToken.IsCancellationRequested && context.Response.HasStarted)
			{
				// The timeout middleware only writes a 504 if the response has not started; otherwise it rethrows, and the
				// outer exception handlers would report it as an unhandled error. Abort the connection instead, so the client
				// cannot mistake the truncated response for a complete one.
				_requestTimeoutService.ReportTimeout(context, GetTimeout(context.GetEndpoint(), config) ?? TimeSpan.Zero, HttpTimeoutMode.Enforce);
				context.Abort();
			}
		}

		static bool IsExempt(HttpContext context, HttpTimeoutConfig config)
		{
			if (config.ExemptRoutes.Count == 0)
			{
				return false;
			}

			string? route = RequestTimeoutService.GetRouteTemplate(context)?.TrimStart('/');
			return route != null && config.ExemptRoutes.Any(x => String.Equals(route, x.TrimStart('/'), StringComparison.OrdinalIgnoreCase));
		}

		/// <summary>
		/// Gets the time limit the timeout middleware would apply to an endpoint in <see cref="HttpTimeoutMode.Enforce"/> mode
		/// </summary>
		static TimeSpan? GetTimeout(Endpoint? endpoint, HttpTimeoutConfig config)
		{
			if (endpoint?.Metadata.GetMetadata<DisableRequestTimeoutAttribute>() != null)
			{
				return null;
			}

			RequestTimeoutAttribute? attribute = endpoint?.Metadata.GetMetadata<RequestTimeoutAttribute>();
			if (attribute == null)
			{
				return config.Timeout;
			}
			if (attribute.PolicyName == null)
			{
				return attribute.Timeout;
			}
			if (String.Equals(attribute.PolicyName, HttpTimeoutConfig.TransferPolicy, StringComparison.Ordinal))
			{
				return config.TransferTimeout;
			}
			return null;
		}
	}
}
