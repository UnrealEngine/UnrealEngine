// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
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
	/// Covers <see cref="P4BoardingPassSource"/>'s configured-manifest surface — the depot paths the settings section and
	/// the <c>add/catalog-source</c> deep link write, with the add/remove rules (trimmed, case-insensitive, blank
	/// rejected) and the return value each reports so the caller knows whether to reload. Everything the source fetches
	/// Production fetching runs <c>p4 print</c> against the user's ambient Perforce environment (D-PF-1). The injected
	/// text-print seam lets the refresh regression control one ticket fetch without a Perforce service.
	/// </summary>
	public class P4BoardingPassSourceTests
	{
		const string Manifest = "//depot/usr/onboard/catalog/manifest.json";
		const string Ticket = "//depot/usr/onboard/tool.json";
		const string ManifestText = """{"manifestVersion":"1.0","packages":[{"id":"tool","label":"Tool","source":{"type":"perforce","path":"//depot/usr/onboard/tool.json"}}]}""";
		const string OldTicketText = """{"version":"v0.02","description":"Old","stream":"//Fortnite/Old"}""";
		const string NewTicketText = """{"version":"v0.02","description":"New","stream":"//Fortnite/New"}""";

		[Fact]
		public void No_manifest_path_is_configured_by_default()
		{
			using TempSource temp = new TempSource();

			Assert.Empty(temp.Source.ConfiguredPaths);
		}

		[Fact]
		public void Added_manifest_path_is_configured_and_reported_added()
		{
			using TempSource temp = new TempSource();

			Assert.True(temp.Source.AddManifestPath(Manifest));
			Assert.Equal(new[] { Manifest }, temp.Source.ConfiguredPaths);
		}

		[Fact]
		public void Added_manifest_path_is_trimmed()
		{
			using TempSource temp = new TempSource();

			Assert.True(temp.Source.AddManifestPath($"  {Manifest}\t"));
			Assert.Equal(new[] { Manifest }, temp.Source.ConfiguredPaths);
		}

		[Fact]
		public void Duplicate_manifest_path_is_ignored_case_insensitively()
		{
			using TempSource temp = new TempSource();
			temp.Source.AddManifestPath(Manifest);

			// False is how the caller knows nothing changed, so no catalog reload is triggered for a no-op add.
			Assert.False(temp.Source.AddManifestPath(Manifest.ToUpperInvariant()));
			Assert.Equal(new[] { Manifest }, temp.Source.ConfiguredPaths);
		}

		[Theory]
		[InlineData("")]
		[InlineData("   ")]
		public void Blank_manifest_path_is_ignored(string path)
		{
			using TempSource temp = new TempSource();

			Assert.False(temp.Source.AddManifestPath(path));
			Assert.Empty(temp.Source.ConfiguredPaths);
		}

		[Fact]
		public void Configured_manifest_path_is_removed_case_insensitively()
		{
			using TempSource temp = new TempSource();
			temp.Source.AddManifestPath(Manifest);

			Assert.True(temp.Source.RemoveManifestPath(Manifest.ToUpperInvariant()));
			Assert.Empty(temp.Source.ConfiguredPaths);
		}

		[Fact]
		public void Removing_an_unconfigured_manifest_path_reports_nothing_removed()
		{
			using TempSource temp = new TempSource();
			temp.Source.AddManifestPath(Manifest);

			Assert.False(temp.Source.RemoveManifestPath("//depot/other/manifest.json"));
			Assert.Equal(new[] { Manifest }, temp.Source.ConfiguredPaths);
		}

		[Fact]
		public void Configured_manifest_paths_persist_to_the_settings_file()
		{
			using TempSource temp = new TempSource();
			temp.Source.AddManifestPath(Manifest);

			// The add writes through JsonConfig, so the path survives a restart without a further save from the caller.
			JsonConfig<UnrealOnboardSettings> reloaded = new JsonConfig<UnrealOnboardSettings>(temp.SettingsFile);
			reloaded.LoadSettings();

			Assert.Equal(new[] { Manifest }, reloaded.Current.P4ManifestPaths);
		}

		[Fact]
		public async Task A_hydration_started_before_refresh_cannot_become_current()
		{
			TaskCompletionSource<string?> firstTicket = new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously);
			int ticketFetches = 0;
			TempSource? temp = null;
			Task<string?> PrintAsync(string path, CancellationToken _)
			{
				if (path == Manifest)
				{
					return Task.FromResult<string?>(ManifestText);
				}
				if (path != Ticket)
				{
					throw new InvalidOperationException($"Unexpected depot path '{path}'.");
				}
				if (Interlocked.Increment(ref ticketFetches) == 1)
				{
					temp!.Source.Refresh();
					return firstTicket.Task;
				}
				return Task.FromResult<string?>(NewTicketText);
			}

			using TempSource ownedTemp = new TempSource(PrintAsync, new IPackageParser[] { new V002BoardingPassParser() });
			temp = ownedTemp;
			ownedTemp.Source.AddManifestPath(Manifest);
			await ListEntriesAsync(ownedTemp.Source);

			Task<HydratedCard?> staleHydration = ownedTemp.Source.HydrateAsync("tool", CancellationToken.None);
			Assert.False(staleHydration.IsCompleted);
			firstTicket.SetResult(OldTicketText);
			await staleHydration;
			await ListEntriesAsync(ownedTemp.Source);

			HydratedCard current = Assert.IsType<HydratedCard>(await ownedTemp.Source.HydrateAsync("tool", CancellationToken.None));
			BoardingPassPresentation presentation = Assert.IsType<BoardingPassPresentation>(current.Presentation);
			Assert.Equal("//Fortnite/New", presentation.Stream);
			Assert.Equal(2, Volatile.Read(ref ticketFetches));
		}

		// --- Harness -----------------------------------------------------------------------------------------------

		// A source over a throwaway settings file, cleaned up on dispose. No parser is registered: nothing here parses a
		// payload, and no manifest path is configured until a test adds one, so nothing is fetched either.
		sealed class TempSource : IDisposable
		{
			public FileReference SettingsFile { get; }
			public P4BoardingPassSource Source { get; }

			public TempSource(Func<string, CancellationToken, Task<string?>>? printAsync = null, IEnumerable<IPackageParser>? parsers = null)
			{
				SettingsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"uc-p4src-{Guid.NewGuid():N}.json"));
				Source = new P4BoardingPassSource(
					new JsonConfig<UnrealOnboardSettings>(SettingsFile),
					new ManifestLoader(new NoopLogger<ManifestLoader>()),
					parsers ?? Array.Empty<IPackageParser>(),
					new NoopLogger<P4BoardingPassSource>(),
					printAsync);
			}

			public void Dispose()
			{
				try
				{
					File.Delete(SettingsFile.FullName);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}

		static async Task<IReadOnlyList<CatalogEntry>> ListEntriesAsync(P4BoardingPassSource source)
		{
			List<CatalogEntry> entries = new List<CatalogEntry>();
			await foreach (CatalogEntry entry in source.ListAsync(CancellationToken.None))
			{
				entries.Add(entry);
			}
			return entries;
		}

		// Swallows all log entries — these tests assert observable state, not logging.
		sealed class NoopLogger<T> : ILogger<T>
		{
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => false;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) { }
		}
	}
}
