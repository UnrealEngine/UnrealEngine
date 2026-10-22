// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse type or subtype(c)
/// </summary>
/// <param name="cppForm">Form of the type reference (one of the Verse forms)</param>
/// <param name="referencedClass">Referenced class.  Verse class for the forms that are subtypes.</param>
public sealed class UhtVerseVerseClassProperty(UhtObjectCppForm cppForm, UhtVerseClass? referencedClass) : UhtVerseProperty
{
	/// <summary>
	/// Form of the type reference
	/// </summary>
	public UhtObjectCppForm CppForm { get; } = cppForm;

	/// <summary>
	/// Referenced class
	/// </summary>
	public UhtVerseClass? Class { get; } = referencedClass;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder)
	{
		return CppForm switch
		{
			UhtObjectCppForm.VerseType => builder.Append("verse::type"),
			UhtObjectCppForm.VerseCastableType => builder.Append("verse::castable_type"),
			UhtObjectCppForm.VerseConcreteType => builder.Append("verse::concrete_type"),
			UhtObjectCppForm.VerseCastableConcreteType => builder.Append("verse::castable_concrete_type"),
			UhtObjectCppForm.VerseSubtype => builder.Append("verse::subtype<").Append(Class!.UEFieldSourceName).Append('>'),
			UhtObjectCppForm.VerseCastableSubtype => builder.Append("verse::castable_subtype<").Append(Class!.UEFieldSourceName).Append('>'),
			UhtObjectCppForm.VerseConcreteSubtype => builder.Append("verse::concrete_subtype<").Append(Class!.UEFieldSourceName).Append('>'),
			UhtObjectCppForm.VerseCastableConcreteSubtype => builder.Append("verse::castable_concrete_subtype<").Append(Class!.UEFieldSourceName).Append('>'),
			_ => throw new UhtIceException($"Unexpected Verse class form {CppForm}"),
		};
	}

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property)
	{
		if (property is not UhtVerseClassProperty classProperty || classProperty.CppForm != CppForm)
		{
			return false;
		}

		// The non-subtype forms always reference UObject
		return Class == null || (Class.UEFieldType != null && classProperty.ReferencedClass == Class.UEFieldType);
	}

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtClass? referencedClass = Class == null ? outer.Session.UObject : Class.UEFieldType as UhtClass;
		return referencedClass != null ? new UhtVerseClassProperty(CreatePropertySettings(outer, sourceName), CppForm, referencedClass) : null;
	}
}
