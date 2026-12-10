// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net;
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
	/// so these assert on the bytes it posts, captured by an in-memory handler.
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
		/// Sends payloads through a sink and returns the body of the single post it makes on flush.
		/// </summary>
		static async Task<string> PostAsync(IEnumerable<string> exclude, params object[] payloads)
		{
			using CancellationTokenSource cancellationSource = new CancellationTokenSource(s_timeout);

			// The sink disposes the handler along with its HttpClient; disposing it again here is harmless.
			using CapturingHandler handler = new CapturingHandler();

			EpicTelemetryConfig config = new EpicTelemetryConfig();
			config.Enabled = true;
			config.Url = new Uri("http://telemetry.invalid/");
			config.Exclude.AddRange(exclude);

			await using EpicTelemetrySink sink = new EpicTelemetrySink(config, new FakeServerInfo(), NullLogger<EpicTelemetrySink>.Instance, handler);

			foreach (object payload in payloads)
			{
				sink.SendEvent(TelemetryStoreId.Default, new TelemetryEvent(s_metadata, payload));
			}

			await sink.FlushAsync(cancellationSource.Token);

			IReadOnlyList<string> bodies = handler.Bodies;
			Assert.AreEqual(1, bodies.Count, $"Expected the flush to make exactly one post; it made {bodies.Count}.");
			return bodies[0];
		}

		/// <summary>
		/// Records the body of every request and answers 200, so the sink never touches the network.
		/// </summary>
		sealed class CapturingHandler : HttpMessageHandler
		{
			readonly List<string> _bodies = new List<string>();

			public IReadOnlyList<string> Bodies
			{
				get
				{
					lock (_bodies)
					{
						return _bodies.ToArray();
					}
				}
			}

			protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				string body = (request.Content == null) ? String.Empty : await request.Content.ReadAsStringAsync(cancellationToken);
				lock (_bodies)
				{
					_bodies.Add(body);
				}
				return new HttpResponseMessage(HttpStatusCode.OK);
			}
		}

		#endregion -- Helpers --
	}
}
