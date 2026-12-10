// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Streams;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;

namespace HordeServer.Tests.Streams
{
	[TestClass]
	public class StreamServiceTests : BuildTestSetup
	{
		[TestMethod]
		public async Task PausingAsync()
		{
			Fixture fixture = await CreateFixtureAsync();

			IStream stream = (await StreamCollection.GetAsync(fixture!.StreamConfig!.Id))!;
			Assert.IsFalse(stream.IsPaused(DateTime.UtcNow));
			Assert.IsNull(stream.PausedUntil);
			Assert.IsNull(stream.PauseComment);

			DateTime pausedUntil = DateTime.UtcNow.AddHours(1);
			stream = (await stream.TryUpdatePauseStateAsync(newPausedUntil: pausedUntil, newPauseComment: "mycomment"))!;
			// Comparing by string to avoid comparing exact milliseconds as those are not persisted in MongoDB fields
			Assert.IsTrue(stream.IsPaused(DateTime.UtcNow));
			Assert.AreEqual(pausedUntil.ToString(CultureInfo.InvariantCulture), stream.PausedUntil!.Value.ToString(CultureInfo.InvariantCulture));
			Assert.AreEqual("mycomment", stream.PauseComment);

			stream = (await stream.TryUpdatePauseStateAsync(newPausedUntil: null, newPauseComment: null))!;
			Assert.IsFalse(stream.IsPaused(DateTime.UtcNow));
			Assert.IsNull(stream.PausedUntil);
			Assert.IsNull(stream.PauseComment);
		}

		static readonly StreamId s_otherId = new("other-stream");

		async Task SetStreamsAsync(params StreamId[] streamIds)
		{
			BuildConfig buildConfig = new BuildConfig();
			if (streamIds.Length > 0)
			{
				ProjectConfig projectConfig = new ProjectConfig { Id = new ProjectId("ue5"), Name = "UE5" };
				foreach (StreamId streamId in streamIds)
				{
					projectConfig.Streams.Add(new StreamConfig { Id = streamId, Name = streamId.ToString() });
				}
				buildConfig.Projects = new List<ProjectConfig> { projectConfig };
			}

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddBuildConfig(buildConfig);
			await SetConfigAsync(globalConfig);
		}

		async Task<StreamConfigPresence> GetPresenceAsync(StreamId streamId)
		{
			IReadOnlyList<StreamConfigPresence> presence = await StreamCollection.FindConfigPresenceAsync();
			return presence.Single(x => x.Id == streamId);
		}

		static bool Near(DateTime? value, DateTime expected) => value != null && Math.Abs((value.Value - expected).TotalSeconds) < 1.0;

		[TestMethod]
		public async Task ConfiguredStreamGetsLastSeenAsync()
		{
			await SetStreamsAsync(s_otherId);
			await StreamCollection.GetAsync(s_otherId);
			Assert.IsNull((await GetPresenceAsync(s_otherId)).LastSeenInConfigUtc);

			DateTime now = Clock.UtcNow;
			await StreamCollection.RecordConfigPresenceAsync();

			Assert.IsTrue(Near((await GetPresenceAsync(s_otherId)).LastSeenInConfigUtc, now));
		}

		[TestMethod]
		public async Task RefreshIsThrottledByRefreshAgeAsync()
		{
			await SetStreamsAsync(s_otherId);
			await StreamCollection.GetAsync(s_otherId);

			await StreamCollection.RecordConfigPresenceAsync();
			DateTime? first = (await GetPresenceAsync(s_otherId)).LastSeenInConfigUtc;

			Clock.UtcNow += TimeSpan.FromMinutes(10.0);
			await StreamCollection.RecordConfigPresenceAsync();
			Assert.AreEqual(first, (await GetPresenceAsync(s_otherId)).LastSeenInConfigUtc);

			Clock.UtcNow += TimeSpan.FromMinutes(30.0);
			await StreamCollection.RecordConfigPresenceAsync();
			Assert.IsTrue((await GetPresenceAsync(s_otherId)).LastSeenInConfigUtc > first);
		}

		[TestMethod]
		public async Task RemovedStreamWithoutValueGetsFirstSightingOnceAsync()
		{
			StreamId removedId = new("ue5-removed");
			await SetStreamsAsync(s_otherId, removedId);
			await StreamCollection.GetAsync(removedId);
			await SetStreamsAsync(s_otherId);

			DateTime now = Clock.UtcNow;
			await StreamCollection.RecordConfigPresenceAsync();
			DateTime? first = (await GetPresenceAsync(removedId)).LastSeenInConfigUtc;
			Assert.IsTrue(Near(first, now));

			Clock.UtcNow += TimeSpan.FromDays(3.0);
			await StreamCollection.RecordConfigPresenceAsync();
			Assert.AreEqual(first, (await GetPresenceAsync(removedId)).LastSeenInConfigUtc);
		}

		[TestMethod]
		public async Task RemovedStreamWithValueIsUntouchedAsync()
		{
			StreamId removedId = new("ue5-removed");
			await SetStreamsAsync(s_otherId, removedId);
			await StreamCollection.GetAsync(removedId);
			await StreamCollection.RecordConfigPresenceAsync();
			DateTime? lastSeen = (await GetPresenceAsync(removedId)).LastSeenInConfigUtc;
			Assert.IsNotNull(lastSeen);

			await SetStreamsAsync(s_otherId);
			Clock.UtcNow += TimeSpan.FromHours(2.0);
			await StreamCollection.RecordConfigPresenceAsync();

			Assert.AreEqual(lastSeen, (await GetPresenceAsync(removedId)).LastSeenInConfigUtc);
		}

		[TestMethod]
		public async Task ReaddedStreamIsRefreshedAsync()
		{
			StreamId removedId = new("ue5-removed");
			await SetStreamsAsync(s_otherId, removedId);
			await StreamCollection.GetAsync(removedId);
			await StreamCollection.RecordConfigPresenceAsync();
			DateTime? lastSeen = (await GetPresenceAsync(removedId)).LastSeenInConfigUtc;

			await SetStreamsAsync(s_otherId);
			Clock.UtcNow += TimeSpan.FromHours(2.0);
			await StreamCollection.RecordConfigPresenceAsync();

			await SetStreamsAsync(s_otherId, removedId);
			Clock.UtcNow += TimeSpan.FromHours(2.0);
			DateTime now = Clock.UtcNow;
			await StreamCollection.RecordConfigPresenceAsync();

			DateTime? refreshed = (await GetPresenceAsync(removedId)).LastSeenInConfigUtc;
			Assert.IsTrue(refreshed > lastSeen);
			Assert.IsTrue(Near(refreshed, now));
		}

		[TestMethod]
		public async Task EmptyConfigWritesNothingAsync()
		{
			await SetStreamsAsync(s_otherId);
			await StreamCollection.GetAsync(s_otherId);
			await SetStreamsAsync();

			await StreamCollection.RecordConfigPresenceAsync();

			Assert.IsNull((await GetPresenceAsync(s_otherId)).LastSeenInConfigUtc);
		}

		[TestMethod]
		public async Task ServiceTickRecordsAsync()
		{
			await SetStreamsAsync(s_otherId);
			await StreamCollection.GetAsync(s_otherId);

			StreamService service = new StreamService(StreamCollection, Clock, Microsoft.Extensions.Logging.Abstractions.NullLogger<StreamService>.Instance);
			await service.TickAsync(CancellationToken.None);
			await service.DisposeAsync();

			Assert.IsNotNull((await GetPresenceAsync(s_otherId)).LastSeenInConfigUtc);
		}
	}
}
