// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Interactivity;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using System.Text.Json;

namespace UnrealToolbox
{
	partial class AdditionalArgumentsWindow : Window
	{
		const string EncodedArgumentPrefix = "@json:";
		readonly IToolLaunchSettingsService? _launchSettingsService;
		readonly ILogger? _logger;
		readonly ToolId _toolId;

		public AdditionalArgumentsWindow()
		{
			InitializeComponent();
		}

		public AdditionalArgumentsWindow(IToolLaunchSettingsService launchSettingsService, ToolId toolId, string toolName, ILogger? logger = null)
			: this()
		{
			_launchSettingsService = launchSettingsService;
			_logger = logger;
			_toolId = toolId;
			Title = $"Additional Arguments - {toolName}";
			ArgumentsTextBox.Text = FormatArguments(launchSettingsService.GetAdditionalArguments(toolId));
		}

		internal static string FormatArguments(IReadOnlyList<string> arguments)
		{
			return String.Join(Environment.NewLine, arguments.Select(FormatArgument));
		}

		static string FormatArgument(string argument)
		{
			if (String.IsNullOrWhiteSpace(argument)
				|| argument.Contains('\r', StringComparison.Ordinal)
				|| argument.Contains('\n', StringComparison.Ordinal)
				|| argument.StartsWith(EncodedArgumentPrefix, StringComparison.Ordinal))
			{
				return EncodedArgumentPrefix + JsonSerializer.Serialize(argument);
			}

			return argument;
		}

		internal static IReadOnlyList<string> ParseArguments(string text)
		{
			List<string> arguments = new List<string>();
			using StringReader reader = new StringReader(text);
			while (reader.ReadLine() is string line)
			{
				if (String.IsNullOrWhiteSpace(line))
				{
					continue;
				}

				if (line.StartsWith(EncodedArgumentPrefix, StringComparison.Ordinal))
				{
					try
					{
						string? decoded = JsonSerializer.Deserialize<string>(line[EncodedArgumentPrefix.Length..]);
						if (decoded != null)
						{
							arguments.Add(decoded);
							continue;
						}
					}
					catch (JsonException)
					{
						// Treat malformed reserved-prefix text as a literal argument.
					}
				}

				arguments.Add(line);
			}

			return arguments;
		}

		void OnSaveClick(object? sender, RoutedEventArgs e)
		{
			if (_launchSettingsService == null)
			{
				return;
			}

			try
			{
				SaveErrorTextBlock.IsVisible = false;
				_launchSettingsService.SetAdditionalArguments(_toolId, ParseArguments(ArgumentsTextBox.Text ?? String.Empty));
				Close();
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Failed to save additional arguments for {ToolId}: {Message}", _toolId, ex.Message);
				SaveErrorTextBlock.Text = $"Unable to save additional arguments: {ex.Message}";
				SaveErrorTextBlock.IsVisible = true;
			}
		}

		void OnCancelClick(object? sender, RoutedEventArgs e)
		{
			Close();
		}
	}
}
