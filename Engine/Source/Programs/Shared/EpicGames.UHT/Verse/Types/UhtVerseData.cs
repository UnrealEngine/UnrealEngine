// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types.Properties;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse data definition (Name:type = value or var Name:type = value)
/// </summary>
/// <remarks>
/// Construct new data
/// </remarks>
/// <param name="outer">Containing type</param>
/// <param name="name">Name of the data</param>
/// <param name="lineNumber">Line number</param>
public sealed partial class UhtVerseData(UhtVerseType outer, string name, int lineNumber) : UhtVerseType(outer, name, lineNumber)
{
	/// <summary>
	/// Matches a decimal or hexadecimal integer literal
	/// </summary>
	[GeneratedRegex(@"^-?([0-9]+|0x[0-9A-Fa-f]+)$", RegexOptions.CultureInvariant)]
	private static partial Regex IntLiteral { get; }

	/// <summary>
	/// Matches a float literal (a fraction and/or exponent with an optional f64 suffix)
	/// </summary>
	[GeneratedRegex(@"^-?[0-9]+(\.[0-9]+([eE][+-]?[0-9]+)?|[eE][+-]?[0-9]+)(f64)?$", RegexOptions.CultureInvariant)]
	private static partial Regex FloatLiteral { get; }

	/// <summary>
	/// Matches a char literal
	/// </summary>
	[GeneratedRegex(@"^'(\\.|[^'\\])'$", RegexOptions.CultureInvariant)]
	private static partial Regex CharLiteral { get; }

	/// <summary>
	/// Matches the start of an archetype instantiation, i.e. "my_class{" or "my_module.my_struct{"
	/// </summary>
	[GeneratedRegex(@"^(?<Name>[A-Za-z_][A-Za-z0-9_]*(\s*\.\s*[A-Za-z_][A-Za-z0-9_]*)*)\s*\{", RegexOptions.CultureInvariant)]
	private static partial Regex ArchetypeStart { get; }

	/// <summary>
	/// Names followed by braces that aren't archetype instantiations of a class or struct: type macros (which make the
	/// definition a type alias), containers whose element types can't be inferred, and control flow
	/// </summary>
	private static readonly HashSet<string> s_nonArchetypeNames = ["type", "array", "map", "option", "block", "if", "for", "case", "spawn", "sync", "race", "rush", "branch", "defer", "profile", "external"];

	/// <summary>
	/// True if the data is mutable (var)
	/// </summary>
	public bool IsVar { get; set; } = false;

	/// <summary>
	/// True if the data was declared with "live"
	/// </summary>
	public bool IsLive { get; set; } = false;

	/// <summary>
	/// Specifiers attached to the var keyword (var&lt;private&gt;)
	/// </summary>
	public List<UhtVerseSpecifier> VarSpecifiers { get; } = [];

	/// <summary>
	/// Access level of the var setter (var&lt;private&gt;)
	/// </summary>
	public UhtVerseAccessLevel VarAccessLevel { get; set; } = UhtVerseAccessLevel.Default;

	/// <summary>
	/// Type of the data, if specified
	/// </summary>
	public UhtVerseExpression? Type { get; set; } = null;

	/// <summary>
	/// Initial value of the data, if specified
	/// </summary>
	public UhtVerseExpression? Value { get; set; } = null;

	/// <summary>
	/// The definition operator ("=" or ":=") used before the value
	/// </summary>
	public string? DefineOperator { get; set; } = null;

	/// <summary>
	/// A verse property instance that represents the type of the data
	/// </summary>
	public UhtVerseProperty? Property { get; internal set; } = null;

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => IsVar ? UhtVerseTypeKind.Var : UhtVerseTypeKind.Data;

	/// <summary>
	/// Return the C++ source name with the verse only prefix
	/// </summary>
	public string CppVerseOnlySourceName => $"{UhtNames.VerseNotNativePrefix}{Name}";

	/// <summary>
	/// Return the C++ source name for the data (i.e. the property name).  Like VNI (GetDataMemberCppName), data that isn't
	/// native has the Verse only prefix.  Module data always has the prefix, even when native (WriteModuleDataMember).
	/// </summary>
	public string CppSourceName => this.IsNative && !IsModuleData ? Name : CppVerseOnlySourceName;

	/// <summary>
	/// True if the data is a member of a module
	/// </summary>
	private bool IsModuleData => Outer != null && Outer.TypeKind.IsModule;

	/// <summary>
	/// True if VNI exports the data to C++, so it needs a property that matches the C++ declaration.  VNI exports every
	/// data member of a native class, struct, or interface (FNativeInterfaceWriter::WriteClassDataMember, which uses the
	/// __VerseOnly_ prefix for members that aren't native).  If VNI generates a class for a module, the class has every
	/// data member of the module, native or not (FNativeInterfaceWriter::WriteModuleClass and WriteModuleDataMember).
	/// Other data, such as the members of classes that aren't native, only exist in Verse.  Data with accessors (getters
	/// and setters) is a proxy without storage, so it isn't exported either (WriteClassDataMember skips _OptionalAccessors).
	/// </summary>
	public bool IsExported => !TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Getter | UhtVerseTypeFlags.Setter) && Outer switch
	{
		UhtVerseClass outerClass => outerClass.IsNative,
		UhtVerseModulePart { MergedModule: { } module } => module.HasNativeInterface,
		_ => this.IsNative,
	};

	/// <inheritdoc/>
	public override UhtVerseTypeRef ToTypeRef() => new(this, IsVar || IsLive || Value == null || Type != null ? TypeKind.ToFindOptions : UhtVerseFindOptions.DataTypeAlias);

	#region Type resolution support
	/// <inheritdoc/>
	protected override void ResolveSelf(UhtResolvePhase phase)
	{
		base.ResolveSelf(phase);
		switch (phase)
		{
			case UhtResolvePhase.Bases:
				// Only data exported to C++ needs a property.  Data that only exists in Verse can use types that have no C++
				// representation, i.e. a <closed> function used as a type in a class that isn't native.
				if (IsExported)
				{
					UhtVerseExpression? type = Type ?? InferValueType();
					if (type != null)
					{
						Property = UhtVersePropertyFactory.CreateProperty(Session.VerseSymbolTable, type.Value, this, this);
					}
				}
				ResolveOverride();
				break;

			case UhtResolvePhase.Properties:
				break;

			case UhtResolvePhase.Final:
				break;
		}
		return;
	}
	#region Property resolution support

	/// <inheritdoc/>
	protected override void ResolveChildren(UhtResolvePhase phase)
	{
		base.ResolveChildren(phase);
		Property?.Resolve(phase);
	}
	#endregion

	/// <summary>
	/// Infer the type of data without an explicit type (i.e. Value := 42) from its value.  UHT doesn't perform type
	/// inference, so only values that are unambiguously data are inferred: int, float, char, and string literals, true
	/// and false (logic), and archetype instantiations of a class or struct (my_class{...}).  Other values, such as type
	/// expressions (my_alias := int, which makes the definition a type alias), function calls, and containers, aren't
	/// inferred.
	/// </summary>
	/// <returns>The inferred type expression or null if the type can't be inferred</returns>
	private UhtVerseExpression? InferValueType()
	{
		if (Value == null)
		{
			return null;
		}
		UhtVerseExpression value = Value.Value;
		string text = value.Text.ToString().Trim();
		string? typeText = null;
		if (IntLiteral.IsMatch(text))
		{
			typeText = "int";
		}
		else if (FloatLiteral.IsMatch(text))
		{
			typeText = "float";
		}
		else if (CharLiteral.IsMatch(text))
		{
			typeText = "char";
		}
		else if (text.Length >= 2 && text[0] == '"' && text[^1] == '"')
		{
			typeText = "string";
		}
		else if (text is "true" or "false")
		{
			typeText = "logic";
		}
		else if (ArchetypeStart.Match(text) is { Success: true } match &&
			!s_nonArchetypeNames.Contains(match.Groups["Name"].Value) &&
			IsBracedToEnd(text, match.Length - 1))
		{
			typeText = match.Groups["Name"].Value;
		}
		return typeText != null ? new UhtVerseExpression(new StringView(typeText), value.LineNumber, value.InputStartPos) : null;

		// True if the brace at the given index is closed by the last character of the text
		static bool IsBracedToEnd(string text, int openIndex)
		{
			int depth = 0;
			for (int index = openIndex; index < text.Length; index++)
			{
				if (text[index] == '{')
				{
					depth++;
				}
				else if (text[index] == '}' && --depth == 0)
				{
					return index == text.Length - 1;
				}
			}
			return false;
		}
	}

	/// <summary>
	/// This mirrors LinkDataDefinitionOverride in the uLang compiler.  A data member of a class overrides the inherited
	/// data member with the same name.  Like the compiler, the qualifier is not used.  The compiler also requires the type
	/// to be a subtype of the overridden member's type, which is not tested.
	/// </summary>
	private void ResolveOverride()
	{
		if (Outer is not UhtVerseClass outerClass)
		{
			return;
		}

		List<UhtVerseData> datum = outerClass.FindInheritedMembers<UhtVerseData>(NameIndex);
		OverriddenDefinition = datum.Count == 1 ? datum[0] : null;
	}
	#endregion

	/// <summary>
	/// Given the collection of resolvables, try to locate the matching property
	/// </summary>
	/// <param name="resolvables"></param>
	/// <returns></returns>
	public UhtProperty? FindBoundVerseProperty(UhtResolvableTypes<UhtProperty, UhtVerseData> resolvables)
	{
		UhtValueFastList<UhtProperty> properties = resolvables.FindCppType(Name);

		if (properties.Count == 0 && Property is UhtVerseBoolProperty)
		{
			properties = resolvables.FindCppType($"b{Name}");
		}

		// Data that isn't native, and all module data, has the Verse only prefix
		string cppSourceName = CppSourceName;
		if (properties.Count == 0 && !cppSourceName.Equals(Name, StringComparison.Ordinal))
		{
			properties = resolvables.FindCppType(cppSourceName);
		}
		return properties.Count == 1 ? properties[0] : null;
	}

	/// <inheritdoc/>
	protected override void AppendDetails(StringBuilder builder)
	{
		base.AppendDetails(builder);
		if (VarAccessLevel != UhtVerseAccessLevel.Default)
		{
			builder.Append($" varaccess={VarAccessLevel}");
		}
		if (IsLive)
		{
			builder.Append(" live");
		}
		if (Type != null)
		{
			builder.Append($" type={Type.Value.Text}");
		}
		if (Value != null)
		{
			string value = Value.Value.Text.ToString();
			int newLine = value.IndexOfAny(['\r', '\n']);
			builder.Append(" value=").Append(newLine < 0 ? value : value[..newLine] + "...");
		}
	}

	/// <summary>
	/// Return the export flags of the C++ declaration of the data: the TVal or TPtr wrapper of data in modules and classes,
	/// and if the data isn't a native representation, the UE_VERSE_FIELD macro.
	/// </summary>
	/// <param name="typeProperty">Property for the type of the data, or null if the type is unknown</param>
	/// <returns>Export flags</returns>
	public UhtPropertyExportFlags GetPropertyExportFlags(UhtVerseProperty? typeProperty)
	{
		UhtPropertyExportFlags exportFlags = UhtPropertyExportFlags.None;
		if (Outer == null)
		{
			return exportFlags;
		}

		if (Outer.TypeKind.IsModule || Outer.TypeKind == UhtVerseTypeKind.Class)
		{
			exportFlags |= IsVar ? UhtPropertyExportFlags.TPtr : UhtPropertyExportFlags.TVal;
		}

		if (Outer.TypeKind.IsModule || !IsNativeRepresentation(typeProperty))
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
	/// </summary>
	/// <param name="typeProperty">Property for the type of the data, or null if the type is unknown, in which case the
	/// type is assumed not to be a class</param>
	/// <returns>True if the data uses a native representation</returns>
	public bool IsNativeRepresentation(UhtVerseProperty? typeProperty)
	{
		if (this.IsNative)
		{
			return true;
		}

		bool isClassType = typeProperty is UhtVerseObjectProperty || typeProperty is UhtVerseStructProperty;
		if (TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Predicts) && !isClassType)
		{
			return true;
		}

		if (FindAttribute(UhtVerseAttributeNames.Replicated) != null)
		{
			return true;
		}

		if (Outer is UhtVerseClass outerClass && outerClass.FindAttribute(UhtVerseAttributeNames.Replicatable) != null)
		{
			return true;
		}

		return false;
	}

	/// <summary>
	/// Return the C++ declaration VNI generates for the data (FNativeInterfaceWriter::WriteDataMember).  The name, the TVal
	/// or TPtr wrapper, and the UE_VERSE_FIELD macro only depend on the data.  If the data doesn't have a property, i.e. it
	/// doesn't have a type or the type isn't supported, the C++ type and initializer can't be determined, so a comment
	/// naming the Verse type is used in place of the C++ type.
	/// </summary>
	/// <returns>Expected declaration</returns>
	public override string GetCppDeclaration()
	{
		UhtPropertyExportFlags exportFlags = GetPropertyExportFlags(Property);

		string cppType = Property != null ? $"{Property.WrappedCppType}" : $"/* C++ type of the Verse type \"{(Type != null ? Type.Value.Text.ToString().Trim() : "unknown")}\" */";

		// Like VNI (GetDataMemberCppName), data that isn't native has a prefix so the name doesn't collide with native code
		string name = CppSourceName;
		string? initializer = Property?.GetDefaultMemberPropertyInitializer();

		using BorrowStringBuilder borrow = new(StringBuilderCache.Small);
		StringBuilder builder = borrow.StringBuilder;
		builder.Append($"{Environment.NewLine}\tUPROPERTY(){Environment.NewLine}\t");
		if (exportFlags.HasAnyFlags(UhtPropertyExportFlags.IsWrappedInRestValue))
		{
			builder.Append($"UE_VERSE_FIELD(({cppType}), {name}, ({initializer ?? "{}"}));");
		}
		else
		{
			builder.Append($"{cppType} {name}{initializer};");
		}
		builder.Append(Environment.NewLine);
		return builder.ToString();
	}
}
