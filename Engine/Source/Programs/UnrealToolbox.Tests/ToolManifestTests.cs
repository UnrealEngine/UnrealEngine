// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolManifestTests : IDisposable
	{
		readonly DirectoryReference _tempDir;

		public ToolManifestTests()
		{
			_tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ToolManifestTests-{Guid.NewGuid():N}"));
			DirectoryReference.CreateDirectory(_tempDir);
		}

		public void Dispose()
		{
			if (DirectoryReference.Exists(_tempDir))
			{
				foreach (string fileName in Directory.EnumerateFiles(_tempDir.FullName, "*", SearchOption.AllDirectories))
				{
					FileAttributes attributes = File.GetAttributes(fileName);
					if (attributes.HasFlag(FileAttributes.ReadOnly))
					{
						File.SetAttributes(fileName, attributes & ~FileAttributes.ReadOnly);
					}
				}
				DirectoryReference.Delete(_tempDir, true);
			}
		}

		[Fact]
		public void DisposeRemovesReadOnlyFiles()
		{
			FileReference file = FileReference.Combine(_tempDir, "readonly.txt");
			FileReference.WriteAllText(file, "read-only");
			SetReadOnly(file, true);

			Dispose();

			Assert.False(DirectoryReference.Exists(_tempDir));
		}

		[Fact]
		public void VsixImporterCopiesPackageAndIconIntoToolManifest()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "sample-provider-0.1.0.vsix");
			CreateVsix(vsixFile);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			VsixExtensionMetadata metadata = VsixManifestImporter.Import(vsixFile, packageDir);

			Assert.Equal("example.sample-provider", metadata.ExtensionId);
			Assert.True(FileReference.Exists(FileReference.Combine(packageDir, "sample-provider-0.1.0.vsix")));
			Assert.True(FileReference.Exists(FileReference.Combine(packageDir, "images", "icon.png")));

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("vscode", extension.Host);
			Assert.Equal("vsix", extension.Kind);
			Assert.Equal("example.sample-provider", extension.Id);
			Assert.Equal("Sample Provider", extension.DisplayName);
			Assert.Equal("images/icon.png", extension.Icon);
			Assert.Equal("install", extension.Management);
			Assert.Equal("recommended", extension.Policy);
			Assert.Equal("0.1.0", extension.Version);
			Assert.Equal("sample-provider-0.1.0.vsix", extension.SourcePath);

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir);
			Assert.True(result.IsValid, String.Join(Environment.NewLine, result.Issues.Select(x => x.Message)));
		}

		[Fact]
		public void VsixImporterKeepsExtensionsWithDifferentKinds()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "sample-provider-0.1.0.vsix");
			CreateVsix(vsixFile);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "vscode",
						Kind = "editorExtension",
						Id = "example.sample-provider",
						DisplayName = "Existing editor extension",
						Policy = "optional",
						Management = "informational",
					},
				},
			});

			VsixManifestImporter.Import(vsixFile, packageDir);

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			Assert.Equal(2, config.ToolExtensions!.Count);
			ToolExtensionConfig editorExtension = Assert.Single(config.ToolExtensions, x => x.Kind == "editorExtension");
			ToolExtensionConfig vsixExtension = Assert.Single(config.ToolExtensions, x => x.Kind == "vsix");
			Assert.Equal("Existing editor extension", editorExtension.DisplayName);
			Assert.Equal("sample-provider-0.1.0.vsix", vsixExtension.SourcePath);
		}

		[Fact]
		public void VsixImporterNormalizesDotIconPath()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "dot-icon.vsix");
			CreateVsix(vsixFile, iconPath: "./images/icon.png", iconEntryPath: "images/icon.png");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			VsixManifestImporter.Import(vsixFile, packageDir);

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("images/icon.png", extension.Icon);
			Assert.True(FileReference.Exists(FileReference.Combine(packageDir, "images", "icon.png")));
		}

		[Fact]
		public void VsixImporterRejectsOversizedIcon()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "oversized-icon.vsix");
			CreateVsix(vsixFile, iconDataLength: 8 * 1024 * 1024 + 1);

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, DirectoryReference.Combine(_tempDir, "Package")));

			Assert.Contains("too large", ex.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void VsixImporterRejectsOversizedPackageMetadata()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "oversized-package-metadata.vsix");
			string packageJson = $"{{\"publisher\":\"example\",\"name\":\"sample-provider\",\"version\":\"0.1.0\",\"description\":\"{new String('a', 1024 * 1024 + 1)}\"}}";
			CreateVsix(vsixFile, packageJson: packageJson);

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.ReadMetadata(vsixFile));

			Assert.Contains("metadata is too large", ex.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void VsixImporterReadsBomEncodedPackageMetadata()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "bom-package-metadata.vsix");
			CreateVsix(vsixFile, packageJsonWithBom: true);

			VsixExtensionMetadata metadata = VsixManifestImporter.ReadMetadata(vsixFile);

			Assert.Equal("example.sample-provider", metadata.ExtensionId);
		}

		[Fact]
		public void VsixImporterRejectsMalformedPackageMetadata()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "malformed-package-metadata.vsix");
			CreateVsix(vsixFile, packageJson: "{");

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.ReadMetadata(vsixFile));

			Assert.Contains("valid JSON", ex.Message, StringComparison.Ordinal);
		}

		[Fact]
		public void VsixImporterRejectsOversizedPackageLocalization()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "oversized-package-localization.vsix");
			string localizationJson = $"{{\"sample.displayName\":\"{new String('a', 1024 * 1024 + 1)}\"}}";
			CreateVsix(vsixFile, displayName: "%sample.displayName%", localizationJson: localizationJson);

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.ReadMetadata(vsixFile));

			Assert.Contains("metadata is too large", ex.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Theory]
		[InlineData("Toolbox.json")]
		[InlineData("collision.vsix")]
		public void VsixImporterRejectsIconsThatOverwritePackageFiles(string iconPath)
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "collision.vsix");
			CreateVsix(vsixFile, iconPath: iconPath);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			ToolManifestJson.Save(manifestFile, new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "existing-extension",
						Policy = "optional",
						Management = "informational",
					},
				},
			});
			byte[] originalManifest = File.ReadAllBytes(manifestFile.FullName);

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, packageDir));

			Assert.Contains("conflicts", ex.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Equal(originalManifest, File.ReadAllBytes(manifestFile.FullName));
			FileReference copiedVsix = FileReference.Combine(packageDir, vsixFile.GetFileName());
			if (FileReference.Exists(copiedVsix))
			{
				Assert.Equal(File.ReadAllBytes(vsixFile.FullName), File.ReadAllBytes(copiedVsix.FullName));
			}
		}

		[Fact]
		public void VsixImporterRejectsIconsThatOverwriteExistingPackageFiles()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "existing-file-collision.vsix");
			CreateVsix(vsixFile, iconPath: "assets/existing.txt");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference assetsDir = DirectoryReference.Combine(packageDir, "assets");
			DirectoryReference.CreateDirectory(assetsDir);
			FileReference existingFile = FileReference.Combine(assetsDir, "existing.txt");
			byte[] originalContents = new byte[] { 1, 2, 3, 4 };
			FileReference.WriteAllBytes(existingFile, originalContents);

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, packageDir));

			Assert.Contains("conflicts", ex.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Equal(originalContents, File.ReadAllBytes(existingFile.FullName));
		}

		[Fact]
		public void VsixImporterDoesNotReplaceCopiedVsixWhenIconExtractionFails()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "staged-import.vsix");
			CreateVsix(vsixFile, iconPath: "images/missing.png", iconEntryPath: "images/other.png");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference.CreateDirectory(packageDir);
			FileReference copiedVsix = FileReference.Combine(packageDir, vsixFile.GetFileName());
			byte[] originalContents = new byte[] { 1, 2, 3, 4 };
			FileReference.WriteAllBytes(copiedVsix, originalContents);
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "vscode",
						Kind = "vsix",
						Id = "example.sample-provider",
						SourcePath = copiedVsix.GetFileName(),
						Policy = "recommended",
						Management = "install",
					},
				},
			});

			Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, packageDir));

			Assert.Equal(originalContents, File.ReadAllBytes(copiedVsix.FullName));
		}

		[Fact]
		public void VsixImporterRetainsImportErrorWhenCleaningReadOnlyStagingFiles()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "readonly-staged-import.vsix");
			CreateVsix(vsixFile, iconPath: "images/missing.png", iconEntryPath: "images/other.png");

			try
			{
				SetReadOnly(vsixFile, true);

				InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, DirectoryReference.Combine(_tempDir, "Package")));

				Assert.Contains("VSIX icon entry was not found", ex.Message, StringComparison.Ordinal);
			}
			finally
			{
				SetReadOnly(vsixFile, false);
			}
		}

		[Fact]
		public void VsixImporterRollsBackAssetsWhenManifestCannotBeSaved()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "manifest-rollback.vsix");
			CreateVsix(vsixFile);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(packageDir, "Toolbox.json"));

			Exception? exception = Record.Exception(() => VsixManifestImporter.Import(vsixFile, packageDir));
			Assert.NotNull(exception);
			Assert.True(exception is IOException or UnauthorizedAccessException);

			Assert.False(FileReference.Exists(FileReference.Combine(packageDir, vsixFile.GetFileName())));
			Assert.False(FileReference.Exists(FileReference.Combine(packageDir, "images", "icon.png")));
		}

		[Fact]
		public void VsixImporterRemovesReplacedArtifactsWhenNewVsixHasNoIcon()
		{
			FileReference originalVsix = FileReference.Combine(_tempDir, "original-provider.vsix");
			CreateVsix(originalVsix, iconPath: "images/original.png");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			VsixManifestImporter.Import(originalVsix, packageDir);

			FileReference replacementVsix = FileReference.Combine(_tempDir, "replacement-provider.vsix");
			CreateVsix(replacementVsix, packageJson: """
				{
				  "publisher": "example",
				  "name": "sample-provider",
				  "version": "0.2.0"
				}
				""");
			VsixManifestImporter.Import(replacementVsix, packageDir);

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("replacement-provider.vsix", extension.SourcePath);
			Assert.Null(extension.Icon);
			Assert.False(FileReference.Exists(FileReference.Combine(packageDir, "original-provider.vsix")));
			Assert.False(FileReference.Exists(FileReference.Combine(packageDir, "images", "original.png")));
		}

		[Fact]
		public void VsixImporterCanReplaceExtensionWithBackupNamedIcon()
		{
			DirectoryReference originalDir = DirectoryReference.Combine(_tempDir, "Original");
			DirectoryReference replacementDir = DirectoryReference.Combine(_tempDir, "Replacement");
			DirectoryReference.CreateDirectory(originalDir);
			DirectoryReference.CreateDirectory(replacementDir);
			FileReference originalVsix = FileReference.Combine(originalDir, "sample-provider.vsix");
			CreateVsix(originalVsix, iconPath: "backup-0");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			VsixManifestImporter.Import(originalVsix, packageDir);

			FileReference replacementVsix = FileReference.Combine(replacementDir, "sample-provider.vsix");
			CreateVsix(replacementVsix, iconPath: "backup-0", packageJson: """
				{
				  "publisher": "example",
				  "name": "sample-provider",
				  "version": "0.2.0",
				  "icon": "backup-0"
				}
				""");

			VsixManifestImporter.Import(replacementVsix, packageDir);

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("0.2.0", extension.Version);
		}

		[Fact]
		public void VsixImporterReplacesIconFileWithNestedIconPath()
		{
			FileReference originalVsix = FileReference.Combine(_tempDir, "original-provider.vsix");
			CreateVsix(originalVsix, iconPath: "assets");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			VsixManifestImporter.Import(originalVsix, packageDir);

			FileReference replacementVsix = FileReference.Combine(_tempDir, "replacement-provider.vsix");
			CreateVsix(replacementVsix, iconPath: "assets/icon.png");
			VsixManifestImporter.Import(replacementVsix, packageDir);

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("assets/icon.png", extension.Icon);
			Assert.True(FileReference.Exists(FileReference.Combine(packageDir, "assets", "icon.png")));
		}

		[Fact]
		public void VsixImporterPreservesToolIconWhenReplacingExtensionWithoutIcon()
		{
			FileReference originalVsix = FileReference.Combine(_tempDir, "original-provider.vsix");
			CreateVsix(originalVsix, iconPath: "images/original.png");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			VsixManifestImporter.Import(originalVsix, packageDir);

			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			ToolConfig config = ToolManifestJson.Load(manifestFile);
			config.Icon = "images/original.png";
			ToolManifestJson.Save(manifestFile, config);

			FileReference replacementVsix = FileReference.Combine(_tempDir, "replacement-provider.vsix");
			CreateVsix(replacementVsix, packageJson: """
				{
				  "publisher": "example",
				  "name": "sample-provider",
				  "version": "0.2.0"
				}
				""");
			VsixManifestImporter.Import(replacementVsix, packageDir);

			config = ToolManifestJson.Load(manifestFile);
			Assert.Equal("images/original.png", config.Icon);
			Assert.True(FileReference.Exists(FileReference.Combine(packageDir, "images", "original.png")));
		}

		[Fact]
		public void VsixImporterRejectsReplacementIconOwnedByTool()
		{
			FileReference originalVsix = FileReference.Combine(_tempDir, "original-provider.vsix");
			CreateVsix(originalVsix, iconPath: "images/original.png");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			VsixManifestImporter.Import(originalVsix, packageDir);

			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			ToolConfig config = ToolManifestJson.Load(manifestFile);
			config.Icon = "images/original.png";
			ToolManifestJson.Save(manifestFile, config);

			FileReference replacementVsix = FileReference.Combine(_tempDir, "replacement-provider.vsix");
			CreateVsix(replacementVsix, iconPath: "images/original.png");

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(replacementVsix, packageDir));

			Assert.Contains("conflicts", ex.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void VsixImporterRejectsCopiedVsixOwnedByAnotherExtension()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "shared-name.vsix");
			CreateVsix(vsixFile);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference.CreateDirectory(packageDir);
			FileReference copiedVsix = FileReference.Combine(packageDir, vsixFile.GetFileName());
			byte[] originalContents = new byte[] { 1, 2, 3, 4 };
			FileReference.WriteAllBytes(copiedVsix, originalContents);
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "vscode",
						Kind = "vsix",
						Id = "example.other-extension",
						SourcePath = copiedVsix.GetFileName(),
						Policy = "recommended",
						Management = "install",
					},
				},
			});

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, packageDir));

			Assert.Contains("conflicts", ex.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Equal(originalContents, File.ReadAllBytes(copiedVsix.FullName));
		}

		[Fact]
		public void VsixImporterRejectsIconReferencedAsAnotherExtensionSource()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "shared-artifact.vsix");
			CreateVsix(vsixFile, iconPath: "assets/shared.png");
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference assetsDir = DirectoryReference.Combine(packageDir, "assets");
			DirectoryReference.CreateDirectory(assetsDir);
			FileReference copiedVsix = FileReference.Combine(packageDir, vsixFile.GetFileName());
			FileReference sharedArtifact = FileReference.Combine(assetsDir, "shared.png");
			byte[] originalContents = new byte[] { 1, 2, 3, 4 };
			FileReference.WriteAllBytes(copiedVsix, originalContents);
			FileReference.WriteAllBytes(sharedArtifact, originalContents);
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "vscode",
						Kind = "vsix",
						Id = "example.sample-provider",
						SourcePath = copiedVsix.GetFileName(),
						Icon = "assets/shared.png",
						Policy = "recommended",
						Management = "install",
					},
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "other-extension",
						SourcePath = "assets/shared.png",
						Policy = "optional",
						Management = "informational",
					},
				},
			});

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, packageDir));

			Assert.Contains("conflicts", ex.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Equal(originalContents, File.ReadAllBytes(sharedArtifact.FullName));
		}

		[Fact]
		public void VsixImporterRejectsInvalidExistingManifestBeforeSaving()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "invalid-manifest.vsix");
			CreateVsix(vsixFile);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			ToolManifestJson.Save(manifestFile, new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig> { null! },
			});
			byte[] originalContents = File.ReadAllBytes(manifestFile.FullName);

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, packageDir));

			Assert.Contains("toolExtensions[0]", ex.Message, StringComparison.Ordinal);
			Assert.Equal(originalContents, File.ReadAllBytes(manifestFile.FullName));
		}

		[Fact]
		public void VsixImporterResolvesPackageLocalization()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "localized-provider-0.1.0.vsix");
			CreateVsix(
				vsixFile,
				displayName: "%sample.displayName%",
				description: "%sample.description%",
				localizedStrings: new Dictionary<string, string>
				{
					["sample.displayName"] = "Localized Sample Provider",
					["sample.description"] = "Localized sample provider for VS Code."
				});
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			VsixManifestImporter.Import(vsixFile, packageDir);

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("Localized Sample Provider", extension.DisplayName);
			Assert.Equal("Localized sample provider for VS Code.", extension.Description);
		}

		[Fact]
		public void VsixImporterRejectsNonObjectPackageLocalization()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "bad-localization-provider-0.1.0.vsix");
			CreateVsix(vsixFile, displayName: "%sample.displayName%", localizationJson: "[]");

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.ReadMetadata(vsixFile));

			Assert.Equal("VSIX localization file extension/package.nls.json must contain a JSON object.", ex.Message);
		}

		[Fact]
		public void VsixImporterRejectsNonObjectPackageJson()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "bad-package-json.vsix");
			CreateVsix(vsixFile, packageJson: "[]");

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.ReadMetadata(vsixFile));

			Assert.Equal("VSIX package.json must contain a JSON object.", ex.Message);
		}

		[Fact]
		public void VsixImporterCanImportPackageAlreadyInOutputDirectory()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference.CreateDirectory(packageDir);
			FileReference vsixFile = FileReference.Combine(packageDir, "sample-provider-0.1.0.vsix");
			CreateVsix(vsixFile);

			VsixManifestImporter.Import(vsixFile, packageDir);

			Assert.True(FileReference.Exists(vsixFile));
			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("sample-provider-0.1.0.vsix", extension.SourcePath);
			Assert.Equal("example.sample-provider", extension.Id);
		}

		[Fact]
		public void VsixImporterCanReimportReadOnlyPackage()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "readonly-package.vsix");
			CreateVsix(vsixFile);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			FileReference copiedVsix = FileReference.Combine(packageDir, "readonly-package.vsix");

			try
			{
				SetReadOnly(vsixFile, true);

				VsixManifestImporter.Import(vsixFile, packageDir);
				SetReadOnly(copiedVsix, true);

				VsixManifestImporter.Import(vsixFile, packageDir);

				Assert.False(File.GetAttributes(copiedVsix.FullName).HasFlag(FileAttributes.ReadOnly));
			}
			finally
			{
				SetReadOnly(vsixFile, false);
				if (FileReference.Exists(copiedVsix))
				{
					SetReadOnly(copiedVsix, false);
				}
			}
		}

		[Fact]
		public void SchemaWritesDefinitionsAtDocumentRoot()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement root = document.RootElement;

			Assert.True(root.TryGetProperty("$defs", out JsonElement definitions));
			Assert.True(definitions.TryGetProperty("toolExtension", out _));
			Assert.True(definitions.TryGetProperty("toolMenuItem", out _));
			Assert.False(root.GetProperty("additionalProperties").GetBoolean());
			Assert.False(definitions.GetProperty("toolCommand").GetProperty("additionalProperties").GetBoolean());
			Assert.False(definitions.GetProperty("toolExtension").GetProperty("additionalProperties").GetBoolean());
			Assert.False(definitions.GetProperty("toolMenuItem").GetProperty("additionalProperties").GetBoolean());
			Assert.True(root.GetProperty("properties").TryGetProperty("popupMenu", out _));
			Assert.True(root.GetProperty("properties").TryGetProperty("toolExtensions", out _));
			JsonElement extensionProperties = definitions.GetProperty("toolExtension").GetProperty("properties");
			Assert.False(extensionProperties.GetProperty("host").TryGetProperty("enum", out _));
			Assert.False(extensionProperties.GetProperty("kind").TryGetProperty("enum", out _));
			Assert.True(extensionProperties.TryGetProperty("parameters", out JsonElement parameters));
			Assert.True(parameters.TryGetProperty("propertyNames", out _));
			Assert.False(root.GetProperty("properties").TryGetProperty("$defs", out _));
		}

		[Fact]
		public void ToolManifestAuthoringAddsClaudePluginWithToolboxDefaults()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, "sample-plugin", "Sample Plugin", "Sample plugin description.", null, "recommended", null);

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("claudeCode", extension.Host);
			Assert.Equal("claudePlugin", extension.Kind);
			Assert.Equal("sample-plugin", extension.Id);
			Assert.Equal("Sample Plugin", extension.DisplayName);
			Assert.Equal("Sample plugin description.", extension.Description);
			Assert.Equal("recommended", extension.Policy);
			Assert.Equal("install", extension.Management);
			Assert.Null(extension.Parameters);

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir);
			Assert.True(result.IsValid, String.Join(Environment.NewLine, result.Issues.Select(x => x.Message)));
		}

		[Fact]
		public void ToolManifestAuthoringAddsClaudePluginMarketplaceParameters()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, "sample-plugin", null, null, null, "recommended", "sample-marketplace", "https://example.invalid/plugins.git", "user");

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.NotNull(extension.Parameters);
			Assert.Equal("sample-marketplace", extension.Parameters!["marketplaceName"]);
			Assert.Equal("https://example.invalid/plugins.git", extension.Parameters["marketplaceUrl"]);
			Assert.Equal("user", extension.Parameters["scope"]);

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir);
			Assert.True(result.IsValid, String.Join(Environment.NewLine, result.Issues.Select(x => x.Message)));
		}

		[Fact]
		public void ToolManifestAuthoringMergesClaudePluginParameters()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, "sample-plugin", null, null, null, "recommended", "sample-marketplace", "https://example.invalid/first.git", "user");

			ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, "sample-plugin", null, null, null, "recommended", null, "https://example.invalid/second.git");

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.NotNull(extension.Parameters);
			Assert.Equal("sample-marketplace", extension.Parameters!["marketplaceName"]);
			Assert.Equal("https://example.invalid/second.git", extension.Parameters["marketplaceUrl"]);
			Assert.Equal("user", extension.Parameters["scope"]);
		}

		[Fact]
		public void ToolManifestAuthoringReportsCaseCollidingParameters()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "sample-extension",
						Policy = "optional",
						Management = "informational",
						Parameters = new Dictionary<string, string>(StringComparer.Ordinal)
						{
							["scope"] = "user",
							["Scope"] = "workspace",
						},
					},
				},
			});

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
			{
				Host = "customHost",
				Kind = "customKind",
				Id = "sample-extension",
				Parameters = new Dictionary<string, string>
				{
					["channel"] = "stable",
				},
			}));

			Assert.Contains("Parameter keys must be unique without regard to case.", ex.Message, StringComparison.Ordinal);
		}

		[Fact]
		public void ToolManifestAuthoringRejectsCaseCollidingSourceParameters()
		{
			ToolExtensionConfig extension = new ToolExtensionConfig
			{
				Host = "customHost",
				Kind = "customKind",
				Id = "sample-extension",
				Parameters = new Dictionary<string, string>(StringComparer.Ordinal)
				{
					["scope"] = "user",
					["Scope"] = "workspace",
				},
			};

			ArgumentException ex = Assert.Throws<ArgumentException>(() => ToolManifestAuthoring.AddOrUpdateExtension(_tempDir, extension));

			Assert.Equal("extension", ex.ParamName);
			Assert.Contains("Parameter keys must be unique without regard to case.", ex.Message, StringComparison.Ordinal);
			Assert.False(FileReference.Exists(ToolManifestJson.GetManifestFile(_tempDir)));
		}

		[Fact]
		public void ToolManifestAuthoringRejectsNullExtension()
		{
			ArgumentNullException ex = Assert.Throws<ArgumentNullException>(() => ToolManifestAuthoring.AddOrUpdateExtension(_tempDir, null!));

			Assert.Equal("extension", ex.ParamName);
		}

		[Fact]
		public void ToolManifestAuthoringUpdatesExtensionWithWhitespaceIdentity()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = " customHost ",
						Kind = " customKind ",
						Id = " sample-extension ",
						Policy = "optional",
						Management = "informational",
					},
				},
			});

			ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
			{
				Host = "customHost",
				Kind = "customKind",
				Id = "sample-extension",
				DisplayName = "Updated extension",
			});

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("customHost", extension.Host);
			Assert.Equal("customKind", extension.Kind);
			Assert.Equal("sample-extension", extension.Id);
			Assert.Equal("Updated extension", extension.DisplayName);
		}

		[Fact]
		public void ToolManifestAuthoringUpdatesReadOnlyManifest()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
			{
				Host = "customHost",
				Kind = "customKind",
				Id = "sample-extension",
				DisplayName = "Original name",
			});

			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			try
			{
				SetReadOnly(manifestFile, true);
				ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
				{
					Host = "customHost",
					Kind = "customKind",
					Id = "sample-extension",
					DisplayName = "Updated name",
				});

				ToolConfig config = ToolManifestJson.Load(manifestFile);
				ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
				Assert.Equal("Updated name", extension.DisplayName);
				Assert.False(File.GetAttributes(manifestFile.FullName).HasFlag(FileAttributes.ReadOnly));
			}
			finally
			{
				if (FileReference.Exists(manifestFile))
				{
					SetReadOnly(manifestFile, false);
				}
			}
		}

		[Fact]
		public void ToolManifestAuthoringPreservesOmittedOptionalExtensionValues()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference imageDir = DirectoryReference.Combine(packageDir, "images");
			DirectoryReference.CreateDirectory(imageDir);
			FileReference.WriteAllBytes(FileReference.Combine(imageDir, "icon.png"), new byte[] { 1, 2, 3, 4 });
			FileReference.WriteAllBytes(FileReference.Combine(packageDir, "sample-provider.vsix"), new byte[] { 1, 2, 3, 4 });
			ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
			{
				Host = "vscode",
				Kind = "vsix",
				Id = "example.sample-provider",
				DisplayName = "Original name",
				Icon = "images/icon.png",
				Version = "1.0.0",
				Profile = "default",
				Parameters = new Dictionary<string, string> { ["channel"] = "stable" },
				SourcePath = "sample-provider.vsix",
				SetupUrl = "https://example.invalid/setup",
				SupportUrl = "https://example.invalid/support",
				Policy = "required",
				Management = "install",
			});

			ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
			{
				Host = "vscode",
				Kind = "vsix",
				Id = "example.sample-provider",
				DisplayName = "Updated name",
				Policy = null!,
				Management = null!,
			});

			ToolConfig config = ToolManifestJson.Load(ToolManifestJson.GetManifestFile(packageDir));
			ToolExtensionConfig extension = Assert.Single(config.ToolExtensions!);
			Assert.Equal("Updated name", extension.DisplayName);
			Assert.Equal("images/icon.png", extension.Icon);
			Assert.Equal("1.0.0", extension.Version);
			Assert.Equal("default", extension.Profile);
			Assert.Equal("stable", extension.Parameters!["channel"]);
			Assert.Equal("sample-provider.vsix", extension.SourcePath);
			Assert.Equal("https://example.invalid/setup", extension.SetupUrl);
			Assert.Equal("https://example.invalid/support", extension.SupportUrl);
			Assert.Equal("required", extension.Policy);
			Assert.Equal("install", extension.Management);
		}

		[Fact]
		public void ToolManifestAuthoringRejectsInvalidExtensionBeforeSaving()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
			{
				Host = "vscode",
				Kind = "vsix",
				Id = "example.sample-provider",
				Management = "install",
				SourcePath = "missing.vsix",
			}));

			Assert.Contains("sourcePath", ex.Message, StringComparison.Ordinal);
			Assert.False(FileReference.Exists(ToolManifestJson.GetManifestFile(packageDir)));
		}

		[Fact]
		public void ToolManifestAuthoringReportsNullExtensionEntryWhenAddingExtension()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig> { null! },
			});

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => ToolManifestAuthoring.AddOrUpdateExtension(packageDir, new ToolExtensionConfig
			{
				Host = "customHost",
				Kind = "customKind",
				Id = "new-extension",
			}));

			Assert.Contains("toolExtensions[0]", ex.Message, StringComparison.Ordinal);
		}

		[Fact]
		public void ToolManifestAuthoringRejectsUnsupportedClaudePluginPolicy()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			ArgumentException ex = Assert.Throws<ArgumentException>(() => ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, "sample-plugin", null, null, null, "unsupported", null));

			Assert.Equal("policy", ex.ParamName);
			Assert.False(FileReference.Exists(ToolManifestJson.GetManifestFile(packageDir)));
		}

		[Fact]
		public void ToolManifestAuthoringRejectsNullClaudePluginId()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			ArgumentException ex = Assert.Throws<ArgumentException>(() => ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, null!, null, null, null, "recommended", null));

			Assert.Equal("pluginId", ex.ParamName);
			Assert.False(FileReference.Exists(ToolManifestJson.GetManifestFile(packageDir)));
		}

		[Fact]
		public void ToolManifestAuthoringRejectsUnsupportedClaudePluginScope()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			ArgumentException ex = Assert.Throws<ArgumentException>(() => ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, "sample-plugin", null, null, null, "recommended", null, scope: "project"));

			Assert.Equal("scope", ex.ParamName);
			Assert.False(FileReference.Exists(ToolManifestJson.GetManifestFile(packageDir)));
		}

		[Fact]
		public void ValidatorReportsNullExtensionFieldsWithoutThrowing()
		{
			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(
				"""
				{
				  "toolExtensions": [
				    {
				      "host": null,
				      "kind": null,
				      "id": null,
				      "policy": null,
				      "management": null
				    }
				  ]
				}
				""",
				ToolManifestJson.DeserializerOptions)!;

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].host" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].kind" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].id" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorReportsNullExtensionEntryWithoutThrowing()
		{
			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(
				"""
				{
				  "toolExtensions": [null]
				}
				""",
				ToolManifestJson.DeserializerOptions)!;

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0]" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorRejectsInvalidRequiredProjectPath()
		{
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					RequiredProjectPaths = new List<string> { "../outside" },
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "runCommand.requiredProjectPaths[0]" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorRejectsWhitespaceAroundHostSpecificDeclaration()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = " vscode ",
						Kind = " vsix ",
						Id = "example.sample-provider",
						Management = " install ",
						SourcePath = "missing.vsix",
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].host" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].kind" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].management" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].sourcePath" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ToolManifestJsonRejectsUnknownProperties()
		{
			FileReference manifestFile = FileReference.Combine(_tempDir, "Toolbox.json");
			FileReference.WriteAllText(manifestFile,
				"""
				{
				  "toolExtensions": [
				    {
				      "host": "claudeCode",
				      "kind": "claudePlugin",
				      "id": "sample-plugin",
				      "managment": "install"
				    }
				  ]
				}
				""");

			JsonException ex = Assert.Throws<JsonException>(() => ToolManifestJson.Load(manifestFile));

			Assert.Contains("managment", ex.Message, StringComparison.Ordinal);
		}

		[Fact]
		public void ToolManifestJsonPrefersExistingManifestOverIncomingManifest()
		{
			FileReference manifestFile = FileReference.Combine(_tempDir, "Toolbox.json");
			FileReference incomingFile = FileReference.Combine(_tempDir, "Toolbox.json.incoming");
			FileReference.WriteAllBytes(manifestFile, JsonSerializer.SerializeToUtf8Bytes(new ToolConfig
			{
				Icon = "images/current.png",
			}, ToolManifestJson.SerializerOptions));
			FileReference.WriteAllBytes(incomingFile, JsonSerializer.SerializeToUtf8Bytes(new ToolConfig
			{
				Icon = "images/pending.png",
			}, ToolManifestJson.SerializerOptions));

			ToolConfig actual = ToolManifestJson.Load(manifestFile);

			Assert.Equal("images/current.png", actual.Icon);
			Assert.True(FileReference.Exists(incomingFile));
		}

		[Fact]
		public void ToolManifestJsonRecoversIncomingManifest()
		{
			FileReference manifestFile = FileReference.Combine(_tempDir, "Toolbox.json");
			FileReference incomingFile = FileReference.Combine(_tempDir, "Toolbox.json.incoming");
			ToolConfig expected = new ToolConfig
			{
				Icon = "images/icon.png",
			};
			FileReference.WriteAllBytes(incomingFile, JsonSerializer.SerializeToUtf8Bytes(expected, ToolManifestJson.SerializerOptions));

			ToolConfig actual = ToolManifestJson.Load(manifestFile);

			Assert.Equal("images/icon.png", actual.Icon);
			Assert.True(FileReference.Exists(manifestFile));
			Assert.False(FileReference.Exists(incomingFile));
		}

		[Fact]
		public void ToolManifestJsonDoesNotPromoteMalformedIncomingManifest()
		{
			FileReference manifestFile = FileReference.Combine(_tempDir, "Toolbox.json");
			FileReference incomingFile = FileReference.Combine(_tempDir, "Toolbox.json.incoming");
			byte[] incomingData = Encoding.UTF8.GetBytes("{");
			FileReference.WriteAllBytes(incomingFile, incomingData);

			IOException ex = Assert.Throws<IOException>(() => ToolManifestJson.Load(manifestFile));

			Assert.Contains("Unable to recover pending tool manifest transaction", ex.Message, StringComparison.Ordinal);
			Assert.False(FileReference.Exists(manifestFile));
			Assert.Equal(incomingData, File.ReadAllBytes(incomingFile.FullName));
		}

		[Fact]
		public void ToolManifestJsonDoesNotTreatUnrecoverableIncomingManifestAsMissing()
		{
			FileReference manifestFile = FileReference.Combine(_tempDir, "Toolbox.json");
			DirectoryReference manifestDir = DirectoryReference.Combine(_tempDir, "Toolbox.json");
			FileReference incomingFile = FileReference.Combine(_tempDir, "Toolbox.json.incoming");
			byte[] incomingData = JsonSerializer.SerializeToUtf8Bytes(new ToolConfig
			{
				Icon = "images/icon.png",
			}, ToolManifestJson.SerializerOptions);
			FileReference.WriteAllBytes(incomingFile, incomingData);
			DirectoryReference.CreateDirectory(manifestDir);

			IOException ex = Assert.Throws<IOException>(() => ToolManifestJson.LoadOrCreate(_tempDir));

			Assert.Contains("Unable to recover pending tool manifest transaction", ex.Message, StringComparison.Ordinal);

			Assert.False(FileReference.Exists(manifestFile));
			Assert.Equal(incomingData, File.ReadAllBytes(incomingFile.FullName));
		}

		[Fact]
		public void ToolManifestJsonRestoresReadOnlyManifestWhenSaveFails()
		{
			FileReference manifestFile = FileReference.Combine(_tempDir, "Toolbox.json");
			DirectoryReference incomingDir = DirectoryReference.Combine(_tempDir, "Toolbox.json.incoming");
			ToolManifestJson.Save(manifestFile, new ToolConfig());

			try
			{
				SetReadOnly(manifestFile, true);
				DirectoryReference.CreateDirectory(incomingDir);

				Exception? exception = Record.Exception(() => ToolManifestJson.Save(manifestFile, new ToolConfig
				{
					Icon = "images/icon.png",
				}));

				Assert.NotNull(exception);
				Assert.True(exception is IOException or UnauthorizedAccessException);
				Assert.True(File.GetAttributes(manifestFile.FullName).HasFlag(FileAttributes.ReadOnly));
			}
			finally
			{
				if (FileReference.Exists(manifestFile))
				{
					SetReadOnly(manifestFile, false);
				}
				if (DirectoryReference.Exists(incomingDir))
				{
					DirectoryReference.Delete(incomingDir, true);
				}
			}
		}

		[Fact]
		public void ToolManifestAuthoringInitializesAnIncomingManifest()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");
			DirectoryReference.CreateDirectory(packageDir);
			FileReference incomingFile = FileReference.Combine(packageDir, "Toolbox.json.incoming");
			ToolConfig expected = new ToolConfig
			{
				Icon = "images/icon.png",
			};
			FileReference.WriteAllBytes(incomingFile, JsonSerializer.SerializeToUtf8Bytes(expected, ToolManifestJson.SerializerOptions));

			FileReference manifestFile = ToolManifestAuthoring.InitPackage(packageDir);

			ToolConfig actual = ToolManifestJson.Load(manifestFile);
			Assert.Equal("images/icon.png", actual.Icon);
		}

		[Fact]
		public void ToolManifestAuthoringRejectsClaudePluginMarketplaceInId()
		{
			DirectoryReference packageDir = DirectoryReference.Combine(_tempDir, "Package");

			ArgumentException ex = Assert.Throws<ArgumentException>(() => ToolManifestAuthoring.AddOrUpdateClaudePlugin(packageDir, "sample-plugin@sample-marketplace", null, null, null, "recommended", null));

			Assert.Contains("bundle id only", ex.Message, StringComparison.Ordinal);
			Assert.False(FileReference.Exists(ToolManifestJson.GetManifestFile(packageDir)));
		}

		[Fact]
		public void ValidatorRejectsUnknownPolicyAndManagementValues()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "claudeCode",
						Kind = "claudePlugin",
						Id = "sample-plugin",
						Policy = "recomended",
						Management = "instal",
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].policy" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].management" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorRejectsDuplicateExtensionIdentity()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "sample-extension",
					},
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "sample-extension",
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[1].id" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorRejectsUnsupportedClaudePluginShape()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "claudeCode",
						Kind = "claudePlugin",
						Id = "sample-plugin@sample-marketplace",
						Management = "install",
						Parameters = new Dictionary<string, string>
						{
							["scope"] = "project",
						},
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].id" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].parameters.scope" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorRejectsNullClaudeScopeWithoutThrowing()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "claudeCode",
						Kind = "claudePlugin",
						Id = "sample-plugin",
						Management = "install",
						Parameters = new Dictionary<string, string>
						{
							["scope"] = null!,
						},
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].parameters.scope" && x.Message == "Parameter values must be strings.");
		}

		[Fact]
		public void ValidatorWarnsWhenClaudeMarketplaceUrlDoesNotDeclareMarketplaceName()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "claudeCode",
						Kind = "claudePlugin",
						Id = "sample-plugin",
						Policy = "optional",
						Management = "install",
						Parameters = new Dictionary<string, string>
						{
							["marketplaceUrl"] = "https://example.invalid/plugins.git",
						},
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.True(result.IsValid, String.Join(Environment.NewLine, result.Issues.Select(x => x.Message)));
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].parameters.marketplaceUrl" && x.Severity == ToolManifestValidationSeverity.Warning);
		}

		[Fact]
		public void ValidatorRejectsCaseInsensitiveClaudePluginScope()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "claudeCode",
						Kind = "claudePlugin",
						Id = "sample-plugin",
						Policy = "optional",
						Management = "install",
						Parameters = new Dictionary<string, string>
						{
							["Scope"] = "project",
						},
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].parameters.Scope" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorRejectsParameterKeysThatCannotBeCommandTokens()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "custom-extension",
						Parameters = new Dictionary<string, string>
						{
							["bad-key"] = "value",
						},
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].parameters.bad-key" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorExplainsThatParameterKeysAreAsciiOnly()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "custom-extension",
						Policy = "optional",
						Management = "informational",
						Parameters = new Dictionary<string, string>
						{
							["café"] = "value",
						},
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].parameters.café" && x.Message == "Parameter keys may contain only ASCII letters, digits, and underscores.");
		}

		[Fact]
		public void ValidatorRejectsCrossPlatformRootedRelativeFiles()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "vscode",
						Kind = "vsix",
						Id = "example.sample-provider",
						Management = "install",
						SourcePath = "C:/Temp/sample-provider.vsix",
					},
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "custom-extension",
						Icon = "\\\\server\\share\\icon.png",
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].sourcePath" && x.Severity == ToolManifestValidationSeverity.Error);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[1].icon" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Theory]
		[InlineData("C:/Temp/sample-provider.vsix")]
		[InlineData("../../outside/sample-provider.vsix")]
		public void ValidatorRejectsUnsafeOptionalSourcePaths(string sourcePath)
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "custom-extension",
						Policy = "optional",
						Management = "informational",
						SourcePath = sourcePath,
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].sourcePath" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Theory]
		[InlineData("C:/Temp/icon.png")]
		[InlineData("../../outside/icon.png")]
		public void ValidatorRejectsUnsafeToolIconPaths(string icon)
		{
			ToolConfig config = new ToolConfig
			{
				Icon = icon,
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "icon" && x.Severity == ToolManifestValidationSeverity.Error);
		}

		[Fact]
		public void ValidatorReportsInvalidRelativeFilePathsWithoutThrowing()
		{
			ToolConfig config = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "customHost",
						Kind = "customKind",
						Id = "custom-extension",
						Policy = "optional",
						Management = "informational",
						Icon = "images\0icon.png",
					},
				},
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, _tempDir);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "toolExtensions[0].icon" && x.Message == "Path is invalid.");
		}

		[Theory]
		[InlineData("images/icon?.png")]
		[InlineData("images/icon*.png")]
		[InlineData("images/icon:alternate.png")]
		public void ValidatorRejectsWindowsInvalidRelativePathCharacters(string icon)
		{
			ToolConfig config = new ToolConfig
			{
				Icon = icon,
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "icon" && x.Message == "Path is invalid.");
		}

		[Fact]
		public void ValidatorRejectsBackslashRelativeFilePaths()
		{
			ToolConfig config = new ToolConfig
			{
				Icon = "images\\icon.png",
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir: null);

			Assert.False(result.IsValid);
			Assert.Contains(result.Issues, x => x.Path == "icon" && x.Message == "Path must use forward slashes.");
		}

		[Fact]
		public void VsixImporterRejectsRootedIconPath()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "bad-icon.vsix");
			CreateVsix(vsixFile, "C:/Temp/icon.png");

			Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, DirectoryReference.Combine(_tempDir, "Package")));
		}

		[Fact]
		public void VsixImporterRejectsIconPathWithControlCharacter()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "control-character-icon.vsix");
			CreateVsix(vsixFile, packageJson: """
				{
				  "publisher": "example",
				  "name": "sample-provider",
				  "version": "0.1.0",
				  "icon": "images/icon\u0000.png"
				}
				""");

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, DirectoryReference.Combine(_tempDir, "Package")));

			Assert.Contains("VSIX icon path is invalid", ex.Message, StringComparison.Ordinal);
		}

		[Fact]
		public void VsixImporterExplainsWhenVsixIsNotVsCodePackage()
		{
			FileReference vsixFile = FileReference.Combine(_tempDir, "visual-studio-extension.vsix");
			CreateVisualStudioVsix(vsixFile);

			InvalidDataException ex = Assert.Throws<InvalidDataException>(() => VsixManifestImporter.Import(vsixFile, DirectoryReference.Combine(_tempDir, "Package")));

			Assert.Equal("visual-studio-extension.vsix is not a VS Code extension package. VS Code VSIX packages contain extension/package.json.", ex.Message);
		}

		static void CreateVsix(FileReference file, string iconPath = "images/icon.png", string displayName = "Sample Provider", string description = "Sample provider for VS Code.", IReadOnlyDictionary<string, string>? localizedStrings = null, string? localizationJson = null, string? iconEntryPath = null, int iconDataLength = 4, string? packageJson = null, bool packageJsonWithBom = false)
		{
			using ZipArchive archive = ZipFile.Open(file.FullName, ZipArchiveMode.Create);
			ZipArchiveEntry packageEntry = archive.CreateEntry("extension/package.json");
			using (StreamWriter writer = new StreamWriter(packageEntry.Open(), new UTF8Encoding(packageJsonWithBom)))
			{
				writer.Write(packageJson ?? """
					{
					  "publisher": "example",
					  "name": "sample-provider",
					  "version": "0.1.0",
					  "displayName": "__DISPLAY_NAME__",
					  "description": "__DESCRIPTION__",
					  "icon": "__ICON__"
					}
					"""
					.Replace("__DISPLAY_NAME__", displayName, StringComparison.Ordinal)
					.Replace("__DESCRIPTION__", description, StringComparison.Ordinal)
					.Replace("__ICON__", iconPath, StringComparison.Ordinal));
			}

			if (localizedStrings != null || localizationJson != null)
			{
				ZipArchiveEntry localizationEntry = archive.CreateEntry("extension/package.nls.json");
				using StreamWriter writer = new StreamWriter(localizationEntry.Open());
				writer.Write(localizationJson ?? JsonSerializer.Serialize(localizedStrings));
			}

			ZipArchiveEntry iconEntry = archive.CreateEntry($"extension/{(iconEntryPath ?? iconPath).Replace('\\', '/')}");
			using Stream iconStream = iconEntry.Open();
			iconStream.Write(new byte[iconDataLength]);
		}

		static void CreateVisualStudioVsix(FileReference file)
		{
			using ZipArchive archive = ZipFile.Open(file.FullName, ZipArchiveMode.Create);
			ZipArchiveEntry manifestEntry = archive.CreateEntry("extension.vsixmanifest");
			using StreamWriter writer = new StreamWriter(manifestEntry.Open());
			writer.Write("""
				<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
				  <Metadata>
				    <Identity Id="SampleVS" Version="1.0" Language="en-US" Publisher="Example" />
				    <DisplayName>SampleVS</DisplayName>
				  </Metadata>
				</PackageManifest>
				""");
		}

		static void SetReadOnly(FileReference file, bool readOnly)
		{
			FileAttributes attributes = File.GetAttributes(file.FullName);
			File.SetAttributes(file.FullName, readOnly ? attributes | FileAttributes.ReadOnly : attributes & ~FileAttributes.ReadOnly);
		}
	}
}
