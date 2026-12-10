// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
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

	internal sealed class ToolOwnedWindowsEnvironment : IDisposable
	{
		readonly Dictionary<string, string?> _previousVariables = new Dictionary<string, string?>(StringComparer.Ordinal);

		public ToolOwnedWindowsEnvironment()
		{
			if (OperatingSystem.IsWindows())
			{
				return;
			}
			foreach (string name in new[] { "SystemRoot", "LOCALAPPDATA", "USERPROFILE", "ProgramFiles", "ProgramFiles(x86)" })
			{
				_previousVariables.Add(name, Environment.GetEnvironmentVariable(name));
				Environment.SetEnvironmentVariable(name, Path.Combine(Path.GetTempPath(), "Toolbox.WindowsEnvironment", name));
			}
		}

		public void Dispose()
		{
			foreach ((string name, string? value) in _previousVariables)
			{
				Environment.SetEnvironmentVariable(name, value);
			}
			_previousVariables.Clear();
		}
	}
}
