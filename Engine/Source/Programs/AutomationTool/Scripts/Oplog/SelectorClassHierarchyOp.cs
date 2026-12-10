// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;
using System;
using System.Collections.Generic;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Class-hierarchy snapshot for the selector-file resolver.
	/// Used to resolve a class and subclasses of that during chunk assignment
	/// </summary>
	[OplogEntry("SelectorClassHierarchyOp")]
	public sealed class SelectorClassHierarchyOp : OplogEntry
	{
		public override string GetKey() { return "Engine.SelectorClassHierarchy"; }

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			CbField attachmentData = entryField["value"];
			CbObject attachment = DownloadAttachment(BaseOplogURL, attachmentData.AsAttachment());
			if (attachment == CbObject.Empty)
			{
				return false;
			}

			CbField entriesField = attachment["entries"];
			ClassPathToDescendants.EnsureCapacity(entriesField.AsArray().Count);
			foreach (CbField entry in entriesField.AsArray())
			{
				string parent = entry["parent"].AsString();
				if (string.IsNullOrEmpty(parent))
				{
					continue;
				}

				HashSet<string> descendants = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				CbField descendantsField = entry["descendants"];
				descendants.EnsureCapacity(descendantsField.AsArray().Count);
				foreach (CbField item in descendantsField.AsArray())
				{
					string s = item.AsString();
					if (!string.IsNullOrEmpty(s))
					{
						descendants.Add(s);
					}
				}
				ClassPathToDescendants[parent] = descendants;
			}
			return true;
		}

		/// <summary>True when the op carried at least one resolved parent class.</summary>
		public bool HasData => ClassPathToDescendants.Count > 0;

		/// <summary>Parent class path → full transitive descendant set (flat).</summary>
		public Dictionary<string, HashSet<string>> ClassPathToDescendants =
			new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase);
	}
}
