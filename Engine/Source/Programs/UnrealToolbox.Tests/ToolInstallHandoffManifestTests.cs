// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolInstallHandoffManifestTests
	{
		[Theory]
		[InlineData("\"installHandoffProbe\":true", true, true, true)]
		[InlineData("\"installHandoffProbe\":true", false, true, false)]
		[InlineData("\"installHandoffProbe\":true", true, false, false)]
		[InlineData("\"installHandoffProbe\":false", false, false, true)]
		[InlineData("\"installHandoffProbe\":null", true, true, false)]
		[InlineData("\"installHandoffProbe\":\"true\"", true, true, false)]
		[InlineData("\"InstallHandoffProbe\":true", true, true, false)]
		[InlineData("\"installHandoffProbe\":true,\"installHandoffProbe\":true", true, true, false)]
		public void ProbeRequiresExplicitHelperAndUpgradeFamily(string field, bool helper, bool family, bool valid)
		{
			string root = Path.Combine(TestDirectories.GetTempPath(), "toolbox-probe-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(root);
			try
			{
				File.WriteAllBytes(Path.Combine(root, "package.msi"), Array.Empty<byte>());
				File.WriteAllBytes(Path.Combine(root, "coordinator.exe"), Array.Empty<byte>());
				string optional = field
					+ (helper ? ",\"installHandoff\":\"coordinator.exe\"" : "")
					+ (family ? ",\"upgradeCode\":\"AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE\"" : "");
				FileReference manifest = new FileReference(Path.Combine(root, "Toolbox.json"));
				File.WriteAllText(manifest.FullName, "{\"manualInstall\":true,\"runCommand\":{\"fileName\":\"Tool.exe\"},\"installer\":{\"type\":\"msi\",\"path\":\"package.msi\",\"productCode\":\"AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE\"," + optional + "}}");
				if (valid)
				{
					Assert.NotNull(MsiInstallerManifest.LoadIfPresent(manifest, new DirectoryReference(root)));
				}
				else
				{
					Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifest, new DirectoryReference(root)));
				}
			}
			finally
			{
				Directory.Delete(root, true);
			}
		}

		[Theory]
		[InlineData("coordinator.exe", true, false, false, true)]
		[InlineData("coordinator.exe", true, false, false, true, true)]
		[InlineData("coordinator.exe", false, false, false, false)]
		[InlineData("coordinator.exe", true, true, false, false)]
		[InlineData("coordinator.exe", true, false, true, false)]
		[InlineData("../coordinator.exe", true, false, false, false)]
		[InlineData("C:/coordinator.exe", true, false, false, false)]
		[InlineData("missing.exe", true, false, false, false)]
		[InlineData("coordinator.cmd", true, false, false, false)]
		public void HandoffRequiresAnExplicitVisibleContainedExecutable(string handoff, bool manualInstall, bool requiresElevation, bool hidden, bool valid, bool nativeRepair = false)
		{
			string root = Path.Combine(TestDirectories.GetTempPath(), "toolbox-handoff-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(root);
			try
			{
				File.WriteAllBytes(Path.Combine(root, "package.msi"), Array.Empty<byte>());
				File.WriteAllBytes(Path.Combine(root, "coordinator.exe"), Array.Empty<byte>());
				FileReference manifest = new FileReference(Path.Combine(root, "Toolbox.json"));
				File.WriteAllText(manifest.FullName, JsonSerializer.Serialize(new
				{
					manualInstall, requiresElevation, hidden,
					installer = new { type = "msi", path = "package.msi", productCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE", installHandoff = handoff, nativeRepair },
					runCommand = new { fileName = "Tool.exe" },
				}));
				if (valid)
				{
					MsiInstallerDeclaration declaration = Assert.IsType<MsiInstallerDeclaration>(MsiInstallerManifest.LoadIfPresent(manifest, new DirectoryReference(root)));
					Assert.Equal(Path.Combine(root, handoff), declaration.InstallHandoff?.FullName);
					Assert.Equal(nativeRepair, declaration.Config.Installer!.NativeRepair);
				}
				else
				{
					Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifest, new DirectoryReference(root)));
				}
			}
			finally
			{
				Directory.Delete(root, true);
			}
		}
	}
}
