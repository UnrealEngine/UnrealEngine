// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	/// <summary>Immutable validated integration metadata bound to its catalog source.</summary>
	sealed class ToolOwnedIntegration
	{
		readonly JsonElement _descriptor;

		public ToolId ToolId { get; }
		public ToolSourceInfo Source { get; }
		public string Revision { get; }
		public string Name { get; }
		public string Description { get; }

		public ToolOwnedIntegration(ToolOwnedToolDescriptor descriptor, ToolSourceInfo source)
		{
			ToolManifestValidationResult validation = ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor);
			ToolManifestValidationIssue? error = validation.Issues.FirstOrDefault(issue => issue.Severity == ToolManifestValidationSeverity.Error);
			if (error != null)
			{
				throw new InvalidDataException($"Invalid tool-owned descriptor: {error.Path}: {error.Message}");
			}
			ToolId = new ToolId(descriptor.Id);
			Source = source;
			Revision = descriptor.Revision;
			Name = descriptor.Name;
			Description = descriptor.Description;
			_descriptor = JsonSerializer.SerializeToElement(descriptor, ToolManifestJson.SerializerOptions);
		}

		public ToolOwnedToolDescriptor ReadDescriptor()
			=> _descriptor.Deserialize<ToolOwnedToolDescriptor>(ToolManifestJson.DeserializerOptions)
				?? throw new InvalidDataException("The validated descriptor is unavailable.");
	}
}
