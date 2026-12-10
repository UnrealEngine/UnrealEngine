// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using System;

namespace AutomationScripts.Oplog
{
#nullable enable

	/// <summary>
	/// Per-GameFeaturePlugin selector-file snapshot, keyed "SelectorFile.GFP.&lt;PluginName&gt;". The JSON is parsed
	/// on import into <see cref="Selector"/>, the same model as a project-configured selector file.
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

			bool keep = TryParseSelector(SelectorJson, PluginName, Log.Logger, out SelectorFile selector, out string? parseError);
			Selector = selector;
			ParseError = parseError;
			return keep;
		}

		/// <summary>
		/// Returns false only for a valid selector with no policies (the op is dropped). An invalid selector is kept:
		/// returns true with <paramref name="selector"/> = <see cref="SelectorFile.Empty"/> and
		/// <paramref name="parseError"/> set, so the chunk assigner decides the severity rather than the oplog read.
		/// </summary>
		/// <remarks>
		/// Catches only <see cref="InvalidOperationException"/> (Parse's failure type) so transient Zen/HTTP errors still propagate.
		/// </remarks>
		internal static bool TryParseSelector(string json, string pluginName, ILogger logger, out SelectorFile selector, out string? parseError)
		{
			selector = SelectorFile.Empty;
			parseError = null;
			try
			{
				selector = SelectorFile.Parse(json, $"GFP:{pluginName}", logger);
			}
			catch (InvalidOperationException ex)
			{
				// Not logged here; the assigner reports it (error for FortProduct/EVO, warning for ContentWorker).
				parseError = ex.Message;
				return true;
			}

			if (selector.Policies.Count == 0)
			{
				logger.LogInformation("SelectorFile.GFP.{Plugin}: selector has no policies; dropping this plugin's GFP selector.", pluginName);
				selector = SelectorFile.Empty;
				return false;
			}
			return true;
		}

		public string PluginName { get; internal set; } = "";
		public string SelectorJson { get; private set; } = "";

		/// <summary>
		/// The parsed, validated selector-file model for this GFP. Defaults to <see cref="SelectorFile.Empty"/>
		/// (a do-nothing selector) until <see cref="ParseData"/> replaces it, so consumers never null-check it.
		/// </summary>
		public SelectorFile Selector { get; internal set; } = SelectorFile.Empty;

		/// <summary>Why the selector JSON was rejected, or null when it parsed. When set, <see cref="Selector"/> is <see cref="SelectorFile.Empty"/>.</summary>
		public string? ParseError { get; internal set; }

		public bool HasData => !string.IsNullOrEmpty(PluginName);
	}
}
