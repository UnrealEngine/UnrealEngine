// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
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
			return builder.Append("TInterfaceInstance<").Append(Class.Name).Append('>');
		}
		return IsNonNullable ? builder.Append("TNonNullPtr<").Append(Class.Name).Append('>') : builder.Append(Class.Name).Append('*');
	}
}
