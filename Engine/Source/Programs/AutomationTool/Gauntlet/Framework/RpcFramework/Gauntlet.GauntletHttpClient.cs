// Copyright Epic Games, Inc. All Rights Reserved.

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
