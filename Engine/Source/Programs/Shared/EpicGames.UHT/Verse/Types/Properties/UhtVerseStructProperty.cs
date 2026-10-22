// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse struct
/// </summary>
/// <param name="cppForm">Form of the structure</param>
/// <param name="classObj">Referenced structure</param>
public sealed class UhtVerseStructProperty(UhtStructCppForm cppForm, UhtVerseClass classObj) : UhtVerseProperty
{
	/// <summary>
	/// Form of the structure
	/// </summary>
	public UhtStructCppForm CppForm { get; } = cppForm;

	/// <summary>
	/// Referenced structure
	/// </summary>
	public UhtVerseClass Class { get; } = classObj;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append(Class.UEFieldSourceName);

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property)
	{
		return property is UhtStructProperty structProperty && structProperty.CppForm == CppForm && Class.UEFieldType != null && structProperty.ScriptStruct == Class.UEFieldType;
	}

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		return Class.UEFieldType is UhtScriptStruct scriptStruct ? new UhtStructProperty(CreatePropertySettings(outer, sourceName), CppForm, scriptStruct) : null;
	}
}
