// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Http;

namespace Jupiter.Implementation;

internal sealed class RequestDisposalMiddleware
{
	private readonly RequestDelegate _next;

	public RequestDisposalMiddleware(RequestDelegate next)
	{
		_next = next;
	}

	[SuppressMessage("Reliability", "CA2000:Dispose objects before losing scope", Justification = "Ownership transfers to the response completion callback before invoking downstream middleware.")]
	public Task InvokeAsync(HttpContext context)
	{
		RequestDisposalCollection resources = new RequestDisposalCollection();
		context.Features.Set(resources);
		// Kestrel's completion callback stack is not thread-safe. Register once before dispatching work.
		context.Response.RegisterForDisposeAsync(resources);
		return _next(context);
	}
}
