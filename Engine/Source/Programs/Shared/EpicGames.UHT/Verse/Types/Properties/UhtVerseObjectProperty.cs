// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse class or interface
/// </summary>
/// <param name="cppForm">Form of the object reference</param>
/// <param name="referencedClass">Referenced class</param>
/// <param name="isNonNullable">If true, the reference can not be null</param>
public sealed class UhtVerseObjectProperty(UhtObjectCppForm cppForm, UhtVerseClass referencedClass, bool isNonNullable) : UhtVerseProperty
{
	/// <summary>
	/// Form of the object reference
	/// </summary>
	public UhtObjectCppForm CppForm { get; } = cppForm;

	/// <summary>
	/// Referenced class
	/// </summary>
	public UhtVerseClass Class { get; } = referencedClass;

	/// <summary>
	/// If true, the reference can not be null
	/// </summary>
	public bool IsNonNullable { get; } = isNonNullable;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder)
	{
		if (CppForm == UhtObjectCppForm.TInterfaceInstance)
		{
			return builder.Append("TInterfaceInstance<").Append(Class.UEFieldSourceName).Append('>');
		}
		return IsNonNullable ? builder.Append("TNonNullPtr<").Append(Class.UEFieldSourceName).Append('>') : builder.Append(Class.UEFieldSourceName).Append('*');
	}

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property)
	{
		if (property is not UhtObjectProperty objectProperty || objectProperty.CppForm != CppForm || Class.UEFieldType == null || objectProperty.ReferencedClass != Class.UEFieldType)
		{
			return false;
		}
		return CppForm == UhtObjectCppForm.TInterfaceInstance || IsNonNullable == objectProperty.PropertyFlags.HasAnyFlags(EPropertyFlags.NonNullable);
	}

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		if (Class.UEFieldType is not UhtClass classObj)
		{
			return null;
		}

		UhtPropertySettings settings = CreatePropertySettings(outer, sourceName);
		if (CppForm == UhtObjectCppForm.NativeObject)
		{
			// TNonNullPtr<c> only contributes flags to the native pointer to the class
			settings.PointerType = UhtPointerType.Native;
			if (IsNonNullable)
			{
				settings.PropertyFlags |= EPropertyFlags.NonNullable;
				settings.PropertyExportFlags |= UhtPropertyExportFlags.TNonNullPtr;
			}
		}
		return new UhtObjectProperty(settings, CppForm, classObj);
	}
}
