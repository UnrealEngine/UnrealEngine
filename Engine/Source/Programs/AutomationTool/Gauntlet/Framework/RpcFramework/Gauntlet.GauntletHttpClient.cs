// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net.Http;
using System.Threading.Tasks;

namespace Gauntlet
{
	public class GauntletHttpClient : HttpClient
	{
		public GauntletHttpClient() : this(new HttpClientHandler())
		{
		}

		public GauntletHttpClient(HttpMessageHandler Handler) : base(Handler, true)
		{
		}
	}
}
