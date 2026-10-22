// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse char32 or int
/// </summary>
/// <param name="cppForm">Form of the integer</param>
public sealed class UhtVerseIntProperty(UhtIntProperty.UhtIntCppForm cppForm) : UhtVerseProperty
{
	/// <summary>
	/// Form of the integer
	/// </summary>
	public UhtIntProperty.UhtIntCppForm CppForm { get; } = cppForm;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append(CppForm == UhtIntProperty.UhtIntCppForm.Utf32Char ? "verse::char32" : "int32");

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtIntProperty intProperty && intProperty.CppForm == CppForm;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtIntProperty(CreatePropertySettings(outer, sourceName), CppForm);
}
