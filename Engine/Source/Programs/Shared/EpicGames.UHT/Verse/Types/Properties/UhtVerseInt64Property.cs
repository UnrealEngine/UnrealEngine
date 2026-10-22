// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse int
/// </summary>
public sealed class UhtVerseInt64Property : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("int64");

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtInt64Property;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtInt64Property(CreatePropertySettings(outer, sourceName));
}
