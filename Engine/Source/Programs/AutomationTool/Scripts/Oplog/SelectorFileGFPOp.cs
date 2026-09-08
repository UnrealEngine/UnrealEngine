// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Serialization;
using System;

namespace AutomationScripts.Oplog
{
	/// <summary>
	/// Per-GameFeaturePlugin selector-file snapshot. Emitted once per registered GFP under the prefix-style key
	/// "SelectorFile.GFP.&lt;PluginName&gt;" (the plugin name is the key's tail), carrying only the selector-file
	/// JSON contents. On import the JSON is parsed and validated into a <see cref="SelectorFile"/>
	/// (<see cref="Selector"/>) so chunk assigners consume the same model as a project-configured selector file.
	/// Chunk assigners enumerate every instance via OplogEntries.OfType&lt;SelectorFileGFPOp&gt;().
	/// </summary>
	[OplogEntry("SelectorFileGFPOp")]
	public sealed class SelectorFileGFPOp : OplogEntry
	{
		// One op per GFP, keyed "SelectorFile.GFP.<PluginName>"; matched by this prefix so every GFP's op is read.
		private const string KeyPrefix = "SelectorFile.GFP.";

		public override string StartsWithKey() => KeyPrefix;

		// The full per-instance key (prefix + plugin) once parsed, for stable sorting / attribution.
		public override string GetKey() => string.IsNullOrEmpty(PluginName) ? KeyPrefix : KeyPrefix + PluginName;

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			string entryKey = entryField["key"].AsString();
			if (string.IsNullOrEmpty(entryKey) || !entryKey.StartsWith(KeyPrefix, StringComparison.Ordinal))
			{
				return false;
			}
			// The plugin this selector file belongs to is the tail of the key after the prefix.
			PluginName = entryKey.Substring(KeyPrefix.Length);

			CbField attachmentData = entryField["value"];
			CbObject attachment = DownloadAttachment(BaseOplogURL, attachmentData.AsAttachment());
			if (attachment == CbObject.Empty)
			{
				return false;
			}
			SelectorJson = attachment["selectorjson"].AsString();
			if (string.IsNullOrEmpty(PluginName) || string.IsNullOrEmpty(SelectorJson))
			{
				return false;
			}

			// Translate the raw JSON into a validated SelectorFile model. A malformed GFP selector file throws
			// (naming the plugin), the same as a project-configured selector file that fails to parse.
			Selector = SelectorFile.Parse(SelectorJson, $"GFP:{PluginName}", Log.Logger);
			return HasData;
		}

		public string PluginName { get; private set; } = "";
		public string SelectorJson { get; private set; } = "";

		/// <summary>
		/// The parsed, validated selector-file model for this GFP. Defaults to <see cref="SelectorFile.Empty"/>
		/// (a do-nothing selector) until <see cref="ParseData"/> replaces it, so consumers never null-check it.
		/// </summary>
		public SelectorFile Selector { get; private set; } = SelectorFile.Empty;

		public bool HasData => !string.IsNullOrEmpty(PluginName);
	}
}
