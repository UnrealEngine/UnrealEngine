// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Compute;
using EpicGames.Horde.Compute.Clients;
using HordeServer.Acls;
using HordeServer.Compute;
using HordeServer.Plugins;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using System.Net.Http.Json;
using EpicGames.Core;
using HordeCommon;

namespace HordeServer.Tests.Compute
{
	/// <summary>
	/// Demand reported over HTTP by separate clients, through the same client class UnrealBuildTool uses
	/// </summary>
	[TestClass]
	public class ComputeDemandControllerTests
	{
		static readonly ClusterId s_cluster = new("default");

		// Decay follows the server clock; frozen here so exact decay asserts never depend on how long the test takes
		readonly FakeClock _clock = new();

		FakeHordeWebApp CreateApp()
		{
			FakeHordeWebApp app = new(services => services.AddSingleton<IClock>(_clock));
			ComputeConfig computeConfig = app.ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>().CurrentValue;
			computeConfig.Clusters = [new ComputeClusterConfig { Id = s_cluster }];
			computeConfig.PostLoad(new PluginConfigOptions(ConfigVersion.Latest, Enumerable.Empty<IPluginConfig>(), new AclConfig()));
			return app;
		}

		static Dictionary<string, int> Demand(int needed, int active = 0, int queued = 0)
			=> new() { ["LogicalCores"] = needed, ["LogicalCoresActive"] = active, ["LogicalCoresQueued"] = queued };

		[TestMethod]
		public async Task TwoClientsDemandIsSummedAsync()
		{
			await using FakeHordeWebApp app = CreateApp();
			ComputeService computeService = app.ServiceProvider.GetRequiredService<ComputeService>();

			using HttpClient http1 = app.CreateHttpClient();
			using HttpClient http2 = app.CreateHttpClient();
			using ServerComputeClient client1 = new(http1, NullLogger.Instance);
			using ServerComputeClient client2 = new(http2, NullLogger.Instance);
			Assert.IsFalse(client1.ServerOrdersResourceNeeds);

			await client1.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(40, active: 16));
			await client2.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(60, active: 32, queued: 8));

			Assert.IsTrue(client1.ServerOrdersResourceNeeds, "This server says it orders reports");
			ComputeDemand demand = (await computeService.GetComputeDemandAsync()).Single();
			Assert.AreEqual("uba-pool", demand.Pool);
			Assert.AreEqual(100, demand.CoresNeeded);
			Assert.AreEqual(100, demand.CoresDecayed);
			Assert.AreEqual(56, demand.CoresGranted);
			Assert.AreEqual(44, demand.QueueDepth);

			// A client updating its own demand replaces it rather than adding to it
			await client1.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(48, active: 48));
			demand = (await computeService.GetComputeDemandAsync()).Single();
			Assert.AreEqual(108, demand.CoresNeeded);
			Assert.AreEqual(20, demand.QueueDepth);

			// A client dropping to fewer cores decays rather than dropping
			await client1.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(16, active: 16));
			demand = (await computeService.GetComputeDemandAsync()).Single();
			Assert.AreEqual(76, demand.CoresNeeded);
			Assert.AreEqual(108, demand.CoresDecayed);

			// A client finishing (needing and holding nothing) drops out at once, leaving the other's demand
			await client1.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(0));
			demand = (await computeService.GetComputeDemandAsync()).Single();
			Assert.AreEqual(60, demand.CoresNeeded);
			Assert.AreEqual(60, demand.CoresDecayed);
		}

		[TestMethod]
		public async Task DroppedReportIsNotAcceptedAsync()
		{
			await using FakeHordeWebApp app = CreateApp();
			ComputeService computeService = app.ServiceProvider.GetRequiredService<ComputeService>();
			using HttpClient http = app.CreateHttpClient();
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);
			await client.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(10));

			// Every attempt to store the report sees the session's needs change underneath it
			bool inHook = false;
			int changes = 0;
			computeService.OnResourceNeedsReadForTest = async () =>
			{
				if (!inHook)
				{
					inHook = true;
					await computeService.SetResourceNeedsAsync(s_cluster, "session1", "uba-pool", Demand(++changes));
					inHook = false;
				}
			};

			HttpRequestException ex = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => client.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(40)), "Not stored, so the client must not count it as sent");
			computeService.OnResourceNeedsReadForTest = null;
			Assert.AreEqual(System.Net.HttpStatusCode.Conflict, ex.StatusCode);
			Assert.AreEqual(changes, (await computeService.GetComputeDemandAsync()).Single().CoresNeeded, "The 40-core report was not stored");
		}

		[TestMethod]
		public async Task StaleReportOverHttpIsIgnoredAsync()
		{
			await using FakeHordeWebApp app = CreateApp();
			ComputeService computeService = app.ServiceProvider.GetRequiredService<ComputeService>();
			using HttpClient http = app.CreateHttpClient();

			async Task PostAsync(int cores, long sequence)
			{
				ResourceNeedsMessage message = new() { SessionId = "session1", Pool = "uba-pool", ResourceNeeds = Demand(cores), Sequence = sequence, WriterId = "client" };
				using HttpResponseMessage response = await http.PostAsJsonAsync($"api/v2/compute/{s_cluster}/resource-needs", message);
				response.EnsureSuccessStatusCode();
			}
			await PostAsync(40, 2);
			await PostAsync(100, 1); // Sent earlier, arrived later

			Assert.AreEqual(40, (await computeService.GetComputeDemandAsync()).Single().CoresNeeded);
		}

		[TestMethod]
		[DataRow("{\"sessionId\":\"s\",\"pool\":\"p\",\"resourceNeeds\":null}", DisplayName = "Null resource needs")]
		[DataRow("{\"sessionId\":\"s\",\"pool\":\"p\",\"resourceNeeds\":{},\"sequence\":1}", DisplayName = "Sequence without writer")]
		public async Task InvalidReportIsBadRequestAsync(string body)
		{
			await using FakeHordeWebApp app = CreateApp();
			using HttpClient http = app.CreateHttpClient();
			using StringContent content = new(body, System.Text.Encoding.UTF8, "application/json");
			using HttpResponseMessage response = await http.PostAsync(new Uri($"api/v2/compute/{s_cluster}/resource-needs", UriKind.Relative), content);
			Assert.AreEqual(System.Net.HttpStatusCode.BadRequest, response.StatusCode);
		}

		[TestMethod]
		public async Task ClientsInDifferentPoolsAreSeparateAsync()
		{
			await using FakeHordeWebApp app = CreateApp();
			ComputeService computeService = app.ServiceProvider.GetRequiredService<ComputeService>();

			using HttpClient http1 = app.CreateHttpClient();
			using HttpClient http2 = app.CreateHttpClient();
			using ServerComputeClient client1 = new(http1, NullLogger.Instance);
			using ServerComputeClient client2 = new(http2, NullLogger.Instance);
			await client1.DeclareResourceNeedsAsync(s_cluster, "uba-pool", Demand(40));
			await client2.DeclareResourceNeedsAsync(s_cluster, "", Demand(24));

			List<ComputeDemand> demand = await computeService.GetComputeDemandAsync();
			Assert.AreEqual(40, demand.Single(x => x.Pool == "uba-pool").CoresNeeded);
			Assert.AreEqual(24, demand.Single(x => x.Pool.Length == 0).CoresNeeded);
		}
	}

	/// <summary>
	/// The client every demand report goes through, against an in-memory HTTP handler
	/// </summary>
	[TestClass]
	public class ServerComputeClientDemandTests
	{
		sealed class Handler : HttpMessageHandler
		{
			public List<string> Bodies { get; } = [];
			public bool Stall { get; set; }
			public Func<HttpContent> Content { get; set; } = () => new StringContent("");
			public bool SequencedHeader { get; set; }
			public int Conflicts { get; set; }

			protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				Bodies.Add(await request.Content!.ReadAsStringAsync(cancellationToken));
				if (Stall)
				{
					await Task.Delay(Timeout.Infinite, cancellationToken); // A request that never gets an answer
				}
				if (Conflicts > 0)
				{
					Conflicts--;
					return new HttpResponseMessage(System.Net.HttpStatusCode.Conflict);
				}
				HttpResponseMessage response = new(System.Net.HttpStatusCode.OK) { Content = Content() };
				if (SequencedHeader)
				{
					response.Headers.Add(ResourceNeedsMessage.SequencedHeader, "true");
				}
				return response;
			}
		}

		[TestMethod]
		public async Task CallerTokenCancelsAStalledReportAsync()
		{
			using Handler handler = new() { Stall = true };
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);
			using CancellationTokenSource cancel = new();

			Task report = client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 }, cancel.Token);
			await cancel.CancelAsync();

			await Assert.ThrowsAsync<OperationCanceledException>(() => report.WaitAsync(TimeSpan.FromSeconds(10)));
		}

		[TestMethod]
		public async Task NumberedReportIsResentAfterAConflictAsync()
		{
			using Handler handler = new() { Conflicts = 2 };
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);

			await client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 0 });

			Assert.AreEqual(3, handler.Bodies.Count);
			Assert.AreEqual(1, handler.Bodies.Select(x => System.Text.Json.JsonDocument.Parse(x).RootElement.GetProperty("sequence").GetInt64()).Distinct().Single(), "Resent with the same number");
		}

		[TestMethod]
		public async Task PersistentConflictStillFailsAsync()
		{
			using Handler handler = new() { Conflicts = 10 };
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);

			await Assert.ThrowsAsync<HttpRequestException>(() => client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 0 }));
			Assert.AreEqual(3, handler.Bodies.Count);
		}

		[TestMethod]
		public async Task EachClientWritesUnderItsOwnWriterIdAsync()
		{
			using Handler handler = new();
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient first = new(http, "session1", NullLogger.Instance);
			using ServerComputeClient second = new(http, "session1", NullLogger.Instance); // A later client reusing the session id

			await first.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 });
			await second.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 });

			string[] writers = handler.Bodies.Select(x => System.Text.Json.JsonDocument.Parse(x).RootElement.GetProperty("writerId").GetString()!).ToArray();
			Assert.AreNotEqual(writers[0], writers[1]);
		}

		[TestMethod]
		[DataRow(true, "{\"message\":\"Resource needs set\",\"sequenced\":true}", true, DisplayName = "This server")]
		[DataRow(false, "{\"message\":\"Resource needs set\",\"sequenced\":true}", false, DisplayName = "The body alone is not read")]
		[DataRow(false, "{\"message\":\"Resource needs set\"}", false, DisplayName = "An older server")]
		[DataRow(false, "", false, DisplayName = "No body")]
		public async Task ClientLearnsWhetherTheServerOrdersReportsAsync(bool header, string body, bool ordered)
		{
			using Handler handler = new() { Content = () => new StringContent(body), SequencedHeader = header };
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);
			Assert.IsFalse(client.ServerOrdersResourceNeeds, "Not assumed before the server says so");

			await client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 });

			Assert.AreEqual(ordered, client.ServerOrdersResourceNeeds);
		}

		// A body whose read fails after the server has answered 200
		sealed class FailingContent : HttpContent
		{
			protected override Task SerializeToStreamAsync(Stream stream, System.Net.TransportContext? context) => throw new IOException("Connection reset while reading the body");

			protected override bool TryComputeLength(out long length)
			{
				length = 0;
				return false;
			}
		}

		// A body that never finishes arriving
		sealed class StalledContent : HttpContent
		{
			protected override Task SerializeToStreamAsync(Stream stream, System.Net.TransportContext? context) => Task.Delay(Timeout.Infinite);

			protected override bool TryComputeLength(out long length)
			{
				length = 0;
				return false;
			}
		}

		[TestMethod]
		public async Task StalledBodyDoesNotHoldTheReportAsync()
		{
			using Handler handler = new() { Content = () => new StalledContent(), SequencedHeader = true };
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);

			await client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 }).WaitAsync(TimeSpan.FromSeconds(30));
			Assert.IsTrue(client.ServerOrdersResourceNeeds, "Learnt from the header");
		}

		[TestMethod]
		public async Task ReusedSessionIdIsNeitherNumberedNorOrderedAsync()
		{
			using Handler handler = new() { SequencedHeader = true };
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "job-batch-step", sessionIdReused: true, NullLogger.Instance);

			await client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 });

			System.Text.Json.JsonElement body = System.Text.Json.JsonDocument.Parse(handler.Bodies.Single()).RootElement;
			Assert.IsFalse(body.TryGetProperty("sequence", out System.Text.Json.JsonElement sequence) && sequence.ValueKind != System.Text.Json.JsonValueKind.Null, "Other clients share the id, so the server could not order numbers");
			Assert.IsFalse(client.ServerOrdersResourceNeeds, "The server keeps whichever report arrives last");
		}

		[TestMethod]
		public async Task StoredReportIsNotFailedByAnUnreadableBodyAsync()
		{
			using Handler handler = new() { Content = () => new FailingContent() };
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);

			await client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 }); // Must not throw: the server stored it
			Assert.IsFalse(client.ServerOrdersResourceNeeds);
		}

		[TestMethod]
		public async Task ReportsAreNumberedInCallOrderAsync()
		{
			using Handler handler = new();
			using HttpClient http = new(handler) { BaseAddress = new Uri("http://localhost/") };
			using ServerComputeClient client = new(http, "session1", NullLogger.Instance);

			await client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 48 });
			await client.DeclareResourceNeedsAsync(new ClusterId("default"), "uba-pool", new() { ["LogicalCores"] = 0 });

			long[] sequences = handler.Bodies.Select(x => System.Text.Json.JsonDocument.Parse(x).RootElement.GetProperty("sequence").GetInt64()).ToArray();
			CollectionAssert.AreEqual(new long[] { 1, 2 }, sequences);
		}
	}
}
