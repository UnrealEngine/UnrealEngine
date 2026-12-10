// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Threading.Tasks;
using AutomationTool;

namespace Gauntlet
{
	public static class HttpRequest
	{
		public class Connection
		{
			private HttpClient Client;
			public Connection(string Server, AuthenticationHeaderValue Auth)
			{
				Client = new HttpClient();
				Client.BaseAddress = new Uri(Server);
				if (Auth == null)
				{
					throw new AutomationException(string.Format("Missing Authorization Header for {0}", Server));
				}
				Client.DefaultRequestHeaders.Authorization = Auth;
			}
		}
		public class HttpResponse
		{
			public string Content;
			public HttpStatusCode StatusCode;
			public HttpResponse(HttpStatusCode InCode, string InContent)
			{
				StatusCode = InCode;
				Content = InContent;
			}
			public bool IsSuccessStatusCode { get { return StatusCode == HttpStatusCode.OK; } }
		}
	}
}