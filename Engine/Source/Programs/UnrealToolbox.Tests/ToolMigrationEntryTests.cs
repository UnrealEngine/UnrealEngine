// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolMigrationEntryTests
	{
		[Theory]
		[InlineData(ToolSourceKind.Horde, null, "Horde")]
		[InlineData(ToolSourceKind.Horde, "horde.example.com", "Horde")]
		[InlineData(ToolSourceKind.GitHub, "Studio tools (studio/marketplace)", "GitHub")]
		[InlineData(ToolSourceKind.External, "Studio registry", "Studio registry")]
		public void CanonicalTargetMatchesOnlyItsDeclaredSource(ToolSourceKind kind, string? detail, string label)
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("old-tool"), TargetToolId = new ToolId("new-tool"), TargetSourceKind = kind, TargetSourceDetail = detail }.Normalize();
			Assert.Equal(label, entry.TargetSourceLabel);
			Assert.True(entry.MatchesTarget(entry.TargetToolId, new ToolSourceInfo(kind, detail ?? "configured-horde")));
			Assert.False(entry.MatchesTarget(new ToolId("wrong-tool"), new ToolSourceInfo(kind, detail ?? "configured-horde")));
			Assert.False(entry.MatchesTarget(entry.TargetToolId, new ToolSourceInfo(ToolSourceKind.UnrealGameSync, detail ?? "configured-horde")));
			if (detail != null)
			{
				Assert.False(entry.MatchesTarget(entry.TargetToolId, new ToolSourceInfo(kind, "other source")));
				Assert.False(entry.MatchesTarget(entry.TargetToolId, new ToolSourceInfo(kind, detail.ToUpperInvariant())));
			}
		}

		[Theory]
		[InlineData(null, null)]
		[InlineData(ToolSourceKind.UnrealGameSync, null)]
		[InlineData((ToolSourceKind)99, null)]
		[InlineData(ToolSourceKind.GitHub, null)]
		[InlineData(ToolSourceKind.External, "")]
		[InlineData(ToolSourceKind.Horde, " ")]
		public void MissingUnsupportedOrAmbiguousSourceDetailsFailClosed(ToolSourceKind? kind, string? detail)
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("old-tool"), TargetToolId = new ToolId("new-tool"), TargetSourceKind = kind, TargetSourceDetail = detail };
			Assert.Throws<InvalidDataException>(() => entry.Normalize());
		}

		[Fact]
		public void NormalizationSnapshotsValidatedTargetIdentity()
		{
			ToolMigrationEntry input = new ToolMigrationEntry { UgsToolId = new ToolId("old-tool"), TargetToolId = new ToolId("new-tool"), TargetSourceKind = ToolSourceKind.External, TargetSourceDetail = "Expected registry" };
			ToolMigrationEntry normalized = input.Normalize();
			input.TargetSourceDetail = "Other registry";
			Assert.Equal("Expected registry", normalized.TargetSourceDetail);
			Assert.True(normalized.MatchesTarget(normalized.TargetToolId, new ToolSourceInfo(ToolSourceKind.External, "Expected registry")));
		}

		[Fact]
		public void MatchingSourceAndTargetIdsAreRejected()
		{
			ToolMigrationEntry entry = new ToolMigrationEntry { UgsToolId = new ToolId("same-tool"), TargetToolId = new ToolId("same-tool"), TargetSourceKind = ToolSourceKind.Horde };
			Assert.Throws<InvalidDataException>(() => entry.Normalize());
		}
	}
}
