// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Verse.Types.Properties;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Specifies what type of text is being formatted
/// </summary>
public enum UhtVersePropertyTextType
{
	/// <summary>
	/// Format the C++ type of the property
	/// </summary>
	CppType,

	/// <summary>
	/// The full declaration including UE_VERSE_FIELD, TVal, and TPtr wrapping
	/// </summary>
	MemberDecl,
}

/// <summary>
/// Minimal representation of a property created from a Verse type.
/// </summary>
/// <remarks>
/// Construct a new root property
/// </remarks>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
public abstract class UhtVerseProperty(UhtVerseType outerType)
{
	/// <summary>
	/// Verse type containing the type expression the property was created from
	/// </summary>
	public UhtVerseType OuterType { get; } = outerType;

	/// <summary>
	/// If this is a nested verse property, this is the outer property
	/// </summary>
	public UhtVerseProperty? OuterProperty { get; set; } = null;

	/// <summary>
	/// Formatted the given text type into the destination span
	/// </summary>
	/// <param name="textType">Type of text to format</param>
	/// <param name="destination">Destination span</param>
	/// <param name="charsWritten">Number of characters written</param>
	/// <returns>True if the text was formatted, false if the destination is too small</returns>
	public abstract bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten);

	/// <summary>
	/// True if VNI passes a parameter of the given type by const reference (FNativeInterfaceWriter::WriteCppTypeStr
	/// with the Parameter context).  Primitives, enumerations, object references, types, and functions are passed by value.
	/// </summary>
	public virtual bool IsPassedByConstReference => false;

	/// <summary>
	/// True if a type is incomplete in the C++ declaration, requiring results to be returned in an argument.
	/// This mirrors IsIncompleteType in VerseNativeInterfaceGen: structures and containers of structures.
	/// </summary>
	public virtual bool IsIncompleteType => false;

	/// <summary>
	/// Append the cpp type that VNI generates for the property
	/// </summary>
	/// <param name="builder">Destination builder</param>
	/// <returns>Destination builder</returns>
	public StringBuilder AppendCppType(StringBuilder builder)
	{
		return builder.Append($"{this.CppType}");
	}

	/// <summary>
	/// Test to see if the given UHT property is the property UHT creates for the C++ type that VNI generates
	/// for this Verse property.
	/// </summary>
	/// <param name="property">UHT property being tested</param>
	/// <returns>True if the property is the expected type.  The default implementation returns false for Verse
	/// properties without a UHT equivalent.</returns>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Naming", "CA1716:Identifiers should not match keywords", Justification = "property is the term used by UHT")]
	public virtual bool IsExpectedProperty(UhtProperty property)
	{
		if (OuterProperty == null)
		{
			UhtPropertyExportFlags verseExportFlags = this.GetPropertyExportFlags();
			UhtPropertyExportFlags exportFlags = property.PropertyExportFlags & (UhtPropertyExportFlags.TPtr | UhtPropertyExportFlags.TVal | UhtPropertyExportFlags.IsWrappedInRestValue);
			if (verseExportFlags != exportFlags)
			{
				return false;
			}
		}
		return IsExpectedPropertyInternal(property);
	}

	/// <summary>
	/// Test to see if the given UHT property is the property UHT creates for the C++ type that VNI generates
	/// for this Verse property.
	/// </summary>
	/// <param name="property">UHT property being tested</param>
	/// <returns>True if the property is the expected type.  The default implementation returns false for Verse
	/// properties without a UHT equivalent.</returns>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Naming", "CA1716:Identifiers should not match keywords", Justification = "property is the term used by UHT")]
	protected abstract bool IsExpectedPropertyInternal(UhtProperty property);

	/// <summary>
	/// Create the UHT property for the C++ type that VNI generates for this Verse property.  The property is not
	/// added to the outer.
	/// </summary>
	/// <param name="outer">Class, structure, or function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <returns>The new property.  The default implementation returns null for Verse properties without a UHT
	/// equivalent or when a referenced Verse type isn't bound to a UE type.</returns>
	public virtual UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		return null;
	}

	/// <summary>
	/// Create the settings for a new public member property
	/// </summary>
	/// <param name="outer">Class, structure, or function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <returns>Property settings</returns>
	protected UhtPropertySettings CreatePropertySettings(UhtType outer, string sourceName)
	{
		UhtPropertySettings settings = new();
		settings.Reset(outer, outer.LineNumber, UhtPropertyCategory.Member, EPropertyFlags.None);
		settings.SourceName = sourceName;
		settings.EngineName = sourceName;
		settings.PropertyFlags |= EPropertyFlags.NativeAccessSpecifierPublic;
		settings.PropertyExportFlags = this.GetPropertyExportFlags();
		if (settings.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.IsWrappedInRestValue))
		{
			settings.MacroType = UhtPropertyMacroType.VerseField;
			settings.PropertyFlags |= EPropertyFlags.VerseOnly;
		}
		return settings;
	}

	/// <inheritdoc/>
	public override string ToString()
	{
		return AppendCppType(new StringBuilder()).ToString();
	}
}

static class UhtVersePropertyExtensions
{
	extension(UhtVerseProperty property)
	{
		public UhtPropertyExportFlags GetPropertyExportFlags()
		{
			UhtPropertyExportFlags exportFlags = UhtPropertyExportFlags.None;
			UhtVerseData? verseData = property.OuterType as UhtVerseData;
			if (verseData == null)
			{
				return exportFlags;
			}

			UhtVerseType? outer = verseData.Outer;
			if (outer == null)
			{
				return exportFlags;
			}

			bool needTPtrOrTVal = outer.TypeKind switch
			{
				UhtVerseTypeKind.RootModule => true,
				UhtVerseTypeKind.PackageModule => true,
				UhtVerseTypeKind.Module => true,
				UhtVerseTypeKind.Class => true,
				_ => false,
			};

			if (needTPtrOrTVal)
			{
				exportFlags |= verseData.IsVar ? UhtPropertyExportFlags.TPtr : UhtPropertyExportFlags.TVal;
			}

			if (!property.IsNativeRepresentation)
			{
				exportFlags |= UhtPropertyExportFlags.IsWrappedInRestValue;
			}

			return exportFlags;
		}

		/// <summary>
		/// True if the data uses a native representation.  This mirrors CDataDefinition::IsNativeRepresentation in the
		/// uLang compiler.  The data uses a native representation if any of the following are true:
		/// <list type="bullet">
		/// <item><description>The data is &lt;native&gt;</description></item>
		/// <item><description>The data is &lt;predicts&gt; and the type isn't a class</description></item>
		/// <item><description>The data has the @replicated attribute</description></item>
		/// <item><description>The data is contained in a class with the @replicatable attribute</description></item>
		/// </list>
		/// Testing the type requires the Verse symbol table, so this can only be used after the symbol table has been populated.
		/// </summary>
		public bool IsNativeRepresentation
		{
			get
			{
				UhtVerseData? verseData = property.OuterType as UhtVerseData;
				if (verseData == null)
				{
					return false;
				}

				if (verseData.IsNative)
				{
					return true;
				}

				bool isClassType = property is UhtVerseObjectProperty || property is UhtVerseStructProperty;
				if (verseData.TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Predicts) && !isClassType)
				{
					return true;
				}

				if (verseData.FindAttribute(UhtVerseAttributeNames.Replicated) != null)
				{
					return true;
				}

				if (verseData.Outer is UhtVerseClass outerClass && outerClass.FindAttribute(UhtVerseAttributeNames.Replicatable) != null)
				{
					return true;
				}

				return false;
			}
		}

		/// <summary>
		/// Return the brace initializer required for C++ types that are not default constructible.  This mirrors
		/// FNativeInterfaceWriter::WriteBraceInitializerStr in VerseNativeInterfaceGen.  The "var" pointer handled by
		/// VNI is not part of a Verse property, so the initializer is always that of the value type.
		/// </summary>
		/// <returns>The brace initializer or null if the type doesn't require one</returns>
		public string? GetDefaultMemberPropertyInitializer()
		{
			return property switch
			{
				UhtVerseVerseFunctionProperty => "{EDefaultConstructVerseFunction::UnsafeDoNotUse}",
				UhtVerseObjectProperty => "{EDefaultConstructNonNullPtr::UnsafeDoNotUse}", // Classes and interfaces, but not structs
				UhtVerseVerseClassProperty => "{EDefaultConstructNativeType::UnsafeDoNotUse}",
				UhtVerseVerseValueProperty => "{FVerseValue::EConstruct::UninitializedValue}", // any and comparable map to FVerseValue, which is not default constructible
				_ => null,
			};
		}
	}
}
