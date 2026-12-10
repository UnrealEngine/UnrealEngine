// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Net;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Diagnostics;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Features;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Logging;

namespace HordeServer.Server
{
	/// <summary>
	/// Middleware that logs any unhandled exception and then rethrows it,
	/// so upstream handlers (developer exception page, exception filters, etc.) still see it.
	/// </summary>
	public sealed class ExceptionLoggingMiddleware
	{
		const string ExceptionTypeTag = "exception.type";
		const string ErrorTypeTag = "error.type";

		readonly RequestDelegate _next;
		readonly ILogger<ExceptionLoggingMiddleware> _logger;
		readonly Counter<int> _requestAbortedCounter;

		/// <summary>
		/// Name of key to store in HttpContext to track if an exception has been logged
		/// </summary>
		public const string LoggedContextKey = "ExceptionLogged"; 

		/// <summary>
		/// Constructor
		/// </summary>
		public ExceptionLoggingMiddleware(RequestDelegate next, Meter meter, ILogger<ExceptionLoggingMiddleware> logger)
		{
			_next = next;
			_logger = logger;
			_requestAbortedCounter = meter.CreateCounter<int>("horde.http.request_aborted", description: "Number of exceptions excluded from error logging because the client aborted the request.");
		}

		/// <summary>
		/// Creates options for ASP.NET's exception handler middleware. The handler does not log exceptions that this middleware has
		/// already logged, so each unhandled exception is only logged once.
		/// </summary>
		/// <param name="exceptionHandlingPath">Path to re-execute the request with to produce the error response</param>
		public static ExceptionHandlerOptions CreateExceptionHandlerOptions(string exceptionHandlingPath)
		{
			return new ExceptionHandlerOptions
			{
				ExceptionHandlingPath = exceptionHandlingPath,
				SuppressDiagnosticsCallback = context => context.HttpContext.Items.ContainsKey(LoggedContextKey)
			};
		}

		/// <summary>
		/// Invokes the next middleware and logs any unhandled exception with request method, path, and trace identifier for correlation.
		/// </summary>
		/// <exception cref="Exception">
		/// Always rethrows the original exception after logging, to preserve default error handling.
		/// </exception>
		public async Task InvokeAsync(HttpContext context)
		{
			try
			{
				await _next(context);
			}
			catch (Exception ex)
			{
				// Keep this predicate in sync with ASP.NET's ExceptionHandlerMiddlewareImpl. Client-aborted requests
				// are expected and should not be reported as server errors.
				if ((ex is OperationCanceledException || ex is IOException) && context.RequestAborted.IsCancellationRequested)
				{
					_requestAbortedCounter.Add(1, new KeyValuePair<string, object?>(ExceptionTypeTag, ex.GetType().FullName ?? ex.GetType().Name));
					throw;
				}

				// A database operation ran past its server-side time limit (see DatabaseTimeoutConfig). Expected once the
				// limit is enforced; ExceptionController maps it to a 504.
				if (MongoOperationComments.IsTimeLimitExceeded(ex))
				{
					_logger.LogWarning(ex, "Database operation exceeded its time limit for {Method} {Path}: {ExceptionMessage}", context.Request.Method, context.Request.Path, ex.Message);
					MarkLogged(context, ex);
					throw;
				}

				_logger.LogError(ex, "Unhandled exception for {Method} {Path}: {ExceptionMessage}", context.Request.Method, context.Request.Path, ex.Message);
				MarkLogged(context, ex);
				throw;
			}
		}

		/// <summary>
		/// Records that an exception has been logged, so ASP.NET's exception handler skips its diagnostics for it. Those diagnostics
		/// include the error.type tag on the http.server.request.duration metric, so the tag is added here instead.
		/// </summary>
		static void MarkLogged(HttpContext context, Exception ex)
		{
			context.Items[LoggedContextKey] = true;

			IHttpMetricsTagsFeature? metricsTagsFeature = context.Features.Get<IHttpMetricsTagsFeature>();
			if (metricsTagsFeature != null && !metricsTagsFeature.Tags.Any(x => x.Key.Equals(ErrorTypeTag, StringComparison.Ordinal)))
			{
				metricsTagsFeature.Tags.Add(new KeyValuePair<string, object?>(ErrorTypeTag, ex.GetType().FullName));
			}
		}
	}
	
	/// <summary>
	/// Controller managing account status
	/// </summary>
	[ApiController]
	[Route("[controller]")]
	public class ExceptionController(ILogger<ExceptionController> logger) : HordeControllerBase
	{
		/// <summary>
		/// Outputs a diagnostic error response for an exception
		/// </summary>
		[Route("/api/v1/exception")]
		[ApiExplorerSettings(IgnoreApi = true)]
		public ActionResult Exception()
		{
			IExceptionHandlerPathFeature? feature = HttpContext.Features.Get<IExceptionHandlerPathFeature>();
			bool wasAlreadyLogged = HttpContext.Items.ContainsKey(ExceptionLoggingMiddleware.LoggedContextKey);

			// The exception handler re-executes the request on this route, and the request metrics and spans take their
			// route from the endpoint the request ends on. Put back the endpoint that failed, so the request is reported
			// under its own route rather than this one.
			if (feature != null)
			{
				HttpContext.SetEndpoint(feature.Endpoint);
			}
			int statusCode = (int)HttpStatusCode.InternalServerError;

			LogEvent logEvent;
			if (feature?.Error == null)
			{
				const string Msg = "Exception handler path feature is missing or no error code.";
				logEvent = LogEvent.Create(LogLevel.Error, Msg);
				logger.LogError(Msg);
			}
			else if (MongoOperationComments.IsTimeLimitExceeded(feature.Error))
			{
				logEvent = LogEvent.Create(LogLevel.Warning, "Database operation exceeded its time limit: {Message}", feature.Error.Message);
				statusCode = (int)HttpStatusCode.GatewayTimeout;
				if (!wasAlreadyLogged)
				{
					logger.LogWarning(feature.Error, "Database operation exceeded its time limit on {Path}: {Message}", feature.Path, feature.Error.Message);
				}
			}
			else if (feature.Error is StructuredHttpException structuredHttpEx)
			{
				(logEvent, statusCode) = (structuredHttpEx.ToLogEvent(), structuredHttpEx.StatusCode);
				if (!wasAlreadyLogged)
				{
					logger.Log(logEvent.Level, structuredHttpEx, "Structured HTTP exception: {Message}", structuredHttpEx.Message);
				}
			}
			else if (feature.Error is StructuredException structuredEx)
			{
				logEvent = structuredEx.ToLogEvent();
				if (!wasAlreadyLogged)
				{
					logger.Log(logEvent.Level, structuredEx, "Structured exception: {Message}", structuredEx.Message);	
				}
			}
			else
			{
				logEvent = LogEvent.Create(LogLevel.Error, default, feature.Error, "Unhandled exception: {Message}", feature.Error.Message);
				if (!wasAlreadyLogged)
				{
					logger.LogError(feature.Error, "Unhandled exception on {Path}: {Message}", feature.Path, feature.Error.Message);
				}
			}

			return new ObjectResult(logEvent) { StatusCode = statusCode };
		}
	}
}
