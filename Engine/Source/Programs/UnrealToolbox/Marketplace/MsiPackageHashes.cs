// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using System.Security.Cryptography;
using EpicGames.Core;

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// SHA-256 hashes of the MSI packages in an extracted deployment, in the form <see cref="MarketplaceToolDeployment.ExtractWithMsiHashesAsync"/> returns.
	/// The form matches Roost's archive extraction: keys are paths relative to the extraction folder with platform separators,
	/// compared case-insensitively only on Windows, and values are upper-case hex.
	/// </summary>
	static class MsiPackageHashes
	{
		/// <summary>
		/// Compares keys the way the platform compares paths.
		/// </summary>
		public static StringComparer KeyComparer => OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

		/// <summary>
		/// Creates an empty map that compares paths the way the platform does.
		/// </summary>
		public static Dictionary<string, string> Create()
			=> new Dictionary<string, string>(KeyComparer);

		/// <summary>
		/// Copies a source's map into one that compares paths the way the platform does, so the catalog's lookup does not depend on how the source built it.
		/// Two hashes for the same package path under that comparison leave no single package to trust.
		/// </summary>
		public static IReadOnlyDictionary<string, string> Copy(IReadOnlyDictionary<string, string> hashes)
		{
			Dictionary<string, string> copy = Create();
			foreach ((string key, string value) in hashes)
			{
				if (copy.TryGetValue(key, out string? existing) && !String.Equals(existing, value, StringComparison.OrdinalIgnoreCase))
				{
					throw new InvalidDataException($"The download listed different hashes for the MSI package '{key}'.");
				}
				copy[key] = value;
			}
			return copy;
		}

		/// <summary>
		/// Gets the key for a package below the extraction folder. The catalog looks packages up with the same key after moving that folder into place.
		/// </summary>
		public static string GetKey(string directory, string packagePath)
			=> Path.GetRelativePath(Path.GetFullPath(directory), Path.GetFullPath(packagePath));

		/// <summary>
		/// Whether Windows would run the file as an MSI package, whatever the case of its extension.
		/// </summary>
		public static bool IsMsiPackage(string path)
			=> path.EndsWith(".msi", StringComparison.OrdinalIgnoreCase);

		/// <summary>
		/// Hashes every MSI below a folder as it is now. Test-only: production sources use <see cref="ComputeVerifiedAsync"/> or
		/// <see cref="ComputeFromArchiveAsync"/>, which take each hash from verified content rather than from files that stay writable after extraction.
		/// Test sources that have no content tree or archive use this to stand in for them.
		/// Links are skipped, so a package reached through one is missing from the map and the catalog refuses to run it.
		/// </summary>
		internal static async Task<IReadOnlyDictionary<string, string>> ComputeAsync(DirectoryInfo directory, CancellationToken cancellationToken)
		{
			string root = Path.GetFullPath(directory.FullName);
			Dictionary<string, string> hashes = Create();
			foreach (string packagePath in EnumeratePackages(root))
			{
				cancellationToken.ThrowIfCancellationRequested();
				await using FileStream stream = OpenPackage(packagePath);
				hashes.Add(GetKey(root, packagePath), Convert.ToHexString(await SHA256.HashDataAsync(stream, cancellationToken)));
			}
			return hashes;
		}

		/// <summary>
		/// Hashes every MSI below a folder like <see cref="ComputeAsync"/>, checking each one in the same read against the content hash its source published under the same key.
		/// The extracted files stay writable after extraction checks them, so a package replaced since then is refused instead of having the replacement's hash recorded as expected.
		/// </summary>
		public static async Task<IReadOnlyDictionary<string, string>> ComputeVerifiedAsync(DirectoryInfo directory, IReadOnlyDictionary<string, IoHash> expectedContentHashes, CancellationToken cancellationToken)
		{
			string root = Path.GetFullPath(directory.FullName);
			Dictionary<string, string> hashes = Create();
			byte[] buffer = new byte[81920];
			foreach (string packagePath in EnumeratePackages(root))
			{
				cancellationToken.ThrowIfCancellationRequested();
				string key = GetKey(root, packagePath);
				if (!expectedContentHashes.TryGetValue(key, out IoHash expectedContentHash))
				{
					throw new InvalidDataException($"The MSI package '{key}' is not part of the published content.");
				}
				using IncrementalHash sha256 = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
				using Blake3.Hasher contentHash = Blake3.Hasher.New();
				await using (FileStream stream = OpenPackage(packagePath))
				{
					int length;
					while ((length = await stream.ReadAsync(buffer, cancellationToken)) > 0)
					{
						sha256.AppendData(buffer, 0, length);
						contentHash.Update(buffer.AsSpan(0, length));
					}
				}
				if (IoHash.FromBlake3(contentHash) != expectedContentHash)
				{
					throw new InvalidDataException($"The MSI package '{key}' changed after extraction checked it.");
				}
				hashes.Add(key, Convert.ToHexString(sha256.GetHashAndReset()));
			}
			return hashes;
		}

		static IEnumerable<string> EnumeratePackages(string root)
		{
			EnumerationOptions options = new EnumerationOptions
			{
				RecurseSubdirectories = true,
				AttributesToSkip = FileAttributes.ReparsePoint,
				IgnoreInaccessible = false,
			};
			return Directory.EnumerateFiles(root, "*", options).Where(IsMsiPackage);
		}

		static FileStream OpenPackage(string packagePath)
			=> new FileStream(packagePath, FileMode.Open, FileAccess.Read, FileShare.Read, 81920, useAsync: true);

		/// <summary>
		/// Hashes every MSI in a ZIP archive that was just extracted into a folder. The hashes come from the archive rather than the extracted files,
		/// so a package changed on disk after extraction no longer matches and the catalog refuses to run it.
		/// </summary>
		public static async Task<IReadOnlyDictionary<string, string>> ComputeFromArchiveAsync(Stream archiveStream, DirectoryInfo directory, CancellationToken cancellationToken)
		{
			string root = Path.GetFullPath(directory.FullName);
			Dictionary<string, string> hashes = Create();
			await using ZipArchive archive = await ZipArchive.CreateAsync(archiveStream, ZipArchiveMode.Read, leaveOpen: true, entryNameEncoding: null, cancellationToken);
			foreach (ZipArchiveEntry entry in archive.Entries.Where(entry => IsMsiPackage(entry.FullName)))
			{
				cancellationToken.ThrowIfCancellationRequested();
				await using Stream stream = await entry.OpenAsync(cancellationToken);
				string hash = Convert.ToHexString(await SHA256.HashDataAsync(stream, cancellationToken));
				// Extraction overwrites an earlier entry at the same path, so a repeated path has no single package to trust.
				if (!hashes.TryAdd(GetKey(root, Path.Combine(root, entry.FullName)), hash))
				{
					throw new InvalidDataException($"The archive contains more than one MSI package at '{entry.FullName}'.");
				}
			}
			return hashes;
		}
	}
}
