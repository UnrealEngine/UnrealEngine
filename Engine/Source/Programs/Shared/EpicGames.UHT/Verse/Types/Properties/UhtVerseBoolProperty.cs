// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse logic
/// </summary>
public sealed class UhtVerseBoolProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("bool");

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtBoolProperty boolProperty && boolProperty.BoolType == UhtBoolType.Native;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtBoolProperty(CreatePropertySettings(outer, sourceName), UhtBoolType.Native);
}
