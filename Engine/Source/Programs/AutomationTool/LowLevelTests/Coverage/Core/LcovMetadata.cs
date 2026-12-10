// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using System.Text.Json;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>Reads the "&lt;lcov&gt;.meta.json" sidecar (see CoverageMerger.WriteLcovMetadata) recording an lcov's capture CL.</summary>
	public static class LcovMetadata
	{
		public const string MetaFileSuffix = ".meta.json";

		public static int? ReadCoverageChangelist(string LcovPath)
		{
			string MetaPath = LcovPath + MetaFileSuffix;
			if (!File.Exists(MetaPath))
			{
				return null;
			}

			try
			{
				using JsonDocument Doc = JsonDocument.Parse(File.ReadAllText(MetaPath));
				if (Doc.RootElement.TryGetProperty("changelist", out JsonElement ChangelistElement) &&
					ChangelistElement.TryGetInt32(out int Changelist))
				{
					return Changelist;
				}
			}
			catch (JsonException)
			{
				// Malformed sidecar - treat as absent.
			}

			return null;
		}
	}
}
