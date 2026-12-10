// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class MsiPackageHashesTests : IDisposable
	{
		readonly DirectoryInfo _directory = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(MsiPackageHashesTests), Guid.NewGuid().ToString("N")));

		public void Dispose()
		{
			_directory.Refresh();
			if (_directory.Exists)
			{
				_directory.Delete(recursive: true);
			}
		}

		// The catalog finds each package by the key Roost's archive extraction produces, and Windows runs any .msi case as an MSI.
		[Fact]
		public async Task HashesEachMsiByRelativePathInRoostForm()
		{
			Write("Toolbox.json", "{}");
			Write(Path.Combine("Packages", "LaunchIt.MSI"), "package");
			Write(Path.Combine("Packages", "Nested", "Helper.msi"), "helper");
			Write("readme.txt", "notes");
			Write("LaunchIt.msix", "not a Windows Installer package");

			IReadOnlyDictionary<string, string> hashes = await MsiPackageHashes.ComputeAsync(_directory, CancellationToken.None);

			Assert.Equal(2, hashes.Count);
			Assert.Equal(Sha256("package"), hashes[Path.Combine("Packages", "LaunchIt.MSI")]);
			Assert.Equal(Sha256("helper"), hashes[Path.Combine("Packages", "Nested", "Helper.msi")]);
			Assert.All(hashes.Values, hash => Assert.Matches("^[0-9A-F]{64}$", hash));
			Assert.Equal(OperatingSystem.IsWindows(), hashes.ContainsKey(Path.Combine("packages", "launchit.msi")));
		}

		// Extraction writes to a staging folder that the catalog then moves into place, so a key must not depend on the folder.
		[Fact]
		public async Task KeysStillFindThePackageAfterTheExtractionFolderMoves()
		{
			Write(Path.Combine("nested", "LaunchIt.msi"), "package");
			IReadOnlyDictionary<string, string> hashes = await MsiPackageHashes.ComputeAsync(_directory, CancellationToken.None);
			string promoted = _directory.FullName + "-promoted";
			Directory.Move(_directory.FullName, promoted);
			try
			{
				string key = MsiPackageHashes.GetKey(promoted + Path.DirectorySeparatorChar, Path.Combine(promoted, "nested", "LaunchIt.msi"));

				Assert.Equal(Path.Combine("nested", "LaunchIt.msi"), key);
				Assert.Equal(Sha256("package"), ToolCatalog.GetExpectedMsiSha256(hashes, key, retainedSha256: null));
			}
			finally
			{
				Directory.Move(promoted, _directory.FullName);
			}
		}

		// A package reached through a link is left out, so the catalog refuses it instead of trusting whatever the link points at.
		[Fact]
		public async Task PackagesReachedThroughLinksAreLeftOut()
		{
			DirectoryInfo outside = Directory.CreateDirectory(_directory.FullName + "-outside");
			try
			{
				File.WriteAllText(Path.Combine(outside.FullName, "Outside.msi"), "outside");
				Write("Contained.msi", "contained");
				bool created = false;
				try
				{
					File.CreateSymbolicLink(Path.Combine(_directory.FullName, "Linked.msi"), Path.Combine(outside.FullName, "Outside.msi"));
					Directory.CreateSymbolicLink(Path.Combine(_directory.FullName, "LinkedFolder"), outside.FullName);
					created = true;
				}
				catch (Exception ex) when (ex is UnauthorizedAccessException or IOException)
				{
				}
				Assert.SkipUnless(created, "The current user cannot create symbolic links.");

				IReadOnlyDictionary<string, string> hashes = await MsiPackageHashes.ComputeAsync(_directory, CancellationToken.None);

				Assert.Equal("Contained.msi", Assert.Single(hashes).Key);
			}
			finally
			{
				outside.Delete(recursive: true);
			}
		}

		// The hash must come from the checked archive, so a package replaced on disk after extraction no longer matches it.
		[Fact]
		public async Task ArchiveHashesKeepTheArchiveBytesWhenAnExtractedPackageIsReplaced()
		{
			using MemoryStream archive = new MemoryStream(CreateZip(("Toolbox.json", "{}"), ("Packages/LaunchIt.msi", "package"), ("Packages/Nested/Helper.MSI", "helper"), ("readme.txt", "notes")));
			await ZipFile.ExtractToDirectoryAsync(archive, _directory.FullName, overwriteFiles: true);
			Write(Path.Combine("Packages", "LaunchIt.msi"), "replaced");
			archive.Position = 0;

			IReadOnlyDictionary<string, string> hashes = await MsiPackageHashes.ComputeFromArchiveAsync(archive, _directory, CancellationToken.None);

			Assert.Equal(2, hashes.Count);
			Assert.Equal(Sha256("package"), hashes[Path.Combine("Packages", "LaunchIt.msi")]);
			Assert.Equal(Sha256("helper"), hashes[Path.Combine("Packages", "Nested", "Helper.MSI")]);
			Assert.Equal(Sha256("replaced"), (await MsiPackageHashes.ComputeAsync(_directory, CancellationToken.None))[Path.Combine("Packages", "LaunchIt.msi")]);
		}

		// Extraction keeps only the last entry at a path, so neither entry's hash describes the extracted package.
		[Fact]
		public async Task ArchiveWithTheSameMsiPathTwiceIsRefused()
		{
			using MemoryStream archive = new MemoryStream(CreateZip(("LaunchIt.msi", "first"), ("LaunchIt.msi", "second")));

			await Assert.ThrowsAsync<InvalidDataException>(() => MsiPackageHashes.ComputeFromArchiveAsync(archive, _directory, CancellationToken.None));
		}

		// The catalog copies whatever map a source returns, so its lookups compare paths the platform's way whichever comparer the source chose.
		[Fact]
		public void CopiedHashesComparePathsLikeThePlatform()
		{
			Dictionary<string, string> source = new Dictionary<string, string>(StringComparer.Ordinal) { [Path.Combine("Packages", "LaunchIt.msi")] = "AA" };

			IReadOnlyDictionary<string, string> copy = MsiPackageHashes.Copy(source);

			Assert.Equal("AA", copy[Path.Combine("Packages", "LaunchIt.msi")]);
			Assert.Equal(OperatingSystem.IsWindows(), copy.ContainsKey(Path.Combine("packages", "launchit.msi")));
		}

		// On Windows two keys that differ only in case name one file, so two different hashes for it leave nothing to trust.
		[Fact]
		public void CopyRefusesDifferentHashesForTheSamePackageOnThePlatform()
		{
			Dictionary<string, string> source = new Dictionary<string, string>(StringComparer.Ordinal) { ["LaunchIt.msi"] = "AA", ["launchit.msi"] = "BB" };

			if (OperatingSystem.IsWindows())
			{
				Assert.Throws<InvalidDataException>(() => MsiPackageHashes.Copy(source));
			}
			else
			{
				Assert.Equal(2, MsiPackageHashes.Copy(source).Count);
			}
			Dictionary<string, string> sameHash = new Dictionary<string, string>(StringComparer.Ordinal) { ["LaunchIt.msi"] = "AA", ["launchit.msi"] = "aa" };
			Assert.Equal(OperatingSystem.IsWindows() ? 1 : 2, MsiPackageHashes.Copy(sameHash).Count);
		}

		static byte[] CreateZip(params (string Name, string Contents)[] entries)
		{
			using MemoryStream stream = new MemoryStream();
			using (ZipArchive archive = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: true))
			{
				foreach ((string name, string contents) in entries)
				{
					using StreamWriter writer = new StreamWriter(archive.CreateEntry(name).Open());
					writer.Write(contents);
				}
			}
			return stream.ToArray();
		}

		void Write(string relativePath, string contents)
		{
			string path = Path.Combine(_directory.FullName, relativePath);
			Directory.CreateDirectory(Path.GetDirectoryName(path)!);
			File.WriteAllText(path, contents);
		}

		static string Sha256(string contents)
			=> Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(contents)));
	}
}
