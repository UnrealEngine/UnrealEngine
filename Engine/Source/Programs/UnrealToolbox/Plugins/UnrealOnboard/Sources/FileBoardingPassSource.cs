// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.CompilerServices;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A boarding pass source backed by files in the plugin's <c>file-passes</c> data directory — pure <i>transport</i>.
/// Files on disk are the canonical catalog: dropping a file copies it in, deleting removes it. The source knows no
/// schema — it reads bytes and asks the registered <see cref="IPackageParser"/>s (first non-null wins) to turn
/// them into packages; a file no parser recognizes is ignored. The parsed catalog is cached and rebuilt off the
/// calling thread on demand, and invalidated when a file is added or removed.
/// </summary>
sealed class FileBoardingPassSource : IMutableTravelPackageSource
{
	readonly IReadOnlyList<IPackageParser> _parsers;
	readonly IAppDirectories<UnrealOnboardPlugin> _appDirectories;
	readonly ILogger<FileBoardingPassSource> _logger;

	readonly object _cacheLock = new object();
	List<CatalogEntry>? _cache;
	int _generation;

	public FileBoardingPassSource(IEnumerable<IPackageParser> parsers, IAppDirectories<UnrealOnboardPlugin> appDirectories, ILogger<FileBoardingPassSource> logger)
	{
		_parsers = [.. parsers];
		_appDirectories = appDirectories;
		_logger = logger;
	}

	/// <summary>Drops the scan cache so the next list re-reads the data directory from disk (D-A-20).</summary>
	public void Refresh() => InvalidateCache();

	public async IAsyncEnumerable<CatalogEntry> ListAsync([EnumeratorCancellation] CancellationToken ct)
	{
		// Build (or reuse) the cache off the calling thread, then yield — listing never blocks the UI on disk.
		IReadOnlyList<CatalogEntry> entries = await GetEntriesAsync(ct);
		foreach (CatalogEntry entry in entries)
		{
			ct.ThrowIfCancellationRequested();
			yield return entry;
		}
	}

	public async Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct)
	{
		// File entries are parsed at ingest, so their card detail is already built — return it directly (no fetch);
		// null if this source does not hold the identifier, so the aggregator tries the next source.
		IReadOnlyList<CatalogEntry> entries = await GetEntriesAsync(ct);
		CatalogEntry? entry = entries.FirstOrDefault(e => string.Equals(e.Identifier, identifier, StringComparison.OrdinalIgnoreCase));
		return entry == null ? null : new HydratedCard(entry.Presentation, entry.Detail);
	}

	// File-dropped passes carry no hero art today; this source owns no image locators.
	public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => Task.FromResult<byte[]?>(null);

	public async Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct)
	{
		ct.ThrowIfCancellationRequested();
		FileReference? file;
		try
		{
			file = await Task.Run(() => FindStoredFile(identifier), ct);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			_logger.LogWarning(ex, "Unable to locate boarding pass '{Identifier}'.", identifier);
			throw new PackageResolutionException(identifier, $"Package '{identifier}' could not be read.");
		}
		if (file == null)
		{
			throw new PackageNotFoundException(identifier);
		}
		string rawJson;
		try
		{
			rawJson = await FileReference.ReadAllTextAsync(file, ct);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			_logger.LogWarning(ex, "Unable to read boarding pass '{Identifier}' from '{File}'.", identifier, file);
			throw new PackageResolutionException(identifier, $"Package '{identifier}' could not be read.");
		}
		foreach (IPackageParser parser in _parsers)
		{
			if (parser.TryParsePackage(identifier, rawJson) is TravelPackage package)
			{
				return package;
			}
		}
		throw new PackageResolutionException(identifier, $"Package '{identifier}' has an unrecognized format.");
	}

	/// <summary>
	/// Copies a dropped file into the data directory and returns its catalog entry. Returns null if the file is
	/// unreadable, cannot be stored, or no registered parser recognizes it.
	/// </summary>
	public CatalogEntry? AddDroppedPass(string filePath)
	{
		FileReference source = new FileReference(filePath);
		string? rawJson = TryReadText(source);
		return rawJson == null ? null : Store(source, rawJson);
	}

	/// <summary>The file-backed passes currently on disk, so the UI can list and remove them.</summary>
	public IReadOnlyList<CatalogEntry> AddedPasses => GetEntries();

	/// <summary>Removes a file-backed pass by deleting its file from the data directory.</summary>
	public void RemoveAdded(string identifier)
	{
		try
		{
			FileReference? file = FindStoredFile(identifier);
			if (file == null)
			{
				return;
			}
			FileReference.Delete(file);
			InvalidateCache();
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			_logger.LogWarning(ex, "Unable to remove boarding pass '{Identifier}'.", identifier);
		}
	}

	/// <summary>
	/// Deletes the file-backed pass stored under the identifier a file name maps to if <paramref name="accept"/> accepts
	/// its text, and returns whether it did.
	/// </summary>
	public async Task<bool> RemoveAddedIfAsync(string fileName, Func<string, CancellationToken, Task<bool>> accept, CancellationToken ct)
	{
		string identifier = IdentifierFor(fileName);
		try
		{
			FileReference? file = FindStoredFile(identifier);
			if (file == null || TryReadText(file) is not string text || !await accept(text, ct))
			{
				return false;
			}
			// accept can wait on Perforce, so a pass dropped under this name in the meantime replaced the text it accepted.
			if (TryReadText(file) != text)
			{
				return false;
			}
			FileReference.Delete(file);
			InvalidateCache();
			return true;
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			_logger.LogWarning(ex, "Unable to remove boarding pass '{Identifier}'.", identifier);
			return false;
		}
	}

	// Confirms a parser recognizes the payload, copies the file byte-for-byte into the data directory under its
	// identifier (so id == on-disk name), drops the scan cache, and returns the stored entry. Null, with nothing written,
	// when no parser recognizes the payload or storage is unavailable.
	CatalogEntry? Store(FileReference source, string rawJson)
	{
		string identifier = IdentifierFor(source.FullName);
		try
		{
			FileReference dest = FindStoredFile(identifier) ?? FileReference.Combine(PassesDir(), identifier + ".json");
			string storedIdentifier = Path.GetFileNameWithoutExtension(dest.FullName);
			CatalogEntry? entry = ParseEntry(storedIdentifier, dest, rawJson);
			if (entry == null)
			{
				_logger.LogWarning("Ignoring boarding pass '{Identifier}': no parser recognizes it.", identifier);
				return null;
			}
			if (source != dest)
			{
				File.Copy(source.FullName, dest.FullName, overwrite: true);
			}
			InvalidateCache();
			return entry;
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			_logger.LogWarning(ex, "Unable to store boarding pass '{Identifier}'.", identifier);
			return null;
		}
	}

	// A URL-safe identifier from a file name, so it needs no percent-encoding as a deep link's
	// locator (unreal-onboard://launch/travel-package/catalog/byId/<id>).
	static string IdentifierFor(string name) => Slugify(Path.GetFileNameWithoutExtension(name));

	DirectoryReference PassesDir()
	{
		DirectoryReference dir = DirectoryReference.Combine(_appDirectories.GetDataDirectory(), "file-passes");
		DirectoryReference.CreateDirectory(dir);
		return dir;
	}

	FileReference? FindStoredFile(string identifier)
	{
		foreach (string path in Directory.EnumerateFiles(PassesDir().FullName, "*.json"))
		{
			if (string.Equals(Path.GetFileNameWithoutExtension(path), identifier, StringComparison.OrdinalIgnoreCase))
			{
				return new FileReference(path);
			}
		}
		return null;
	}

	async Task<IReadOnlyList<CatalogEntry>> GetEntriesAsync(CancellationToken ct)
	{
		ct.ThrowIfCancellationRequested();
		int generation;
		lock (_cacheLock)
		{
			if (_cache != null)
			{
				return _cache;
			}
			generation = _generation;
		}
		List<CatalogEntry> scanned = await Task.Run(() => Scan(ct).ToList(), ct);
		lock (_cacheLock)
		{
			if (_cache != null)
			{
				return _cache;
			}
			if (generation == _generation)
			{
				_cache = scanned;
			}
			return scanned;
		}
	}

	List<CatalogEntry> GetEntries()
	{
		int generation;
		lock (_cacheLock)
		{
			if (_cache != null)
			{
				return _cache;
			}
			generation = _generation;
		}
		List<CatalogEntry> scanned = Scan(CancellationToken.None).ToList();
		lock (_cacheLock)
		{
			if (_cache != null)
			{
				return _cache;
			}
			if (generation == _generation)
			{
				_cache = scanned;
			}
			return scanned;
		}
	}

	void InvalidateCache()
	{
		lock (_cacheLock)
		{
			_cache = null;
			_generation++;
		}
	}

	IEnumerable<CatalogEntry> Scan(CancellationToken ct)
	{
		string[] paths;
		try
		{
			paths = Directory.GetFiles(PassesDir().FullName, "*.json");
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			_logger.LogWarning(ex, "Unable to scan stored boarding passes.");
			yield break;
		}
		foreach (string path in paths)
		{
			ct.ThrowIfCancellationRequested();
			FileReference file = new FileReference(path);
			string? rawJson = TryReadText(file);
			if (rawJson == null)
			{
				continue;
			}
			CatalogEntry? entry = ParseEntry(Path.GetFileNameWithoutExtension(path), file, rawJson);
			if (entry != null)
			{
				yield return entry;
			}
			else
			{
				_logger.LogWarning("Skipping '{File}': no parser recognizes it.", file);
			}
		}
	}

	// First parser to recognize the payload wins; null if none does.
	CatalogEntry? ParseEntry(string identifier, FileReference file, string rawJson)
	{
		PackageRef reference = new PackageRef("file", file.FullName);
		foreach (IPackageParser parser in _parsers)
		{
			if (parser.TryParseEntry(identifier, reference, rawJson) is CatalogEntry entry)
			{
				return entry;
			}
		}
		return null;
	}

	// A URL-safe identifier: characters outside the RFC 3986 unreserved set (letters, digits, '-' '_' '.' '~')
	// become '-', runs collapse, and leading/trailing '-' are trimmed, so the id drops straight into a deep-link
	// URL with no encoding. Deterministic, so re-dropping the same file maps to the same entry (D-A-5).
	static string Slugify(string name)
	{
		StringBuilder sb = new StringBuilder(name.Length);
		foreach (char c in name)
		{
			if (char.IsAsciiLetterOrDigit(c) || c is '-' or '_' or '.' or '~')
			{
				sb.Append(c);
			}
			else if (sb.Length > 0 && sb[sb.Length - 1] != '-')
			{
				sb.Append('-');
			}
		}
		string slug = sb.ToString().Trim('-');
		return slug.Length > 0 ? slug : "pass";
	}

	string? TryReadText(FileReference file)
	{
		try
		{
			return FileReference.ReadAllText(file);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			_logger.LogWarning(ex, "Skipping unreadable boarding pass '{File}'.", file);
			return null;
		}
	}
}
