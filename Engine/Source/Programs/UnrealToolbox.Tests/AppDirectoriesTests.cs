// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="AppDirectories{T}"/>'s resolution of <see cref="AppStorageIdAttribute"/>: an ordinary
	/// id resolves to the per-component data and cache directories, while an id that is not a usable directory
	/// name — an invalid path character, or the reserved shared cache root name — fails fast at construction.
	/// </summary>
	public class AppDirectoriesTests
	{
		[AppStorageId("ValidComponent")]
		sealed class ValidComponent
		{
		}

		[AppStorageId("bad:name")]
		sealed class ColonIdComponent
		{
		}

		[AppStorageId(@"nested\path")]
		sealed class SeparatorIdComponent
		{
		}

		[AppStorageId("Cache")]
		sealed class CacheIdComponent
		{
		}

		[AppStorageId("cache")]
		sealed class LowerCacheIdComponent
		{
		}

		[AppStorageId("CACHE")]
		sealed class UpperCacheIdComponent
		{
		}

		[AppStorageId("Component ")]
		sealed class TrailingSpaceIdComponent
		{
		}

		[AppStorageId("Component.")]
		sealed class TrailingDotIdComponent
		{
		}

		[AppStorageId("Cache ")]
		sealed class TrailingSpaceCacheIdComponent
		{
		}

		[AppStorageId("CACHE.")]
		sealed class TrailingDotCacheIdComponent
		{
		}

		[AppStorageId("...")]
		sealed class DotOnlyIdComponent
		{
		}

		[AppStorageId("CON")]
		sealed class ConIdComponent
		{
		}

		[AppStorageId("prn.txt")]
		sealed class PrnExtensionIdComponent
		{
		}

		[AppStorageId("AUX")]
		sealed class AuxIdComponent
		{
		}

		[AppStorageId("NUL.log")]
		sealed class NulExtensionIdComponent
		{
		}

		[AppStorageId("COM1")]
		sealed class Com1IdComponent
		{
		}

		[AppStorageId("com9.data")]
		sealed class Com9ExtensionIdComponent
		{
		}

		[AppStorageId("LPT1")]
		sealed class Lpt1IdComponent
		{
		}

		[AppStorageId("lpt9.data")]
		sealed class Lpt9ExtensionIdComponent
		{
		}

		[AppStorageId("COM10")]
		sealed class Com10IdComponent
		{
		}

		[AppStorageId("LPT0")]
		sealed class Lpt0IdComponent
		{
		}

		sealed class UnannotatedComponent
		{
		}

		[AppStorageId("")]
		sealed class EmptyIdComponent
		{
		}

		[AppStorageId(".")]
		sealed class DotIdComponent
		{
		}

		[AppStorageId("..")]
		sealed class DotDotIdComponent
		{
		}

		[Fact]
		public void ValidId_resolvesTheDataAndCacheDirectories()
		{
			DirectoryInfo tempRoot = Directory.CreateTempSubdirectory("UnrealToolbox-AppDirectories-");
			try
			{
				DirectoryReference root = new DirectoryReference(tempRoot.FullName);
				IAppDirectories<ValidComponent> directories = new AppDirectories<ValidComponent>(root);

				DirectoryReference data = directories.GetDataDirectory();
				DirectoryReference cache = directories.GetCacheDirectory();

				Assert.Equal(DirectoryReference.Combine(root, "ValidComponent"), data);
				Assert.Equal(DirectoryReference.Combine(root, "Cache", "ValidComponent"), cache);
				Assert.True(Directory.Exists(data.FullName));
				Assert.True(Directory.Exists(cache.FullName));
			}
			finally
			{
				tempRoot.Delete(recursive: true);
			}
		}

		[Fact]
		public void InvalidPathCharacterInId_throws()
		{
			AppDirectoryException colon = Assert.Throws<AppDirectoryException>(() => new AppDirectories<ColonIdComponent>());

			Assert.Contains("bad:name", colon.Message, StringComparison.Ordinal);
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<SeparatorIdComponent>());
		}

		[Fact]
		public void ReservedCacheId_throwsRegardlessOfCasing()
		{
			AppDirectoryException exact = Assert.Throws<AppDirectoryException>(() => new AppDirectories<CacheIdComponent>());

			Assert.Contains("Cache", exact.Message, StringComparison.Ordinal);
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<LowerCacheIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<UpperCacheIdComponent>());
		}

		[Fact]
		public void WindowsNormalizedId_throwsBeforeItCanCollide()
		{
			// Windows drops trailing spaces and dots from ordinary paths. Reject every such id so two
			// components cannot alias each other, the shared Cache root, or the application data root.
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<TrailingSpaceIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<TrailingDotIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<TrailingSpaceCacheIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<TrailingDotCacheIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<DotOnlyIdComponent>());
		}

		[Fact]
		public void WindowsDeviceName_throwsWithOrWithoutExtension()
		{
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<ConIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<PrnExtensionIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<AuxIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<NulExtensionIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<Com1IdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<Com9ExtensionIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<Lpt1IdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<Lpt9ExtensionIdComponent>());

			_ = new AppDirectories<Com10IdComponent>();
			_ = new AppDirectories<Lpt0IdComponent>();
		}

		[Fact]
		public void MissingAttribute_throws()
		{
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<UnannotatedComponent>());
		}

		[Fact]
		public void BlankOrDotSegmentId_throws()
		{
			// "" and "." both resolve to the app's own data root (an empty/"." path segment is skipped),
			// silently colliding the reserved Cache root from the other side; ".." escapes the data root
			// entirely. All three are rejected outright rather than left to the invalid-character check,
			// which does not cover them.
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<EmptyIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<DotIdComponent>());
			Assert.Throws<AppDirectoryException>(() => new AppDirectories<DotDotIdComponent>());
		}
	}
}
