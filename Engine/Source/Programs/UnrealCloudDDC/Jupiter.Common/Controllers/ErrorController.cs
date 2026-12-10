// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Net;
using Jupiter.Common;
using Microsoft.AspNetCore.Diagnostics;
using Microsoft.AspNetCore.Mvc;
using OpenTelemetry.Trace;

namespace Jupiter.Controllers
{
	[ApiController]
	[ApiExplorerSettings(IgnoreApi = true)]
	public class ErrorController : ControllerBase
	{
		[Route("/error")]
		public IActionResult Error()
		{
			IExceptionHandlerFeature? context = HttpContext.Features.Get<IExceptionHandlerFeature>();

			if (context == null)
			{
				return NoContent();
			}

			// ignore cancelled exceptions from the health checks, that will happen if a health check is started while another is running
			// the later will contain a valid result
			if (context.Error is OperationCanceledException)
			{
				if (context.Path.StartsWith("/health", StringComparison.Ordinal))
				{
					return Ok();
				}
			}

			// add the error to our trace
			Tracer.CurrentSpan.SetStatus(Status.Error);
			Tracer.CurrentSpan.RecordException(context.Error);

			Exception exception = context.Error;
			// Task.Result wraps failures; only unwrap aggregates containing a single failure.
			while (exception is AggregateException { InnerExceptions.Count: 1 } aggregate)
			{
				exception = aggregate.InnerExceptions[0];
			}
			if (exception is RemoteServiceException)
			{
				return Problem(exception.Message, null, (int)HttpStatusCode.ServiceUnavailable);
			}

			return Problem(
				detail: context.Error.StackTrace,
				title: context.Error.Message);
		}
	}
}
