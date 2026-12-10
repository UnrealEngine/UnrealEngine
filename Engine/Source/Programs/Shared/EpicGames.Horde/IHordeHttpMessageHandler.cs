// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net.Http;
using EpicGames.Core;

namespace EpicGames.Horde
{
	/// <summary>
	/// Provides access to a <see cref="HttpMessageHandler"/> instances for Horde with a default resiliance pipeline.
	/// </summary>
	public interface IHordeHttpMessageHandler
	{
		/// <summary>
		/// Instance of the http message handler
		/// </summary>
		HttpMessageHandler Instance { get; }

		/// <summary>
		/// Handler for requests that carry a credential, such as a token exchange. It must not follow redirects, so that the
		/// credential is only ever sent to the address it was configured for. Implementations that do not provide one get a shared
		/// handler that does not follow redirects, and has no retries or timeout of its own.
		/// </summary>
		HttpMessageHandler TokenExchangeInstance => HttpMessageHandlers.CreateNoRedirectHandler();
	}
}
