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
	/// Covers <see cref="FileBoardingPassSource"/>'s two ingest paths — a dropped file and already-fetched content
	/// (<see cref="FileBoardingPassSource.AddPassFromContent"/>, the path a <c>launch/travel-package/p4/byDepotPath</c>
	/// deep link takes after its <c>p4 print</c>). Both land the pass in the <c>file-passes</c> data directory under an
	/// identifier slugified from the supplied name (id == on-disk name, D-A-5), so the same pass arriving either way is
	/// the same catalog entry; content no parser recognizes is stored nowhere.
	/// </summary>
	public class FileBoardingPassSourceTests
	{
		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void A_password_default_is_rejected_before_content_is_copied_to_the_catalog(bool dropped)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			const string rawJson = """{"version":"v0.02","parameters":{"--secret":{"type":"password","label":"Secret","default":"synthetic-secret"}}}""";
			CatalogEntry? entry;
			if (dropped)
			{
				FileReference original = FileReference.Combine(dirs.GetCacheDirectory(), "original.json");
				DirectoryReference.CreateDirectory(original.Directory);
				FileReference.WriteAllText(original, rawJson);
				entry = source.AddDroppedPass(original.FullName);
				Assert.Equal(rawJson, FileReference.ReadAllText(original));
			}
			else
			{
				entry = source.AddPassFromContent("original.json", rawJson);
			}
			Assert.Null(entry);
			Assert.False(FileReference.Exists(StoredPass(dirs, "original")));
			Assert.Empty(source.AddedPasses);
		}

		const string Ticket = "{\"version\":\"v0.02\",\"description\":\"Trailer\",\"stream\":\"//Fortnite/Main\"}";

		[Fact]
		public void Content_is_stored_under_the_slugified_name()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);

			CatalogEntry entry = Assert.IsType<CatalogEntry>(source.AddPassFromContent("fortnite-main.json", Ticket));

			Assert.Equal("fortnite-main", entry.Identifier);
			Assert.Equal("Trailer", entry.Label);
			Assert.Equal(Ticket, File.ReadAllText(StoredPass(dirs, "fortnite-main").FullName));
			// The scan cache was dropped, so the newly-stored pass lists without a further refresh.
			Assert.Equal(new[] { "fortnite-main" }, Identifiers(source.AddedPasses));
		}

		[Fact]
		public void Characters_a_url_would_have_to_encode_are_slugified_out_of_the_identifier()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);

			CatalogEntry entry = Assert.IsType<CatalogEntry>(source.AddPassFromContent("Fortnite Main (v2)!.json", Ticket));

			Assert.Equal("Fortnite-Main-v2", entry.Identifier);
			Assert.True(FileReference.Exists(StoredPass(dirs, "Fortnite-Main-v2")));
		}

		[Fact]
		public async Task Stored_content_resolves_as_a_package_by_its_identifier()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			CatalogEntry entry = Assert.IsType<CatalogEntry>(source.AddPassFromContent("fortnite-main.json", Ticket));

			// A real catalog entry, not an ephemeral one: the identifier resolves back to the package through the
			// source's own resolve, which is what the flight plan and the journey record then run on.
			TravelPackage package = await source.ResolveAsync(entry.Identifier, CancellationToken.None);

			Assert.Equal("fortnite-main", package.Identifier);
			Assert.Equal(Ticket, package.RawJson);
		}

		[Fact]
		public async Task Async_disk_reads_honor_cancellation()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			CatalogEntry entry = Assert.IsType<CatalogEntry>(source.AddPassFromContent("fortnite-main.json", Ticket));
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => source.HydrateAsync(entry.Identifier, cancellation.Token));
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => source.ResolveAsync(entry.Identifier, cancellation.Token));
		}

		[Fact]
		public async Task A_scan_started_before_an_add_cannot_become_the_current_cache()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using BlockingParser parser = new BlockingParser("old");
			FileReference old = StoredPass(dirs, "old");
			DirectoryReference.CreateDirectory(old.Directory);
			FileReference.WriteAllText(old, Ticket);
			FileBoardingPassSource source = MakeSource(dirs, parser);

			Task<IReadOnlyList<CatalogEntry>> staleScan = ListEntriesAsync(source);
			await parser.Entered.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.IsType<CatalogEntry>(source.AddPassFromContent("new.json", Ticket));
			parser.Release();
			await staleScan;

			IReadOnlyList<CatalogEntry> current = await ListEntriesAsync(source);
			Assert.Contains(current, entry => entry.Identifier == "old");
			Assert.Contains(current, entry => entry.Identifier == "new");
		}

		[Fact]
		public async Task Missing_async_resolution_preserves_package_not_found()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);

			await Assert.ThrowsAsync<PackageNotFoundException>(() => source.ResolveAsync("missing", CancellationToken.None));
		}

		[Fact]
		public void Unrecognized_content_is_stored_nowhere()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);

			Assert.Null(source.AddPassFromContent("fortnite-main.json", "{\"version\":\"v0.01\"}"));

			Assert.False(FileReference.Exists(StoredPass(dirs, "fortnite-main")));
			Assert.Empty(source.AddedPasses);
		}

		[Fact]
		public void Re_adding_the_same_name_overwrites_the_stored_pass()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			const string updated = "{\"version\":\"v0.02\",\"description\":\"Trailer take 2\",\"stream\":\"//Fortnite/Release\"}";

			source.AddPassFromContent("fortnite-main.json", Ticket);
			CatalogEntry entry = Assert.IsType<CatalogEntry>(source.AddPassFromContent("fortnite-main.json", updated));

			// id == on-disk name, so the same name is the same pass: one entry, carrying the newer content.
			Assert.Equal("Trailer take 2", entry.Label);
			Assert.Equal(new[] { "fortnite-main" }, Identifiers(source.AddedPasses));
			Assert.Equal(updated, File.ReadAllText(StoredPass(dirs, "fortnite-main").FullName));
		}

		[Fact]
		public void A_case_only_readd_preserves_one_stored_identity()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			const string updated = "{\"version\":\"v0.02\",\"description\":\"Trailer take 2\",\"stream\":\"//Fortnite/Release\"}";

			CatalogEntry original = Assert.IsType<CatalogEntry>(source.AddPassFromContent("Fortnite-Main.json", Ticket));
			CatalogEntry replacement = Assert.IsType<CatalogEntry>(source.AddPassFromContent("fortnite-main.json", updated));

			Assert.Equal(original.Identifier, replacement.Identifier);
			Assert.Equal(new[] { original.Identifier }, Identifiers(source.AddedPasses));
			Assert.Equal(updated, File.ReadAllText(StoredPass(dirs, original.Identifier).FullName));
		}

		[Fact]
		public void Content_and_a_dropped_file_of_the_same_name_are_the_same_pass()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using TempPassFile dropped = new TempPassFile("fortnite-main.json", Ticket);
			FileBoardingPassSource source = MakeSource(dirs);

			CatalogEntry fromFile = Assert.IsType<CatalogEntry>(source.AddDroppedPass(dropped.FullName));
			CatalogEntry fromContent = Assert.IsType<CatalogEntry>(source.AddPassFromContent("fortnite-main.json", Ticket));

			Assert.Equal(fromFile.Identifier, fromContent.Identifier);
			Assert.Equal(new[] { "fortnite-main" }, Identifiers(source.AddedPasses));
		}

		[Fact]
		public void Dropped_file_is_copied_in_under_its_slugified_name()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using TempPassFile dropped = new TempPassFile("fortnite main.json", Ticket);
			FileBoardingPassSource source = MakeSource(dirs);

			CatalogEntry entry = Assert.IsType<CatalogEntry>(source.AddDroppedPass(dropped.FullName));

			Assert.Equal("fortnite-main", entry.Identifier);
			Assert.Equal(Ticket, File.ReadAllText(StoredPass(dirs, "fortnite-main").FullName));
		}

		[Fact]
		public void Unrecognized_dropped_file_is_stored_nowhere()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using TempPassFile dropped = new TempPassFile("fortnite-main.json", "{\"version\":\"v0.01\"}");
			FileBoardingPassSource source = MakeSource(dirs);

			Assert.Null(source.AddDroppedPass(dropped.FullName));

			Assert.False(FileReference.Exists(StoredPass(dirs, "fortnite-main")));
			Assert.Empty(source.AddedPasses);
		}

		[Fact]
		public void Re_adding_the_stored_file_is_a_successful_no_op()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			CatalogEntry original = Assert.IsType<CatalogEntry>(source.AddPassFromContent("fortnite-main.json", Ticket));

			CatalogEntry readded = Assert.IsType<CatalogEntry>(source.AddDroppedPass(StoredPass(dirs, original.Identifier).FullName));

			Assert.Equal(original.Identifier, readded.Identifier);
			Assert.Equal(Ticket, File.ReadAllText(StoredPass(dirs, original.Identifier).FullName));
			Assert.Single(source.AddedPasses);
		}

		[Fact]
		public void A_directory_named_json_is_rejected_without_throwing()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			string directory = Path.Combine(dirs.GetDataDirectory().FullName, "not-a-file.json");
			Directory.CreateDirectory(directory);

			Assert.Null(source.AddDroppedPass(directory));
		}

		[Fact]
		public void Unavailable_storage_does_not_escape_add_list_or_remove()
		{
			using BlockedAppDirectories dirs = new BlockedAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);

			Assert.Null(source.AddPassFromContent("fortnite-main.json", Ticket));
			Assert.Empty(source.AddedPasses);
			source.RemoveAdded("fortnite-main");
		}

		[Fact]
		public async Task App_directory_failure_preserves_each_file_source_entry_point_contract()
		{
			FailingAppDirectories dirs = new FailingAppDirectories();

			Assert.Null(MakeSource(dirs).AddPassFromContent("fortnite-main.json", Ticket));
			Assert.Empty(await ListEntriesAsync(MakeSource(dirs)));
			Assert.Empty(MakeSource(dirs).AddedPasses);
			Assert.Null(await MakeSource(dirs).HydrateAsync("fortnite-main", CancellationToken.None));
			MakeSource(dirs).RemoveAdded("fortnite-main");
			await Assert.ThrowsAsync<PackageResolutionException>(() =>
				MakeSource(dirs).ResolveAsync("fortnite-main", CancellationToken.None));
		}

		[Fact]
		public async Task Unrecognized_stored_content_reports_resolution_failure()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			FileReference stored = StoredPass(dirs, "unrecognized");
			DirectoryReference.CreateDirectory(stored.Directory);
			FileReference.WriteAllText(stored, "{\"version\":\"v0.01\"}");

			PackageResolutionException exception = await Assert.ThrowsAsync<PackageResolutionException>(
				() => source.ResolveAsync("UNRECOGNIZED", CancellationToken.None));

			Assert.Equal("UNRECOGNIZED", exception.Identifier);
		}

		// --- Harness -----------------------------------------------------------------------------------------------

		static FileBoardingPassSource MakeSource(IAppDirectories<UnrealOnboardPlugin> dirs)
			=> MakeSource(dirs, new BoardingPassParser());

		static FileBoardingPassSource MakeSource(IAppDirectories<UnrealOnboardPlugin> dirs, IPackageParser parser)
			=> new FileBoardingPassSource(
				new IPackageParser[] { parser },
				dirs,
				new NoopLogger<FileBoardingPassSource>());

		static async Task<IReadOnlyList<CatalogEntry>> ListEntriesAsync(FileBoardingPassSource source)
		{
			List<CatalogEntry> entries = new List<CatalogEntry>();
			await foreach (CatalogEntry entry in source.ListAsync(CancellationToken.None))
			{
				entries.Add(entry);
			}
			return entries;
		}

		// Where the source stores a pass: one file per identifier, named by it.
		static FileReference StoredPass(IAppDirectories<UnrealOnboardPlugin> dirs, string identifier)
			=> FileReference.Combine(DirectoryReference.Combine(dirs.GetDataDirectory(), "file-passes"), identifier + ".json");

		static IEnumerable<string> Identifiers(IReadOnlyList<CatalogEntry> entries)
		{
			foreach (CatalogEntry entry in entries)
			{
				yield return entry.Identifier;
			}
		}

		// A boarding-pass file outside the data directory, standing in for one the user drops.
		sealed class TempPassFile : IDisposable
		{
			readonly DirectoryReference _dir;

			public string FullName { get; }

			public TempPassFile(string fileName, string content)
			{
				_dir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-drop-{Guid.NewGuid():N}"));
				DirectoryReference.CreateDirectory(_dir);
				FullName = Path.Combine(_dir.FullName, fileName);
				File.WriteAllText(FullName, content);
			}

			public void Dispose()
			{
				try
				{
					Directory.Delete(_dir.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}

		sealed class BlockingParser : IPackageParser, IDisposable
		{
			readonly BoardingPassParser _inner = new BoardingPassParser();
			readonly string _identifier;
			readonly ManualResetEventSlim _release = new ManualResetEventSlim();
			readonly TaskCompletionSource _entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public BlockingParser(string identifier) => _identifier = identifier;

			public Task Entered => _entered.Task;

			public CatalogEntry? TryParseEntry(string identifier, PackageRef reference, string rawJson)
			{
				if (identifier == _identifier)
				{
					_entered.TrySetResult();
					_release.Wait();
				}
				return _inner.TryParseEntry(identifier, reference, rawJson);
			}

			public TravelPackage? TryParsePackage(string identifier, string rawJson)
				=> _inner.TryParsePackage(identifier, rawJson);

			public void Release() => _release.Set();

			public void Dispose()
			{
				_release.Set();
				_release.Dispose();
			}
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-filesrc-{Guid.NewGuid():N}"));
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

		// Makes the configured data path an existing file, so every attempt to create file-passes beneath it fails.
		sealed class BlockedAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly string _root;
			readonly DirectoryReference _blocked;

			public BlockedAppDirectories()
			{
				_root = Path.Combine(Path.GetTempPath(), $"uc-filesrc-blocked-{Guid.NewGuid():N}");
				Directory.CreateDirectory(_root);
				string file = Path.Combine(_root, "data");
				File.WriteAllText(file, "blocked");
				_blocked = new DirectoryReference(file);
			}

			public DirectoryReference GetDataDirectory() => _blocked;
			public DirectoryReference GetCacheDirectory() => _blocked;

			public void Dispose() => Directory.Delete(_root, recursive: true);
		}

		sealed class FailingAppDirectories : IAppDirectories<UnrealOnboardPlugin>
		{
			public DirectoryReference GetDataDirectory() => throw new AppDirectoryException("Data directory unavailable.");
			public DirectoryReference GetCacheDirectory() => throw new NotSupportedException();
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
