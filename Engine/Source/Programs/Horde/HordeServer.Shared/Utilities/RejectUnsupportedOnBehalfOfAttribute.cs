// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde;
using HordeServer.Users;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.Mvc.Filters;
using Microsoft.Extensions.Logging;

namespace HordeServer.Utilities
{
	/// <summary>
	/// Marks a controller action that honours the on-behalf-of header (<see cref="HordeHttpHeaders.OnBehalfOf"/>). The action
	/// is responsible for checking that the caller may use it.
	/// </summary>
	[AttributeUsage(AttributeTargets.Method)]
	public sealed class SupportsOnBehalfOfAttribute : Attribute, IFilterMetadata
	{
	}

	/// <summary>
	/// Answers 400 when the on-behalf-of header (<see cref="HordeHttpHeaders.OnBehalfOf"/>) is sent to an action of this
	/// controller that changes something and is not marked with <see cref="SupportsOnBehalfOfAttribute"/>. Without this the
	/// header would be ignored, and the change recorded against the service account rather than the user it named. A caller
	/// can then also rely on an action never having ignored the header when that action starts to honour it. Requests that
	/// only read are not affected, so a client may send the header with every read.
	/// </summary>
	[AttributeUsage(AttributeTargets.Class)]
	public sealed class RejectUnsupportedOnBehalfOfAttribute : ActionFilterAttribute
	{
		/// <inheritdoc/>
		public override void OnActionExecuting(ActionExecutingContext context)
		{
			HttpRequest request = context.HttpContext.Request;
			if (!OnBehalfOf.IsRequested(request))
			{
				return;
			}
			if (HttpMethods.IsGet(request.Method) || HttpMethods.IsHead(request.Method) || HttpMethods.IsOptions(request.Method))
			{
				return;
			}
			if (context.Filters.Any(x => x is SupportsOnBehalfOfAttribute))
			{
				return;
			}

			context.Result = new BadRequestObjectResult(LogEvent.Create(LogLevel.Error, "The {Header} header is not supported by this endpoint", HordeHttpHeaders.OnBehalfOf));
		}
	}
}
