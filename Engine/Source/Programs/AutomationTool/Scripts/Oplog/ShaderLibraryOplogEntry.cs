// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;
using System;
using System.Collections.Generic;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>A logical Stage projection from a selected ShaderLibrary op, not a cooked file.</summary>
	public sealed class ShaderLibraryStageView
	{
		public string Name { get; init; } = string.Empty;
		public string Destination { get; init; } = string.Empty;
		public int ChunkId { get; init; }
	}

	/// <summary>Reads current ShaderLibrary op metadata through the existing oplog prefix reader.</summary>
	[OplogEntry("ShaderLibraryOplogEntry")]
	public sealed class ShaderLibraryOplogEntry : OplogEntry
	{
		private string _key = string.Empty;
		public IReadOnlyList<ShaderLibraryStageView> StageViews => _stageViews;
		private readonly List<ShaderLibraryStageView> _stageViews = new();

		public override string StartsWithKey() => "ShaderLibrary-";
		public override string GetKey() => _key;

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			_key = entryField["key"].AsString();
			if (!_key.StartsWith(StartsWithKey(), StringComparison.Ordinal))
			{
				throw new AutomationTool.AutomationException($"Invalid ShaderLibrary op key {_key}.");
			}
			int FieldCount = 0;
			foreach (CbField _ in entryField.AsObject())
			{
				++FieldCount;
			}
			// Only a genuinely key-only record retires this library.
			if (FieldCount == 1)
			{
				return false;
			}
			if (!string.Equals(entryField["type"].AsString(), "ShaderLibrary", StringComparison.Ordinal)
				|| entryField["version"].AsInt32() != 1
				|| string.IsNullOrEmpty(entryField["library"].AsString())
				|| string.IsNullOrEmpty(entryField["format"].AsString())
				|| !entryField["header"].IsAttachment())
			{
				throw new AutomationTool.AutomationException($"ShaderLibrary op {_key} has an incompatible live envelope.");
			}
			CbField metadataField = entryField["metadata"];
			if (!metadataField.IsAttachment())
			{
				throw new AutomationTool.AutomationException($"ShaderLibrary op {_key} has no metadata attachment.");
			}
			CbObject metadata = DownloadAttachment(BaseOplogURL, metadataField.AsAttachment());
			if (metadata == CbObject.Empty || metadata["version"].AsInt32() != 1
				|| !metadata["stages"].IsArray()
				|| !string.Equals(metadata["library"].AsString(), entryField["library"].AsString(), StringComparison.Ordinal)
				|| !string.Equals(metadata["format"].AsString(), entryField["format"].AsString(), StringComparison.Ordinal))
			{
				throw new AutomationTool.AutomationException($"ShaderLibrary op {_key} has missing or incompatible metadata.");
			}
			foreach (CbField stageField in metadata["stages"].AsArray())
			{
				CbObject stage = stageField.AsObject();
				string name = stage["name"].AsString();
				string destination = stage["destination"].AsString();
				string format = stage["format"].AsString();
				if (string.IsNullOrEmpty(name) || string.IsNullOrEmpty(destination) || string.IsNullOrEmpty(format)
					|| !name.EndsWith(".ushaderbytecode", StringComparison.OrdinalIgnoreCase))
				{
					throw new AutomationTool.AutomationException($"ShaderLibrary op {_key} has an invalid Stage view.");
				}
				_stageViews.Add(new ShaderLibraryStageView
				{
					Name = name,
					Destination = destination,
					ChunkId = stage["chunk"].AsInt32(),
				});
			}
			return true;
		}
	}
#nullable disable
}
