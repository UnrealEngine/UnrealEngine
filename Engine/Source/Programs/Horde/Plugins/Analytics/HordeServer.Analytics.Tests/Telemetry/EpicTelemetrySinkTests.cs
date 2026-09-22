// Copyright Epic Games, Inc. All Rights Reserved.

using System.Net;
using System.Net.Sockets;
using EpicGames.Analytics;
using EpicGames.Analytics.Telemetry;
using EpicGames.Core;
using EpicGames.Horde.Telemetry;
using HordeServer.Telemetry;
using HordeServer.Telemetry.Sinks;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.Logging.Abstractions;

namespace HordeServer.Analytics.Tests.Telemetry
{
	[TelemetryEvent("Test.Kept")]
	record class KeptTelemetry
	{
		public string Marker { get; init; } = "kept-marker";
	}

	[TelemetryEvent("Test.Dropped")]
	record class DroppedTelemetry
	{
		public string Marker { get; init; } = "dropped-marker";
	}

	record class PropertyNamedTelemetry
	{
		public string EventName { get; init; } = "Test.PropertyNamed";

		public string Marker { get; init; } = "property-named-marker";
	}

	record class UnnamedTelemetry
	{
		public string Marker { get; init; } = "unnamed-marker";
	}

	sealed class FakeServerInfo : IServerInfo
	{
		public SemVer Version => SemVer.Parse("1.0.0");
		public string Environment => "test";
		public string SessionId => "test-session";
		public DirectoryReference AppDir { get; } = DirectoryReference.GetCurrentDirectory();
		public DirectoryReference DataDir { get; } = DirectoryReference.GetCurrentDirectory();
		public IConfiguration Configuration { get; } = new ConfigurationBuilder().Build();
		public bool ReadOnlyMode => false;
		public bool EnableDebugEndpoints => false;
		public Uri ServerUrl { get; } = new Uri("http://localhost");
		public Uri DashboardUrl { get; } = new Uri("http://localhost");
		public bool IsRunModeActive(RunMode mode) => true;
	}

	/// <summary>
	/// Tests for the event name filter on <see cref="EpicTelemetrySink"/>. The sink exposes no state,
	/// so these assert on the bytes it posts to a loopback listener.
	/// </summary>
	[TestClass]
	public sealed class EpicTelemetrySinkTests
	{
		// The sink drops events that aren't Horde's, or that omit app id, version or environment.
		static readonly TelemetryRecordMeta s_metadata = new TelemetryRecordMeta(TelemetryRecordMeta.HordeAppId, "1.0.0", "Test", "test-session");

		static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(30.0);

		#region -- GetEventName --

		[TestMethod]
		public void GetEventNameReadsTheAttribute()
		{
			Assert.AreEqual("Test.Kept", AnalyticsTelemetryHelpers.GetEventName(new KeptTelemetry()));
		}

		[TestMethod]
		public void GetEventNameFallsBackToTheProperty()
		{
			Assert.AreEqual("Test.PropertyNamed", AnalyticsTelemetryHelpers.GetEventName(new PropertyNamedTelemetry()));
			Assert.AreEqual("Anonymous.Event", AnalyticsTelemetryHelpers.GetEventName(new { EventName = "Anonymous.Event" }));
		}

		[TestMethod]
		public void GetEventNameReturnsNullWhenUndeclared()
		{
			Assert.IsNull(AnalyticsTelemetryHelpers.GetEventName(new UnnamedTelemetry()));
		}

		#endregion -- GetEventName --

		#region -- Exclude --

		[TestMethod]
		public async Task ExcludedEventsAreNotForwardedAsync()
		{
			// Both events share metadata, so they batch into one post; asserting on that body proves
			// the excluded event was dropped rather than merely delayed.
			string body = await PostAsync(new[] { "Test.Dropped" }, new DroppedTelemetry(), new KeptTelemetry());

			StringAssert.Contains(body, "kept-marker", StringComparison.Ordinal);
			Assert.IsFalse(body.Contains("dropped-marker", StringComparison.Ordinal), $"Excluded event was forwarded: {body}");
		}

		[TestMethod]
		public async Task ExcludeMatchesEventNamesCaseInsensitivelyAsync()
		{
			string body = await PostAsync(new[] { "test.dropped" }, new DroppedTelemetry(), new KeptTelemetry());

			StringAssert.Contains(body, "kept-marker", StringComparison.Ordinal);
			Assert.IsFalse(body.Contains("dropped-marker", StringComparison.Ordinal), $"Excluded event was forwarded: {body}");
		}

		[TestMethod]
		public async Task EventsWithoutANameAreForwardedAsync()
		{
			string body = await PostAsync(new[] { "Test.Dropped" }, new UnnamedTelemetry(), new KeptTelemetry());

			StringAssert.Contains(body, "unnamed-marker", StringComparison.Ordinal);
			StringAssert.Contains(body, "kept-marker", StringComparison.Ordinal);
		}

		[TestMethod]
		public async Task AnEmptyExcludeForwardsEverythingAsync()
		{
			string body = await PostAsync(Array.Empty<string>(), new DroppedTelemetry(), new KeptTelemetry());

			StringAssert.Contains(body, "dropped-marker", StringComparison.Ordinal);
			StringAssert.Contains(body, "kept-marker", StringComparison.Ordinal);
		}

		#endregion -- Exclude --

		#region -- Helpers --

		/// <summary>
		/// Sends payloads through a sink pointed at a loopback listener and returns the body it posts on flush.
		/// </summary>
		static async Task<string> PostAsync(IEnumerable<string> exclude, params object[] payloads)
		{
			using CancellationTokenSource cancellationSource = new CancellationTokenSource(s_timeout);

			(HttpListener listener, Uri url) = StartListener();
			try
			{
				EpicTelemetryConfig config = new EpicTelemetryConfig();
				config.Enabled = true;
				config.Url = url;
				config.Exclude.AddRange(exclude);

				await using EpicTelemetrySink sink = new EpicTelemetrySink(config, new FakeServerInfo(), NullLogger<EpicTelemetrySink>.Instance);

				foreach (object payload in payloads)
				{
					sink.SendEvent(TelemetryStoreId.Default, new TelemetryEvent(s_metadata, payload));
				}

				// Start receiving before the flush; FlushAsync does not return until the post completes.
				Task<string> receive = ReceiveOneAsync(listener, cancellationSource.Token);
				await sink.FlushAsync(cancellationSource.Token);
				return await receive;
			}
			finally
			{
				listener.Close();
			}
		}

		static (HttpListener Listener, Uri Url) StartListener()
		{
			// Bind port 0 to have the OS pick a free port, then hand it to the listener once released.
			int port;
			using (TcpListener probe = new TcpListener(IPAddress.Loopback, 0))
			{
				probe.Start();
				port = ((IPEndPoint)probe.LocalEndpoint).Port;
			}

			HttpListener listener = new HttpListener();
			listener.Prefixes.Add($"http://127.0.0.1:{port}/");
			listener.Start();

			return (listener, new Uri($"http://127.0.0.1:{port}/"));
		}

		static async Task<string> ReceiveOneAsync(HttpListener listener, CancellationToken cancellationToken)
		{
			HttpListenerContext context = await listener.GetContextAsync().WaitAsync(cancellationToken);

			string body;
			using (StreamReader reader = new StreamReader(context.Request.InputStream))
			{
				body = await reader.ReadToEndAsync(cancellationToken);
			}

			context.Response.StatusCode = (int)HttpStatusCode.OK;
			context.Response.Close();

			return body;
		}

		#endregion -- Helpers --
	}
}
