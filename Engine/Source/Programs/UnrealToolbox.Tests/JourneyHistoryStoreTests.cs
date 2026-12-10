// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="JourneyHistoryStore.ScanAsync"/>: each <c>journeys/&lt;id&gt;/journey.json</c> is read into a
	/// <see cref="JourneySummary"/> without the full journey and without output.log / boarding-pass.json; a missing /
	/// corrupt / partial record for one folder is skipped and logged while the rest scan; and a persisted
	/// <see cref="JourneyState.Running"/> record whose id is absent from the supplied live ids is reported
	/// <see cref="JourneyState.Failed"/> (D-A-27).
	/// </summary>
	public class JourneyHistoryStoreTests
	{
		static void WriteRecord(DirectoryReference journeysRoot, string id, JourneyState status, DateTimeOffset createdAt)
		{
			DirectoryReference dir = DirectoryReference.Combine(journeysRoot, id);
			DirectoryReference.CreateDirectory(dir);
			JourneyRecord record = new JourneyRecord
			{
				Id = id,
				DisplayName = "Deploy " + id,
				PackageIdentifier = "pkg-" + id,
				CreatedAt = createdAt,
				Status = status,
				FlightPlan = new Dictionary<string, JsonNode>(),
			};
			File.WriteAllText(JourneyPaths.Record(dir).FullName, JsonSerializer.Serialize(record, UnrealOnboardJson.Options));
		}

		static void WriteRaw(DirectoryReference journeysRoot, string id, string rawJourneyJson)
		{
			DirectoryReference dir = DirectoryReference.Combine(journeysRoot, id);
			DirectoryReference.CreateDirectory(dir);
			File.WriteAllText(JourneyPaths.Record(dir).FullName, rawJourneyJson);
		}

		static JourneyHistoryStore MakeStore(IAppDirectories<UnrealOnboardPlugin> dirs, ILogger<JourneyHistoryStore> logger)
			=> new JourneyHistoryStore(dirs, logger);

		// The store evaluates liveness per record at read-time; the tests supply a provider over a fixed id set.
		static Func<string, bool> Live(params string[] ids)
		{
			HashSet<string> set = new HashSet<string>(ids, StringComparer.OrdinalIgnoreCase);
			return set.Contains;
		}

		[Fact]
		public async Task Valid_folder_reads_a_summary()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			DateTimeOffset created = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero);
			// The lightweight scan needs only journey.json.
			WriteRecord(root, "j1", JourneyState.Completed, created);

			JourneyHistoryStore store = MakeStore(dirs, new CapturingLogger<JourneyHistoryStore>());
			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live(), CancellationToken.None);

			JourneySummary summary = Assert.Single(summaries);
			Assert.Equal("j1", summary.Id);
			Assert.Equal("Deploy j1", summary.DisplayName);
			Assert.Equal(JourneyState.Completed, summary.Status);
			Assert.Equal(created, summary.CreatedAt);
		}

		[Fact]
		public async Task Corrupt_json_is_skipped_and_logged_while_the_rest_scan()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			WriteRecord(root, "good", JourneyState.Completed, DateTimeOffset.UtcNow);
			WriteRaw(root, "corrupt", "{ this is not valid json");

			CapturingLogger<JourneyHistoryStore> logger = new CapturingLogger<JourneyHistoryStore>();
			JourneyHistoryStore store = MakeStore(dirs, logger);
			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live(), CancellationToken.None);

			Assert.Equal("good", Assert.Single(summaries).Id);
			Assert.NotEmpty(logger.Warnings);
		}

		[Fact]
		public async Task Partial_record_missing_required_field_is_skipped_and_logged()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			WriteRecord(root, "good", JourneyState.Completed, DateTimeOffset.UtcNow);
			// Missing the required displayName — deserialize throws JsonException, so this folder is skipped.
			WriteRaw(root, "partial", "{\"id\":\"partial\",\"status\":\"Completed\",\"package\":{\"identifier\":\"pkg\",\"facets\":[]},\"flightPlan\":{}}");

			CapturingLogger<JourneyHistoryStore> logger = new CapturingLogger<JourneyHistoryStore>();
			JourneyHistoryStore store = MakeStore(dirs, logger);
			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live(), CancellationToken.None);

			Assert.Equal("good", Assert.Single(summaries).Id);
			Assert.NotEmpty(logger.Warnings);
		}

		[Fact]
		public async Task Missing_journey_json_folder_is_skipped_and_logged()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			WriteRecord(root, "good", JourneyState.Completed, DateTimeOffset.UtcNow);
			// An empty folder with no journey.json is skipped (logged), never surfaced as a placeholder summary.
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "empty"));

			CapturingLogger<JourneyHistoryStore> logger = new CapturingLogger<JourneyHistoryStore>();
			JourneyHistoryStore store = MakeStore(dirs, logger);
			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live(), CancellationToken.None);

			Assert.Equal("good", Assert.Single(summaries).Id);
			Assert.NotEmpty(logger.Warnings);
		}

		[Fact]
		public async Task Stale_Running_not_in_live_ids_is_reported_Failed()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			WriteRecord(root, "stale", JourneyState.Running, DateTimeOffset.UtcNow);

			JourneyHistoryStore store = MakeStore(dirs, new CapturingLogger<JourneyHistoryStore>());
			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live("some-other-id"), CancellationToken.None);

			Assert.Equal(JourneyState.Failed, Assert.Single(summaries).Status);
		}

		[Fact]
		public async Task Running_in_live_ids_stays_Running()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			WriteRecord(root, "live", JourneyState.Running, DateTimeOffset.UtcNow);

			JourneyHistoryStore store = MakeStore(dirs, new CapturingLogger<JourneyHistoryStore>());
			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live("live"), CancellationToken.None);

			Assert.Equal(JourneyState.Running, Assert.Single(summaries).Status);
		}

		[Fact]
		public async Task Duplicate_id_across_folders_is_skipped_and_logged()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			// Two folders whose journey.json carries the same Id (a copied/restored folder) — only one is returned.
			WriteRaw(root, "folder-a", "{\"id\":\"dup\",\"displayName\":\"A\",\"packageIdentifier\":\"pkg\",\"createdAt\":\"2026-07-23T10:00:00+00:00\",\"status\":\"Completed\",\"flightPlan\":{}}");
			WriteRaw(root, "folder-b", "{\"id\":\"dup\",\"displayName\":\"B\",\"packageIdentifier\":\"pkg\",\"createdAt\":\"2026-07-23T11:00:00+00:00\",\"status\":\"Completed\",\"flightPlan\":{}}");

			CapturingLogger<JourneyHistoryStore> logger = new CapturingLogger<JourneyHistoryStore>();
			JourneyHistoryStore store = MakeStore(dirs, logger);
			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live(), CancellationToken.None);

			Assert.Equal("dup", Assert.Single(summaries).Id);
			Assert.NotEmpty(logger.Warnings);
		}

		[Fact]
		public async Task Canceled_token_surfaces_OperationCanceledException()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference root = JourneyPaths.JourneysRoot(dirs);
			for (int i = 0; i < 5; i++)
			{
				WriteRecord(root, "j" + i, JourneyState.Completed, DateTimeOffset.UtcNow);
			}

			using CancellationTokenSource cts = new CancellationTokenSource();
			cts.Cancel();

			JourneyHistoryStore store = MakeStore(dirs, new CapturingLogger<JourneyHistoryStore>());

			// Cancellation surfaces as a canceled/faulted Task — never a silent partial or empty list.
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => store.ScanAsync(Live(), cts.Token));
		}

		[Fact]
		public async Task Absent_journeys_root_scans_to_empty()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			JourneyHistoryStore store = MakeStore(dirs, new CapturingLogger<JourneyHistoryStore>());

			IReadOnlyList<JourneySummary> summaries = await store.ScanAsync(Live(), CancellationToken.None);

			Assert.Empty(summaries);
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-history-{Guid.NewGuid():N}"));
				DirectoryReference.CreateDirectory(_root);
			}

			public DirectoryReference GetDataDirectory() => _root;
			public DirectoryReference GetCacheDirectory() => _root;

			public void Dispose()
			{
				try
				{
					Directory.Delete(_root.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}

		// Captures warning-level log entries so skip-and-log fault isolation can be asserted.
		sealed class CapturingLogger<T> : ILogger<T>
		{
			public List<string> Warnings { get; } = new List<string>();

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning)
				{
					Warnings.Add(formatter(state, exception));
				}
			}
		}
	}
}
