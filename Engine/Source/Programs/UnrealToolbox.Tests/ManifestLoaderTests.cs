// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ManifestLoaderTests
	{
		[Fact]
		public void Perforce_entry_without_a_path_is_skipped_before_duplicate_detection()
		{
			ManifestLoadResult result = new ManifestLoader(NullLogger<ManifestLoader>.Instance).Load("""
				{
				  "manifestVersion": "1.0",
				  "packages": [
				    { "id": "tool", "label": "Missing", "source": { "type": "perforce" } },
				    { "id": "blank", "label": "Blank", "source": { "type": "perforce", "path": "  " } },
				    { "id": "tool", "label": "Valid", "source": { "type": "perforce", "path": "//depot/tool.json" } }
				  ]
				}
				""");

			CatalogManifest manifest = Assert.IsType<CatalogManifest>(result.Manifest);
			PackageEntry package = Assert.Single(manifest.Packages);
			Assert.Equal("tool", package.Id);
			Assert.Equal("//depot/tool.json", Assert.IsType<PerforcePackageSource>(package.Source).Path);
			Assert.Equal(2, result.SkippedEntryCount);
		}

		[Fact]
		public void Non_array_packages_is_a_failed_manifest()
		{
			ManifestLoadResult result = new ManifestLoader(NullLogger<ManifestLoader>.Instance)
				.Load("""{"manifestVersion":"1.0","packages":{}}""");

			// Structural failure must retain the P4 source's last-good catalog, not replace it with a successful empty one.
			Assert.False(result.Loaded);
			Assert.Null(result.Manifest);
		}
	}
}
