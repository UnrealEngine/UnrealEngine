// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Text.Json.Serialization;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Defines the type of modulePart
/// </summary>
public enum UhtVerseModuleKind
{
	/// <summary>The root modulePart common to all scripts in the modulePart</summary>
	RootModule,

	/// <summary>The package modulePart common to all scripts within a given .vmodule/directory modulePart for a script</summary>
	PackageModule,

	/// <summary>Module</summary>
	Module,
}

/// <summary>
/// Common definition for both Verse modules and Verse modulePart parts
/// </summary>
public abstract class UhtVerseModuleBase : UhtVerseType
{
	/// <summary>
	/// Type of modulePart
	/// </summary>
	public UhtVerseModuleKind ModuleKind { get; }

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => ModuleKind switch
	{
		UhtVerseModuleKind.RootModule => UhtVerseTypeKind.RootModule,
		UhtVerseModuleKind.PackageModule => UhtVerseTypeKind.PackageModule,
		UhtVerseModuleKind.Module => UhtVerseTypeKind.Module,
		_ => throw new NotImplementedException("Unexpected Verse modulePart kind")
	};

	/// <summary>
	/// Construct a root modulePart for a source file
	/// </summary>
	/// <param name="sourceFile">Source file being parsed</param>
	/// <param name="name">First part of the verse path from the UE module</param>
	protected UhtVerseModuleBase(UhtVerseSourceFile sourceFile, string name) : base(sourceFile, name)
	{
		ModuleKind = UhtVerseModuleKind.RootModule;
	}

	/// <summary>
	/// Construct a new child instance of a modulePart
	/// </summary>
	/// <param name="moduleKind">Type of modulePart being constructed</param>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the modulePart</param>
	/// <param name="lineNumber">Line number</param>
	protected UhtVerseModuleBase(UhtVerseModuleKind moduleKind, UhtVerseType outer, string name, int lineNumber) : base(outer, name, lineNumber)
	{
		ModuleKind = moduleKind;
	}

	/// <summary>
	/// Return the C++ declaration VNI generates for a native class, struct, or interface (see the UHT_Sample headers generated
	/// by VNI and FNativeInterfaceWriter::WriteClass and WriteInterface).  Unions aren't supported.
	/// </summary>
	/// <returns>Expected declaration</returns>
	public override string GetCppDeclaration()
	{
		return UhtVerseClass.GetCppDeclarationForClass(this);
	}
}

/// <summary>
/// Collection of all the different parts that make up a modulePart.  For a given UE modulePart,
/// the UhtVerseModuleParts are parse time and not unique.  The UhtVerseModules are unique.
/// </summary>
public sealed class UhtVerseModule : UhtVerseModuleBase
{
	/// <summary>
	/// Collection of all the parts contained within this modulePart
	/// </summary>
	public List<UhtVerseModulePart> Parts { get; } = [];

	/// <summary>
	/// True if VNI generates a class for the module.  Like NativeFileGenerator, the class is generated if the module has
	/// native or native_callable functions, or native data.  The class then has all of the data of the module
	/// (FNativeInterfaceWriter::WriteModuleClass), not just the native data.
	/// </summary>
	public bool HasNativeInterface { get; internal set; }

	/// <summary>
	/// Construct a root modulePart for a source file
	/// </summary>
	/// <param name="sourceFile">Source file being parsed</param>
	/// <param name="name">First part of the verse path from the UE module</param>
	public UhtVerseModule(UhtVerseSourceFile sourceFile, string name) : base(sourceFile, name)
	{
	}

	/// <summary>
	/// Construct a modulePart from an existing modulePart part
	/// </summary>
	/// <param name="outer"></param>
	/// <param name="part"></param>
	private UhtVerseModule(UhtVerseType outer, UhtVerseModulePart part) : base(part.ModuleKind, outer, part.Name, part.LineNumber)
	{
	}

	/// <inheritdoc/>
	[JsonIgnore]
	public override IEnumerable<UhtVerseType> Members
	{
		get
		{
			foreach (UhtVerseModulePart part in Parts)
			{
				foreach (UhtVerseType child in part.Children)
				{
					yield return child;
				}
			}
		}
	}

	/// <summary>
	/// Locate a child modulePart for this given modulePart part
	/// </summary>
	/// <param name="part"></param>
	private UhtVerseModule GetChildModule(UhtVerseModulePart part)
	{
		foreach (UhtVerseType type in Children)
		{
			if (type is UhtVerseModule module && module.Name.Equals(part.Name, StringComparison.Ordinal))
			{
				return module;
			}
		}

		// Add the module
		UhtVerseModule newModule = new(this, part);
		AddChild(newModule);
		return newModule;
	}

	/// <summary>
	/// Collect all the modulePart parts into the given modulePart
	/// </summary>
	/// <param name="type">Type to gather which could be a modulePart</param>
	public void GatherParts(UhtVerseType type)
	{
		foreach (UhtVerseType child in type.Children)
		{
			if (child is UhtVerseModulePart part)
			{
				UhtVerseModule childModule = GetChildModule(part);
				childModule.Parts.Add(part);
				part.MergedModule = childModule;

				// Check to see if the given part has native elements forcing the module to export
				if (!childModule.HasNativeInterface)
				{
					childModule.HasNativeInterface = part.Children.Any(child => child switch
					{
						UhtVerseFunction function => function.IsExported,
						UhtVerseData data => data.IsNative,
						_ => false,
					});
				}

				childModule.GatherParts(child);
			}
			else
			{
				GatherParts(child);
			}
		}
	}

	#region UE type binding support
	/// <inheritdoc/>
	public override string? GetUEBindingSourceName()
	{
		using BorrowStringBuilder borrowStringBuilder = new(StringBuilderCache.Small);
		StringBuilder builder = borrowStringBuilder.StringBuilder;
		builder.Append($"verse::{Module.Module.Name}{Module.Module.VersePath.Replace('/', '_').Replace('.', '_')}_");
		int length = builder.Length;
		builder.AppendPath(this, UhtVersePathSettings.WithPackageModulesAndUnderscores);
		if (builder.Length > length)
		{
			builder.Append('_');
		}
		builder.Append("module_impl");
		return builder.ToString();
	}

	/// <summary>
	/// Test to see if the modulePart contains any children that require a UE modulePart definition
	/// </summary>
	/// <returns>True if a UE modulePart definition is required</returns>
	public bool RequiresModuleDefinition()
	{
		foreach (UhtVerseModulePart modulePart in Parts)
		{
			if (modulePart.RequiresModuleDefinition())
			{
				return true;
			}
		}
		return false;
	}

	/// <inheritdoc/>
	public override void BindToUEType()
	{
		if (RequiresModuleDefinition())
		{
			base.BindToUEType();
		}
		foreach (UhtVerseType type in Children)
		{
			type.BindToUEType();
		}
	}
	#endregion
}

/// <summary>
/// Verse modulePart definition (name := modulePart: ...)
/// </summary>
/// <remarks>
/// Construct a new modulePart
/// </remarks>
public sealed class UhtVerseModulePart : UhtVerseModuleBase
{

	/// <summary>
	/// Specifiers on the modulePart macro (modulePart&lt;...&gt;)
	/// </summary>
	public List<UhtVerseSpecifier> MacroSpecifiers { get; } = [];

	/// <summary>
	/// The module that combines this part with the other parts of the module.  Set when the Verse types are bound.
	/// </summary>
	public UhtVerseModule? MergedModule { get; internal set; } = null;

	/// <summary>
	/// Construct a root modulePart for a source file
	/// </summary>
	/// <param name="sourceFile">Source file being parsed</param>
	/// <param name="name">First part of the verse path from the UE module</param>
	public UhtVerseModulePart(UhtVerseSourceFile sourceFile, string name) : base(sourceFile, name)
	{
	}

	/// <summary>
	/// Construct a new child instance of a modulePart
	/// </summary>
	/// <param name="moduleKind">The kind of module being created</param>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the modulePart</param>
	/// <param name="lineNumber">Line number</param>
	public UhtVerseModulePart(UhtVerseModuleKind moduleKind, UhtVerseType outer, string name, int lineNumber) : base(moduleKind, outer, name, lineNumber)
	{
	}

	#region UE type binding support
	/// <inheritdoc/>
	/// <summary>
	/// Test to see if the modulePart contains any children that require a UE modulePart definition
	/// </summary>
	/// <returns>True if a UE modulePart definition is required</returns>
	public bool RequiresModuleDefinition()
	{

		// We don't care about missing modules when VNI compiler is enabled
		if (Module.Module.VerseEnableVNI)
		{
			return false;
		}

		// If we have any native data or functions, then the modulePart needs to be present
		foreach (UhtVerseType type in Children)
		{
			bool requiredModuleDefinition = type switch
			{
				UhtVerseData verseData => verseData.IsExported,
				UhtVerseFunction verseFunction => verseFunction.IsExported,
				_ => false,
			};

			if (requiredModuleDefinition)
			{
				return true;
			}
		}
		return false;
	}
	#endregion
}
