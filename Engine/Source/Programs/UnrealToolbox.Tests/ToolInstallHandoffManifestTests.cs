// Copyright Epic Games, Inc. All Rights Reserved.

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
			string root = Path.Combine(Path.GetTempPath(), "toolbox-handoff-" + Guid.NewGuid().ToString("N"));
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
