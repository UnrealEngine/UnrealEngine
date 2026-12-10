// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// Covers <see cref="FileBoardingPassSource"/>'s dropped-file ingest. A dropped pass lands in the <c>file-passes</c>
	/// data directory under an identifier slugified from its file name (id == on-disk name, D-A-5), so re-dropping the
	/// same name is the same catalog entry; a file no parser recognizes is stored nowhere. A pass is removed by file name
	/// only when the caller accepts its stored text.
	/// </summary>
	public class FileBoardingPassSourceTests
	{
		[Fact]
		public void A_password_default_is_rejected_before_content_is_copied_to_the_catalog()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			const string rawJson = """{"version":"v0.02","parameters":{"--secret":{"type":"password","label":"Secret","default":"synthetic-secret"}}}""";
			FileReference original = FileReference.Combine(dirs.GetCacheDirectory(), "original.json");
			DirectoryReference.CreateDirectory(original.Directory);
			FileReference.WriteAllText(original, rawJson);

			Assert.Null(source.AddDroppedPass(original.FullName));

			Assert.Equal(rawJson, FileReference.ReadAllText(original));
			Assert.False(FileReference.Exists(StoredPass(dirs, "original")));
			Assert.Empty(source.AddedPasses);
		}

		const string Ticket = "{\"version\":\"v0.02\",\"description\":\"Trailer\",\"stream\":\"//Project/Main\"}";

		[Fact]
		public void Characters_a_url_would_have_to_encode_are_slugified_out_of_the_identifier()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);

			CatalogEntry entry = Assert.IsType<CatalogEntry>(AddPass(source, "Project Main (v2)!.json", Ticket));

			Assert.Equal("Project-Main-v2", entry.Identifier);
			Assert.True(FileReference.Exists(StoredPass(dirs, "Project-Main-v2")));
		}

		[Fact]
		public async Task Stored_content_resolves_as_a_package_by_its_identifier()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			CatalogEntry entry = Assert.IsType<CatalogEntry>(AddPass(source, "project-main.json", Ticket));

			TravelPackage package = await source.ResolveAsync(entry.Identifier, CancellationToken.None);

			Assert.Equal("project-main", package.Identifier);
			Assert.Equal(Ticket, package.RawJson);
		}

		[Fact]
		public async Task Async_disk_reads_honor_cancellation()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			CatalogEntry entry = Assert.IsType<CatalogEntry>(AddPass(source, "project-main.json", Ticket));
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
			Assert.IsType<CatalogEntry>(AddPass(source, "new.json", Ticket));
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
		public void Re_adding_the_same_name_overwrites_the_stored_pass()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			const string updated = "{\"version\":\"v0.02\",\"description\":\"Trailer take 2\",\"stream\":\"//Project/Release\"}";

			AddPass(source, "project-main.json", Ticket);
			CatalogEntry entry = Assert.IsType<CatalogEntry>(AddPass(source, "project-main.json", updated));

			// id == on-disk name, so the same name is the same pass: one entry, carrying the newer content.
			Assert.Equal("Trailer take 2", entry.Label);
			Assert.Equal(new[] { "project-main" }, Identifiers(source.AddedPasses));
			Assert.Equal(updated, File.ReadAllText(StoredPass(dirs, "project-main").FullName));
		}

		[Fact]
		public void A_case_only_readd_preserves_one_stored_identity()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			const string updated = "{\"version\":\"v0.02\",\"description\":\"Trailer take 2\",\"stream\":\"//Project/Release\"}";

			CatalogEntry original = Assert.IsType<CatalogEntry>(AddPass(source, "Project-Main.json", Ticket));
			CatalogEntry replacement = Assert.IsType<CatalogEntry>(AddPass(source, "project-main.json", updated));

			Assert.Equal(original.Identifier, replacement.Identifier);
			Assert.Equal(new[] { original.Identifier }, Identifiers(source.AddedPasses));
			Assert.Equal(updated, File.ReadAllText(StoredPass(dirs, original.Identifier).FullName));
		}

		[Fact]
		public void Dropped_file_is_copied_in_under_its_slugified_name()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using TempPassFile dropped = new TempPassFile("project main.json", Ticket);
			FileBoardingPassSource source = MakeSource(dirs);

			CatalogEntry entry = Assert.IsType<CatalogEntry>(source.AddDroppedPass(dropped.FullName));

			Assert.Equal("project-main", entry.Identifier);
			Assert.Equal("Trailer", entry.Label);
			Assert.Equal(Ticket, File.ReadAllText(StoredPass(dirs, "project-main").FullName));
			// The scan cache was dropped, so the newly-stored pass lists without a further refresh.
			Assert.Equal(new[] { "project-main" }, Identifiers(source.AddedPasses));
		}

		[Fact]
		public void Unrecognized_dropped_file_is_stored_nowhere()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using TempPassFile dropped = new TempPassFile("project-main.json", "{\"version\":\"v0.01\"}");
			FileBoardingPassSource source = MakeSource(dirs);

			Assert.Null(source.AddDroppedPass(dropped.FullName));

			Assert.False(FileReference.Exists(StoredPass(dirs, "project-main")));
			Assert.Empty(source.AddedPasses);
		}

		[Fact]
		public void Re_adding_the_stored_file_is_a_successful_no_op()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			CatalogEntry original = Assert.IsType<CatalogEntry>(AddPass(source, "project-main.json", Ticket));

			CatalogEntry readded = Assert.IsType<CatalogEntry>(source.AddDroppedPass(StoredPass(dirs, original.Identifier).FullName));

			Assert.Equal(original.Identifier, readded.Identifier);
			Assert.Equal(Ticket, File.ReadAllText(StoredPass(dirs, original.Identifier).FullName));
			Assert.Single(source.AddedPasses);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task A_pass_stored_under_a_depot_file_name_is_removed_only_if_its_text_is_accepted(bool accepted)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			// The name earlier link opens gave the copy of a depot file named "Project Main - Trailer.json".
			FileReference stored = StoredPass(dirs, "Project-Main--Trailer");
			DirectoryReference.CreateDirectory(stored.Directory);
			FileReference.WriteAllText(stored, Ticket);
			Assert.Single(source.AddedPasses);
			string? checkedText = null;

			bool removed = await source.RemoveAddedIfAsync("Project Main - Trailer.json", (text, _) =>
			{
				checkedText = text;
				return Task.FromResult(accepted);
			}, CancellationToken.None);

			Assert.Equal(Ticket, checkedText);
			Assert.Equal(accepted, removed);
			Assert.Equal(!accepted, FileReference.Exists(stored));
			// The scan cache was dropped, so the catalog stops listing a removed pass without a further refresh.
			Assert.Equal(accepted ? 0 : 1, source.AddedPasses.Count);
		}

		[Fact]
		public async Task Without_a_pass_stored_under_that_name_no_text_is_checked()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			AddPass(source, "project-main.json", Ticket);

			// The check prints depot revisions, so a link to a file with no stored copy must not start one.
			Assert.False(await source.RemoveAddedIfAsync("project-release.json", (_, _) => throw new InvalidOperationException("No stored text to check."), CancellationToken.None));
			Assert.Single(source.AddedPasses);
		}

		[Fact]
		public async Task A_pass_dropped_while_the_stored_text_is_checked_is_kept()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			FileBoardingPassSource source = MakeSource(dirs);
			const string dropped = "{\"version\":\"v0.02\",\"description\":\"Trailer take 2\",\"stream\":\"//Project/Release\"}";
			AddPass(source, "project-main.json", Ticket);

			// The check waits on Perforce, and accepting the old text must not remove the pass the user dropped meanwhile.
			bool removed = await source.RemoveAddedIfAsync("project-main.json", (_, _) =>
			{
				AddPass(source, "project-main.json", dropped);
				return Task.FromResult(true);
			}, CancellationToken.None);

			Assert.False(removed);
			Assert.Equal(dropped, File.ReadAllText(StoredPass(dirs, "project-main").FullName));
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

			Assert.Null(AddPass(source, "project-main.json", Ticket));
			Assert.Empty(source.AddedPasses);
			source.RemoveAdded("project-main");
		}

		[Fact]
		public async Task App_directory_failure_preserves_each_file_source_entry_point_contract()
		{
			FailingAppDirectories dirs = new FailingAppDirectories();

			Assert.Null(AddPass(MakeSource(dirs), "project-main.json", Ticket));
			Assert.Empty(await ListEntriesAsync(MakeSource(dirs)));
			Assert.Empty(MakeSource(dirs).AddedPasses);
			Assert.Null(await MakeSource(dirs).HydrateAsync("project-main", CancellationToken.None));
			MakeSource(dirs).RemoveAdded("project-main");
			Assert.False(await MakeSource(dirs).RemoveAddedIfAsync("project-main.json", (_, _) => Task.FromResult(true), CancellationToken.None));
			await Assert.ThrowsAsync<PackageResolutionException>(() =>
				MakeSource(dirs).ResolveAsync("project-main", CancellationToken.None));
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

		static CatalogEntry? AddPass(FileBoardingPassSource source, string fileName, string content)
		{
			using TempPassFile file = new TempPassFile(fileName, content);
			return source.AddDroppedPass(file.FullName);
		}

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
