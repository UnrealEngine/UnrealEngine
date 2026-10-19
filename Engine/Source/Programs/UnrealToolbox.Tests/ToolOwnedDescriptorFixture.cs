// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;

namespace UnrealToolbox.Tests
{
	static class ToolOwnedDescriptorFixture
	{
		public static ToolOwnedToolDescriptor Create(string id = "tool-owned-fixture", string revision = "integration-1")
			=> new ToolOwnedToolDescriptor
			{
				ContractVersion = 1,
				Id = id,
				Revision = revision,
				Name = "Tool-owned fixture",
				Description = "Synthetic integration metadata. This is not a qualified application installation.",
				Platform = "windows",
				LifecycleOwner = "tool",
				ExternalInstallation = new ToolExternalInstallationConfig
				{
					OwnerName = "Fixture Owner",
					ExecutablePath = @"%LOCALAPPDATA%\ToolOwnedFixture\Tool.exe",
					SetupUrl = "https://example.invalid/setup",
					ManagementUrl = "https://example.invalid/manage",
				},
				RunCommand = new ToolCommand { FileName = @"%LOCALAPPDATA%\ToolOwnedFixture\Tool.exe" },
			};

		public static JsonElement Section(params ToolOwnedToolDescriptor[] descriptors)
			=> JsonSerializer.SerializeToElement(descriptors, ToolManifestJson.SerializerOptions);
	}
}
