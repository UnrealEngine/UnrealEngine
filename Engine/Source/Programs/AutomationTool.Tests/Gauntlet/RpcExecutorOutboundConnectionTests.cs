// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Gauntlet;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Server.Kestrel.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.Gauntlet
{
	[TestClass]
	public sealed class RpcExecutorOutboundConnectionTests
	{
		[TestMethod]
		public async Task FreshConnection_UsesSeparateConnectionsAndPreservesSharedPool()
		{
			WebApplicationBuilder Builder = WebApplication.CreateSlimBuilder();
			Builder.WebHost.ConfigureKestrel(Options =>
				Options.Listen(IPAddress.Loopback, 0, ListenOptions => ListenOptions.Protocols = HttpProtocols.Http1));
			await using WebApplication App = Builder.Build();
			App.MapGet("/connection-id", (HttpContext Context) => Context.Connection.Id);
			using var TestTimeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			await App.StartAsync(TestTimeout.Token);
			try
			{
				var Address = new Uri(App.Urls.Single());
				var Target = new RpcTarget(Address.Host, Address.Port, "ConnectionTest");
				Target.AvailableRPCs.Add(new RpcDefinition { Name = "ConnectionId", Route = "/connection-id", Verb = "GET" });

				string GetConnectionId(bool UseFreshConnection = false)
				{
					using HttpResponseMessage Response = UseFreshConnection
						? RpcExecutor.CallRpc(Target, "ConnectionId", UseFreshConnection: true)
						: RpcExecutor.CallRpc(Target, "ConnectionId");
					Assert.IsNotNull(Response);
					Response.EnsureSuccessStatusCode();
					return Response.Content.ReadAsStringAsync(TestTimeout.Token).GetAwaiter().GetResult();
				}

				string SharedConnection = GetConnectionId();
				string FirstFreshConnection = GetConnectionId(UseFreshConnection: true);
				string SecondFreshConnection = GetConnectionId(UseFreshConnection: true);
				string SharedConnectionAfterWarmup = GetConnectionId();

				Assert.AreNotEqual(SharedConnection, FirstFreshConnection);
				Assert.AreNotEqual(SharedConnection, SecondFreshConnection);
				Assert.AreNotEqual(FirstFreshConnection, SecondFreshConnection);
				Assert.AreEqual(SharedConnection, SharedConnectionAfterWarmup);
			}
			finally
			{
				await App.StopAsync(TestTimeout.Token);
			}
		}
	}
}
