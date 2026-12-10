// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Parsers;
using EpicGames.UHT.Verse.Tokenizer;
using EpicGames.UHT.Verse.Types;
using UnrealBuildBase;

namespace EpicGames.UHT.Verse.Tables;

/// <summary>
/// Names of the standard Verse keyword and specifier tables
/// </summary>
public static class UhtVerseTableNames
{

	/// <summary>
	/// Base table inherited by all other tables
	/// </summary>
	public const string Default = "Default";

	/// <summary>
	/// Keywords valid at file and module scope
	/// </summary>
	public const string Module = "Module";

	/// <summary>
	/// Keywords valid in class, struct, and interface bodies
	/// </summary>
	public const string Class = "Class";

	/// <summary>
	/// Keywords that start an element of any block (i.e. bp_vm_only:)
	/// </summary>
	public const string Element = "Element";

	/// <summary>
	/// Specifiers following the name of a definition (Name&lt;public&gt;)
	/// </summary>
	public const string Definition = "Definition";

	/// <summary>
	/// Specifiers following the parameters of a function (F()&lt;transacts&gt;)
	/// </summary>
	public const string Effect = "Effect";

	/// <summary>
	/// Specifiers following the var keyword (var&lt;private&gt;)
	/// </summary>
	public const string Var = "Var";

	/// <summary>
	/// Specifiers following the class, struct, and interface macros
	/// </summary>
	public const string ClassMacro = "ClassMacro";

	/// <summary>
	/// Specifiers following the enum macro
	/// </summary>
	public const string EnumMacro = "EnumMacro";

	/// <summary>
	/// Specifiers following the module macro
	/// </summary>
	public const string ModuleMacro = "ModuleMacro";
}

/// <summary>
/// Delegate invoked when a keyword is found on the right side of a definition (i.e. class, enum, module)
/// or at the start of an element (i.e. bp_vm_only)
/// </summary>
/// <param name="scope">Current parsing scope</param>
/// <param name="header">Parsed left side of the definition, or just the attributes and comments for element keywords</param>
/// <param name="token">Keyword token.  It has not been consumed.</param>
/// <returns>The created or receiving type, or null if the keyword doesn't apply and normal parsing should continue</returns>
public delegate UhtVerseType? UhtVerseKeywordDelegate(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token);

/// <summary>
/// Delegate invoked to apply a specifier to a type
/// </summary>
/// <param name="context">Specifier context</param>
/// <param name="specifier">Specifier being applied</param>
public delegate void UhtVerseSpecifierDelegate(UhtVerseSpecifierContext context, UhtVerseSpecifier specifier);

/// <summary>
/// Invoke the given method when the keyword is found on the right side of a definition
/// </summary>
[AttributeUsage(AttributeTargets.Method, AllowMultiple = true)]
public sealed class UhtVerseKeywordAttribute : Attribute
{

	/// <summary>
	/// Keyword table being extended
	/// </summary>
	public string? Extends { get; set; }

	/// <summary>
	/// Name of the keyword.  If not specified, the method name minus the "Keyword" suffix is used.
	/// </summary>
	public string? Keyword { get; set; }
}

/// <summary>
/// Invoke the given method when the specifier is applied to a type
/// </summary>
[AttributeUsage(AttributeTargets.Method, AllowMultiple = true)]
public sealed class UhtVerseSpecifierAttribute : Attribute
{

	/// <summary>
	/// Specifier table being extended
	/// </summary>
	public string? Extends { get; set; }

	/// <summary>
	/// Name of the specifier.  If not specified, the method name minus the "Specifier" suffix is used.
	/// </summary>
	public string? Specifier { get; set; }
}

/// <summary>
/// Context for specifier delegates
/// </summary>
/// <remarks>
/// Construct a new context
/// </remarks>
/// <param name="type">Type receiving the specifier</param>
/// <param name="tableName">Name of the table being used</param>
public sealed class UhtVerseSpecifierContext(UhtVerseType type, string tableName)
{

	/// <summary>
	/// Type receiving the specifier
	/// </summary>
	public UhtVerseType Type { get; } = type;

	/// <summary>
	/// Name of the specifier table being used
	/// </summary>
	public string TableName { get; } = tableName;
}

/// <summary>
/// Keyword table for a specific scope
/// </summary>
public sealed class UhtVerseKeywordTable : UhtLookupTable<UhtVerseKeywordDelegate>
{

	/// <summary>
	/// Construct a new keyword table
	/// </summary>
	public UhtVerseKeywordTable() : base(StringViewComparer.Ordinal)
	{
	}
}

/// <summary>
/// Specifier table for a specific context
/// </summary>
public sealed class UhtVerseSpecifierTable : UhtLookupTable<UhtVerseSpecifierDelegate>
{

	/// <summary>
	/// Construct a new specifier table
	/// </summary>
	public UhtVerseSpecifierTable() : base(StringViewComparer.Ordinal)
	{
	}
}

/// <summary>
/// Collection of the keyword and specifier tables used to parse Verse.  Entries are added by
/// static methods marked with the UhtVerseKeyword and UhtVerseSpecifier attributes in classes
/// marked with the UnrealHeaderTool attribute.
/// </summary>
public sealed class UhtVerseTables
{
	private static readonly Lazy<UhtVerseTables> s_default = new(() => new UhtVerseTables());

	/// <summary>
	/// Tables created from the executing assembly
	/// </summary>
	public static UhtVerseTables Default => s_default.Value;

	/// <summary>
	/// Keyword tables
	/// </summary>
	public UhtLookupTables<UhtVerseKeywordTable> KeywordTables { get; } = new("verse keywords");

	/// <summary>
	/// Specifier tables
	/// </summary>
	public UhtLookupTables<UhtVerseSpecifierTable> SpecifierTables { get; } = new("verse specifiers");

	/// <summary>
	/// Construct the tables from the executing assembly and any additional assemblies
	/// </summary>
	/// <param name="additionalAssemblies">Additional assemblies to scan for table entries</param>
	public UhtVerseTables(IEnumerable<Assembly>? additionalAssemblies = null)
	{
		KeywordTables.Create(UhtVerseTableNames.Default, "Default", null, true);
		KeywordTables.Create(UhtVerseTableNames.Module, "Module", UhtVerseTableNames.Default);
		KeywordTables.Create(UhtVerseTableNames.Class, "Class", UhtVerseTableNames.Default);
		KeywordTables.Create(UhtVerseTableNames.Element, "Element", null);

		SpecifierTables.Create(UhtVerseTableNames.Default, "Default", null, true);
		SpecifierTables.Create(UhtVerseTableNames.Definition, "Definition", UhtVerseTableNames.Default);
		SpecifierTables.Create(UhtVerseTableNames.Effect, "Effect", UhtVerseTableNames.Default);
		SpecifierTables.Create(UhtVerseTableNames.Var, "Var", UhtVerseTableNames.Default);
		SpecifierTables.Create(UhtVerseTableNames.ClassMacro, "ClassMacro", UhtVerseTableNames.Default);
		SpecifierTables.Create(UhtVerseTableNames.EnumMacro, "EnumMacro", UhtVerseTableNames.Default);
		SpecifierTables.Create(UhtVerseTableNames.ModuleMacro, "ModuleMacro", UhtVerseTableNames.Default);

		CheckForAttributes(Assembly.GetExecutingAssembly());
		if (additionalAssemblies != null)
		{
			foreach (Assembly assembly in additionalAssemblies)
			{
				CheckForAttributes(assembly);
			}
		}

		KeywordTables.Merge();
		SpecifierTables.Merge();
	}

	/// <summary>
	/// Apply the specifiers to the given type
	/// </summary>
	/// <param name="type">Type receiving the specifiers</param>
	/// <param name="tableName">Name of the specifier table</param>
	/// <param name="specifiers">Specifiers to apply</param>
	public void ApplySpecifiers(UhtVerseType type, string tableName, IEnumerable<UhtVerseSpecifier> specifiers)
	{
		UhtVerseSpecifierTable table = SpecifierTables.Get(tableName);
		UhtVerseSpecifierContext? context = null;
		foreach (UhtVerseSpecifier specifier in specifiers)
		{
			if (table.TryGetValue(specifier.Name, out UhtVerseSpecifierDelegate? specifierDelegate))
			{
				context ??= new UhtVerseSpecifierContext(type, tableName);
				specifier.IsKnown = true;
				specifierDelegate(context, specifier);
			}
		}
	}

	private void CheckForAttributes(Assembly assembly)
	{
		foreach (Type type in assembly.SafeGetLoadedTypes())
		{
			if (type.IsClass && type.GetCustomAttributes(false).Any(x => x is UnrealHeaderToolAttribute))
			{
				foreach (MethodInfo methodInfo in type.GetMethods(BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic))
				{
					foreach (Attribute methodAttribute in methodInfo.GetCustomAttributes())
					{
						if (methodAttribute is UhtVerseKeywordAttribute keywordAttribute)
						{
							OnKeywordAttribute(type, methodInfo, keywordAttribute);
						}
						else if (methodAttribute is UhtVerseSpecifierAttribute specifierAttribute)
						{
							OnSpecifierAttribute(type, methodInfo, specifierAttribute);
						}
					}
				}
			}
		}
	}

	private void OnKeywordAttribute(Type type, MethodInfo methodInfo, UhtVerseKeywordAttribute attribute)
	{
		string name = UhtLookupTableBase.GetSuffixedName(type, methodInfo, attribute.Keyword, "Keyword");
		if (String.IsNullOrEmpty(attribute.Extends))
		{
			throw new UhtIceException($"The 'UhtVerseKeyword' attribute on the {type.Name}.{methodInfo.Name} method doesn't have a table specified.");
		}
		KeywordTables.Get(attribute.Extends).Add(name, (UhtVerseKeywordDelegate)Delegate.CreateDelegate(typeof(UhtVerseKeywordDelegate), methodInfo));
	}

	private void OnSpecifierAttribute(Type type, MethodInfo methodInfo, UhtVerseSpecifierAttribute attribute)
	{
		string name = UhtLookupTableBase.GetSuffixedName(type, methodInfo, attribute.Specifier, "Specifier");
		if (String.IsNullOrEmpty(attribute.Extends))
		{
			throw new UhtIceException($"The 'UhtVerseSpecifier' attribute on the {type.Name}.{methodInfo.Name} method doesn't have a table specified.");
		}
		SpecifierTables.Get(attribute.Extends).Add(name, (UhtVerseSpecifierDelegate)Delegate.CreateDelegate(typeof(UhtVerseSpecifierDelegate), methodInfo));
	}
}
