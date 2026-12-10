// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse type or subtype(c)
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="cppForm">Form of the type reference (one of the Verse forms)</param>
/// <param name="referencedClass">Referenced class.  Verse class for the forms that are subtypes.</param>
public sealed class UhtVerseVerseClassProperty(UhtVerseType outerType, UhtObjectCppForm cppForm, UhtVerseClass? referencedClass) : UhtVerseProperty(outerType)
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
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		switch (textType)
		{
			case UhtVersePropertyTextType.CppType:
				return CppForm switch
				{
					UhtObjectCppForm.VerseType => destination.TryWrite($"verse::type", out charsWritten),
					UhtObjectCppForm.VerseCastableType => destination.TryWrite($"verse::castable_type", out charsWritten),
					UhtObjectCppForm.VerseConcreteType => destination.TryWrite($"verse::concrete_type", out charsWritten),
					UhtObjectCppForm.VerseCastableConcreteType => destination.TryWrite($"verse::castable_concrete_type", out charsWritten),
					UhtObjectCppForm.VerseSubtype => destination.TryWrite($"verse::subtype<{Class!.UEFieldFullyQualifiedSourceName}>", out charsWritten),
					UhtObjectCppForm.VerseCastableSubtype => destination.TryWrite($"verse::castable_subtype<{Class!.UEFieldFullyQualifiedSourceName}>", out charsWritten),
					UhtObjectCppForm.VerseConcreteSubtype => destination.TryWrite($"verse::concrete_subtype<{Class!.UEFieldFullyQualifiedSourceName}>", out charsWritten),
					UhtObjectCppForm.VerseCastableConcreteSubtype => destination.TryWrite($"verse::castable_concrete_subtype<{Class!.UEFieldFullyQualifiedSourceName}>", out charsWritten),
					_ => throw new UhtIceException($"Unexpected Verse class form {CppForm}"),
				};

			default:
				throw new NotImplementedException("Unexpected property text type");
		}
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		// (CTypeType::AsCodeRecursive)

		string keyword = CppForm switch
		{
			UhtObjectCppForm.VerseType or UhtObjectCppForm.VerseSubtype => "subtype",
			UhtObjectCppForm.VerseCastableType or UhtObjectCppForm.VerseCastableSubtype => "castable_subtype",
			UhtObjectCppForm.VerseConcreteType or UhtObjectCppForm.VerseConcreteSubtype => "concrete_subtype",
			UhtObjectCppForm.VerseCastableConcreteType or UhtObjectCppForm.VerseCastableConcreteSubtype => "castable_concrete_subtype",
			_ => throw new UhtIceException($"Unexpected Verse class form {CppForm}"),
		};

		// The non-subtype forms don't record the constraining type so they are assumed to be constrained by any
		if (Class == null)
		{
			return CppForm == UhtObjectCppForm.VerseType ? builder.Append("type") : builder.Append($"{keyword}(any)");
		}
		return builder.Append($"{keyword}(").AppendVerseNominalType(Class, qualified).Append(')');
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		if (property is not UhtVerseClassProperty classProperty || classProperty.CppForm != CppForm)
		{
			return false;
		}

		// The non-subtype forms always reference UObject
		return Class == null || (Class.UEFieldType != null && classProperty.ReferencedClass == Class.UEFieldType);
	}

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		UhtClass? referencedClass = Class == null ? outer.Session.UObject : Class.UEFieldType as UhtClass;
		return referencedClass != null ? new UhtVerseClassProperty(CreatePropertySettings(outer, sourceName, typeTokens, [ "{", "EDefaultConstructNativeType", "::", "UnsafeDoNotUse", "}" ]), CppForm, referencedClass) : null;
	}
}
