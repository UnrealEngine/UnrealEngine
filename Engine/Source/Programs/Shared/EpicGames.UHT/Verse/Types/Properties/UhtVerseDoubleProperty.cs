// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse float
/// </summary>
public sealed class UhtVerseDoubleProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("double");

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtDoubleProperty;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtDoubleProperty(CreatePropertySettings(outer, sourceName));
}
