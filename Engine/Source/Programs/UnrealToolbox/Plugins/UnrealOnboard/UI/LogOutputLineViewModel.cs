// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	/// <summary>Connect-compatible message presentation over the unchanged process output.</summary>
	sealed class LogOutputLineViewModel : OutputLineViewModel
	{
		LogOutputLineViewModel(string text, bool isError)
		{
			Text = text;
			IsError = isError;
		}

		public string Text { get; }
		public string DisplayText => "> " + Text;
		public bool IsError { get; }

		public static LogOutputLineViewModel? FromOutput(OutputLine line)
		{
			// Deploy permits a timestamp before the JSON object, as in the progress parser.
			int start = line.Text.IndexOf('{', StringComparison.Ordinal);
			if (start >= 0)
			{
				try
				{
					using JsonDocument document = JsonDocument.Parse(line.Text.AsMemory(start));
					JsonElement value = document.RootElement;
					if (value.ValueKind == JsonValueKind.Object)
					{
						if (!value.TryGetProperty("msg", out JsonElement message))
						{
							return null;
						}
						string text = message.ValueKind == JsonValueKind.String ? message.GetString()! : JsonSerializer.Serialize(message);
						if (text.Length == 0 || text is "step_barstack" or "label_barstack" or "barstack")
						{
							return null;
						}
						return new LogOutputLineViewModel(text, value.TryGetProperty("error", out _));
					}
				}
				catch (JsonException)
				{
					// Unlike Connect, retain unrecognized output so diagnostics cannot disappear.
				}
			}
			return new LogOutputLineViewModel(line.Text, line.Source == OutputSource.StdErr);
		}
	}
}
