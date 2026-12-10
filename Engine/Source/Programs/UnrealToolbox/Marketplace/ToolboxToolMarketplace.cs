// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>Trusted tool-owned descriptors shipped beside the Toolbox binary in Deploy.json.</summary>
	sealed class ToolboxToolMarketplace : IToolMarketplace, IToolMarketplaceSource, IToolMarketplaceRefreshState
	{
		internal static ToolSourceInfo BuiltInSource { get; } = new ToolSourceInfo(ToolSourceKind.External, "Toolbox-shipped");

		readonly DeploySettings _settings;
		readonly ILogger<ToolboxToolMarketplace> _logger;
		readonly Func<bool> _isWindows;
		readonly Func<bool> _isMacOS;
		readonly object _lockObject = new object();
		IReadOnlyList<MarketplaceTool> _trustedTools = Array.Empty<MarketplaceTool>();

		public event Action? OnStateChanged { add { } remove { } }
		public bool IsConfigured => (_isWindows() || _isMacOS()) && _settings.ToolOwnedTools.HasValue
			&& _settings.ToolOwnedTools.Value.ValueKind != JsonValueKind.Null;
		public ToolSourceInfo Source => BuiltInSource;
		public bool LastRefreshWasAuthoritative { get; private set; }

		public ToolboxToolMarketplace(DeploySettings settings, ILogger<ToolboxToolMarketplace> logger, Func<bool>? isWindows = null, Func<bool>? isMacOS = null)
		{
			_settings = settings;
			_logger = logger;
			_isWindows = isWindows ?? OperatingSystem.IsWindows;
			_isMacOS = isMacOS ?? OperatingSystem.IsMacOS;
		}

		public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			lock (_lockObject)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if ((!_isWindows() && !_isMacOS()) || _settings.ToolOwnedTools == null || _settings.ToolOwnedTools.Value.ValueKind == JsonValueKind.Null)
				{
					cancellationToken.ThrowIfCancellationRequested();
					_trustedTools = Array.Empty<MarketplaceTool>();
					LastRefreshWasAuthoritative = true;
					return Task.FromResult(_trustedTools);
				}
				JsonElement section = _settings.ToolOwnedTools.Value;
				if (section.ValueKind != JsonValueKind.Array)
				{
					_logger.LogWarning("Ignoring toolOwnedTools because the section must be an array");
					cancellationToken.ThrowIfCancellationRequested();
					LastRefreshWasAuthoritative = false;
					return Task.FromResult(_trustedTools);
				}

				Dictionary<ToolId, MarketplaceTool> tools = new Dictionary<ToolId, MarketplaceTool>();
				HashSet<ToolId> duplicateIds = new HashSet<ToolId>();
				bool authoritative = true;
				int index = 0;
				foreach (JsonElement entry in section.EnumerateArray())
				{
					cancellationToken.ThrowIfCancellationRequested();
					try
					{
						ToolOwnedToolDescriptor descriptor = entry.Deserialize<ToolOwnedToolDescriptor>(ToolManifestJson.DeserializerOptions)
							?? throw new InvalidDataException("The descriptor must be an object.");
						if (descriptor.Platform == "windows" && !_isWindows() || descriptor.Platform == "macos" && !_isMacOS())
						{
							continue;
						}
						ValidateNoPackageAssets(descriptor);
						ToolOwnedIntegration integration = new ToolOwnedIntegration(descriptor, Source);
						MarketplaceTool tool = new MarketplaceTool(integration.ToolId, integration.Name, integration.Description, null, null,
							Source, IconData: ReadBundledIcon(integration.ToolId), ToolOwnedIntegration: integration);
						if (!tools.TryAdd(tool.Id, tool))
						{
							duplicateIds.Add(tool.Id);
							throw new InvalidDataException("More than one descriptor declares this ToolId.");
						}
					}
					catch (Exception exception) when (exception is JsonException or InvalidDataException or ArgumentException)
					{
						authoritative = false;
						_logger.LogWarning(exception, "Ignoring toolOwnedTools entry {EntryIndex}. Other deployment settings remain active", index);
					}
					index++;
				}
				foreach (ToolId duplicateId in duplicateIds)
				{
					tools.Remove(duplicateId);
				}
				if (!authoritative)
				{
					foreach (MarketplaceTool previous in _trustedTools)
					{
						tools.TryAdd(previous.Id, previous);
					}
				}
				IReadOnlyList<MarketplaceTool> trustedTools = Array.AsReadOnly(tools.Values.ToArray());
				cancellationToken.ThrowIfCancellationRequested();
				_trustedTools = trustedTools;
				LastRefreshWasAuthoritative = authoritative;
				return Task.FromResult(_trustedTools);
			}
		}

		static byte[]? ReadBundledIcon(ToolId toolId)
		{
			using Stream? stream = typeof(ToolboxToolMarketplace).Assembly.GetManifestResourceStream($"UnrealToolbox.ExternalIcons.{toolId}.png");
			if (stream == null)
			{
				return null;
			}
			using MemoryStream buffer = new MemoryStream();
			stream.CopyTo(buffer);
			return buffer.ToArray();
		}

		static void ValidateNoPackageAssets(ToolOwnedToolDescriptor descriptor)
		{
			if (descriptor.Icon != null || descriptor.ToolExtensions?.Any(extension => extension?.SourcePath != null || extension?.Icon != null) == true)
			{
				throw new InvalidDataException("Toolbox-shipped descriptors cannot reference integration-package assets.");
			}
			foreach (ToolCommand? command in new[] { descriptor.InstallCommand, descriptor.UninstallCommand })
			{
				if (command != null && !Path.IsPathFullyQualified(Environment.ExpandEnvironmentVariables(command.FileName))
					&& (command.FileName.Contains('\\', StringComparison.Ordinal) || command.FileName.Contains('/', StringComparison.Ordinal)))
				{
					throw new InvalidDataException("Toolbox-shipped owner commands cannot reference package-relative executables.");
				}
			}
		}
	}
}
