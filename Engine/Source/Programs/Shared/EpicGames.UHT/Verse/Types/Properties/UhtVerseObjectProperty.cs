// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse class or interface
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="cppForm">Form of the object reference</param>
/// <param name="referencedClass">Referenced class</param>
/// <param name="isNonNullable">If true, the reference can not be null</param>
public sealed class UhtVerseObjectProperty(UhtVerseType outerType, UhtObjectCppForm cppForm, UhtVerseClass referencedClass, bool isNonNullable) : UhtVerseProperty(outerType)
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
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		switch (textType)
		{
			case UhtVersePropertyTextType.CppType:
				if (CppForm == UhtObjectCppForm.TInterfaceInstance)
				{
					// Like VNI, a non-native interface is the forward declared verse::<name> (see UhtVerseClass.NonNativeInterfaceClass)
					if (!Class.IsNative)
					{
						return destination.TryWrite($"TInterfaceInstance<verse::{Class.Name}>", out charsWritten);
					}
					return destination.TryWrite($"TInterfaceInstance<{Class.UEFieldFullyQualifiedVerseProxyName}>", out charsWritten);
				}
				if (IsNonNullable)
				{
					if (!Class.IsNative)
					{
						return destination.TryWrite($"TNonNullPtr<verse::{Class.Name}>", out charsWritten);
					}
					return destination.TryWrite($"TNonNullPtr<{Class.UEFieldFullyQualifiedSourceName}>", out charsWritten);
				}
				if (!Class.IsNative)
				{
					return destination.TryWrite($"verse::{Class.Name}", out charsWritten);
				}
				return destination.TryWrite($"{Class.UEFieldFullyQualifiedSourceName}*", out charsWritten);

			default:
				throw new NotImplementedException("Unexpected property text type");
		}
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.AppendVerseNominalType(Class, qualified);
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		if (property is not UhtObjectProperty objectProperty || objectProperty.CppForm != CppForm || Class.UEFieldType == null || objectProperty.ReferencedClass != Class.UEFieldType)
		{
			return false;
		}
		return CppForm == UhtObjectCppForm.TInterfaceInstance || IsNonNullable == objectProperty.PropertyFlags.HasAnyFlags(EPropertyFlags.NonNullable);
	}

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		UhtClass? classObj = Class.IsNative ? Class.UEFieldType as UhtClass : OuterType.Session.UObject;
		if (classObj == null)
		{
			return null;
		}

		// Like the header parser, TNonNullPtr<c> is a wrapper (UhtPropertyResolveArgs.ParseWrappedType), so c declares the property
		bool isWrapped = CppForm == UhtObjectCppForm.NativeObject && IsNonNullable;
		UhtPropertySettings settings = CreatePropertySettings(outer, sourceName, isWrapped ? GetWrappedType(typeTokens) : typeTokens, ["{", "EDefaultConstructNonNullPtr", "::", "UnsafeDoNotUse", "}"]);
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
		UhtObjectProperty objectProperty = new(settings, CppForm, classObj);
		if (!Class.IsNative)
		{
			objectProperty.VerseType = Class;
			objectProperty.PropertyExportFlags |= UhtPropertyExportFlags.NeedsVerseType;
			if (CppForm == UhtObjectCppForm.TInterfaceInstance)
			{
				objectProperty.MetaData.Add("ObjectMustImplement", $"{Class.Module.VerseUEVNIPackageName}.{Class.FullPathWithUnderscores}");
			}
		}
		return objectProperty;
	}
}
