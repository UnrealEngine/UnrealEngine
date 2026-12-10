// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Http;
using Serilog.Context;

namespace Jupiter.Common;

/// <summary>Captures request log properties before concurrent request work begins.</summary>
public sealed class RequestLogContextMiddleware(RequestDelegate next)
{
	public async Task InvokeAsync(HttpContext context)
	{
		// The previous enrichers gave x-ue-session precedence even when it was absent or blank.
		string session = context.Request.Headers["x-ue-session"].ToString();
		// Flow only the immutable value to workers; logging must not cache into HttpContext.Items.
		using IDisposable scope = LogContext.PushProperty("ue-session", String.IsNullOrWhiteSpace(session) ? null : session);
		await next(context);
	}
}
