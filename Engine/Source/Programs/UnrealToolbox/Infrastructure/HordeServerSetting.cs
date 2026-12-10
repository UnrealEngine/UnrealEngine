// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.Versioning;
using System.Text.Json;
using System.Text.Json.Nodes;
using EpicGames.Core;
using EpicGames.Horde.Utilities;
using Microsoft.Win32;
using JsonObject = System.Text.Json.Nodes.JsonObject;

namespace UnrealToolbox
{
	/// <summary>
	/// Checks whether the user has set a Horde server in any of the places HordeOptions reads one from. HordeOptions returns null
	/// for a value it cannot use, such as an invalid URL, but that still counts as set here, so a deployment default never replaces
	/// a setting the user wrote.
	/// </summary>
	static class HordeServerSetting
	{
		public static bool IsSet()
		{
			if (!String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable(HordeEnvKeys.HordeUrl)))
			{
				return true;
			}
			if (OperatingSystem.IsWindows())
			{
				return IsRegistryValueSet(@"HKEY_CURRENT_USER\SOFTWARE\Epic Games\Horde") || IsRegistryValueSet(@"HKEY_LOCAL_MACHINE\SOFTWARE\Epic Games\Horde");
			}

			// The same file as HordeOptions.GetConfigFile.
			DirectoryReference userFolder = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.UserProfile)
				?? DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData)
				?? DirectoryReference.GetCurrentDirectory();
			FileReference configFile = FileReference.Combine(userFolder, ".horde.json");
			return FileReference.Exists(configFile) && IsSetInConfig(FileReference.ReadAllBytes(configFile));
		}

		[SupportedOSPlatform("windows")]
		static bool IsRegistryValueSet(string keyName)
			=> Registry.GetValue(keyName, "Url", null) is object value && !(value is string text && text.Length == 0);

		/// <summary>
		/// Checks a Horde config file for a server. A missing, null or empty "server" is unset. Anything else is set, including a file
		/// that is not a JSON object, since writing a server would replace its contents.
		/// </summary>
		internal static bool IsSetInConfig(byte[] data)
		{
			JsonNode? root;
			try
			{
				// The options HordeOptions reads the file with.
				root = JsonNode.Parse(data, new JsonNodeOptions { PropertyNameCaseInsensitive = true }, new JsonDocumentOptions { AllowTrailingCommas = true });
			}
			catch (JsonException)
			{
				return true;
			}

			if (root is not JsonObject settings)
			{
				return true;
			}
			if (!settings.TryGetPropertyValue("server", out JsonNode? server) || server == null)
			{
				return false;
			}
			return !(server is JsonValue value && value.TryGetValue(out string? text) && text.Length == 0);
		}
	}
}
