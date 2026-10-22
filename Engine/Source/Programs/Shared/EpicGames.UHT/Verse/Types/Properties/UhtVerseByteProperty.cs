// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse char
/// </summary>
/// <param name="cppForm">Form of the byte</param>
public sealed class UhtVerseByteProperty(UhtByteCppForm cppForm) : UhtVerseProperty
{
	/// <summary>
	/// Form of the byte
	/// </summary>
	public UhtByteCppForm CppForm { get; } = cppForm;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append(CppForm == UhtByteCppForm.Utf8Char ? "verse::char8" : "uint8");

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtByteProperty byteProperty && byteProperty.CppForm == CppForm && byteProperty.Enum == null;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtByteProperty(CreatePropertySettings(outer, sourceName), CppForm);
}
