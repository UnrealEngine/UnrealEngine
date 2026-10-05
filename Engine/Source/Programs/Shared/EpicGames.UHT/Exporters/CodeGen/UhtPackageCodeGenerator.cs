// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Reflection;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	/// <summary>
	/// Represents what parts of an export will be generated
	/// </summary>
	[Flags]
	public enum UhtExportTypeMode
	{
		/// <summary>
		/// Nothing will be generated
		/// </summary>
		None = 0,

		/// <summary>
		/// Any declarations that need to included in the header file
		/// </summary>
		Declarations = 0x1,

		/// <summary>
		/// Any definitions that need to be included in the cpp file
		/// </summary>
		Definitions = 0x2,

		/// <summary>
		/// Declarations and definitions are to be exported (used for anonymous types exported to the package file)
		/// </summary>
		All = Declarations | Definitions,
	}

	/// <summary>
	/// Helper methods for testing flags.  These methods perform better than the generic HasFlag which hits
	/// the GC and stalls.
	/// </summary>
	public static class UhtExportTypeModeExtensions
	{

		/// <summary>
		/// Test to see if any of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if any of the flags are set</returns>
		public static bool HasAnyFlags(this UhtExportTypeMode inFlags, UhtExportTypeMode testFlags)
		{
			return (inFlags & testFlags) != 0;
		}

		/// <summary>
		/// Test to see if all of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if all the flags are set</returns>
		public static bool HasAllFlags(this UhtExportTypeMode inFlags, UhtExportTypeMode testFlags)
		{
			return (inFlags & testFlags) == testFlags;
		}

		/// <summary>
		/// Test to see if a specific set of flags have a specific value.
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <param name="matchFlags">Expected value of the tested flags</param>
		/// <returns>True if the given flags have a specific value.</returns>
		public static bool HasExactFlags(this UhtExportTypeMode inFlags, UhtExportTypeMode testFlags, UhtExportTypeMode matchFlags)
		{
			return (inFlags & testFlags) == matchFlags;
		}
	}

	/// <summary>
	/// Collection of all registrations for a specific package
	/// </summary>
	internal sealed class UhtPackageRegistrations
	{
		public List<UhtEnum> Enumerations { get; } = [];
		public List<UhtScriptStruct> ScriptStructs { get; } = [];
		public List<UhtScriptStruct> RigVMStructs { get; } = [];
		public List<UhtClass> Classes { get; } = [];
		public List<UhtPartial> Partials { get; } = [];
	}

	internal sealed class UhtRegistrations
	{
		private readonly Dictionary<UhtPackage, UhtPackageRegistrations> _packageRegistrations = [];

		public UhtPackageRegistrations GetOrAdd(UhtField fieldObj)
		{
			UhtPackage package = fieldObj.Package;
			if (_packageRegistrations.TryGetValue(package, out UhtPackageRegistrations? registrations))
			{
				return registrations;
			}
			registrations = new();
			_packageRegistrations.Add(package, registrations);
			return registrations;
		}

		public UhtPackageRegistrations? TryGet(UhtPackage package)
		{
			return _packageRegistrations.TryGetValue(package, out UhtPackageRegistrations? registrations) ? registrations : null;
		}
	}

	class UhtPackageCodeGenerator(UhtObjectLinker linker)
	{
		public static string HeaderCopyright =
			"// Copyright Epic Games, Inc. All Rights Reserved.\r\n" +
			"/*===========================================================================\r\n" +
			$"\tGenerated code exported from {Assembly.GetExecutingAssembly().GetName().Name} v{Assembly.GetExecutingAssembly().GetName().Version}.\r\n" +
			"\tDO NOT modify this manually! Edit the corresponding .h files instead!\r\n" +
			"===========================================================================*/\r\n" +
			"\r\n";

		public static string RequiredCPPIncludes = "#include \"UObject/GeneratedCppIncludes.h\"\r\n";

		public static string EnableDeprecationWarnings = "PRAGMA_ENABLE_DEPRECATION_WARNINGS";
		public static string DisableDeprecationWarnings = "PRAGMA_DISABLE_DEPRECATION_WARNINGS";

		public bool SaveExportedHeaders => Module.Module.SaveExportedHeaders;

		public UhtObjectLinker Linker { get; } = linker;
		public UhtSession Session => Linker.Session;
		public UhtTypeInfo TypeInfo => Linker.TypeInfo;
		public UhtModule Module => Linker.Module;
		public virtual UhtExportTypeMode ExportTypeMode => UhtExportTypeMode.None;
		protected readonly UhtPreprocessorDefineFactory DefineFactory = new(new(linker.Module, linker.HeaderFile));

		protected StringBuilder AppendExports(StringBuilder builder, UhtReferenceCollector references)
		{

			// We only generate package registrations for anything generating definitions
			UhtRegistrations? registrations = null;
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				registrations = new();
			}

			// Export all the export types in the collector
			foreach (UhtField field in references.ExportTypes)
			{
				if (field is UhtEnum enumObj)
				{
					ExportEnum(builder, enumObj);
					registrations?.GetOrAdd(enumObj).Enumerations.Add(enumObj);
				}
				else if (field is UhtScriptStruct scriptStructObj)
				{
					ExportScriptStruct(builder, scriptStructObj);
					if (registrations != null && scriptStructObj.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
					{
						registrations.GetOrAdd(scriptStructObj).ScriptStructs.Add(scriptStructObj);
						if (scriptStructObj.RigVMStructInfo != null && scriptStructObj.RigVMStructInfo.Methods.Count > 0)
						{
							registrations.GetOrAdd(scriptStructObj).RigVMStructs.Add(scriptStructObj);
						}
					}
				}
				else if (field is UhtPartial partialObj)
				{
					ExportPartial(builder, partialObj);
					registrations?.GetOrAdd(partialObj).Partials.Add(partialObj);
				}
				else if (field is UhtFunction functionObj)
				{
					ExportFunction(builder, functionObj);
				}
				else if (field is UhtClass classObj)
				{
					if (!classObj.ClassFlags.HasAnyFlags(EClassFlags.Intrinsic))
					{
						ExportClass(builder, classObj);
						if (classObj.ClassType == UhtClassType.Interface && classObj.IsVerseField)
						{
							ExportVerseInterfaceProxy(builder, classObj);
						}
						registrations?.GetOrAdd(classObj).Classes.Add(classObj);
					}
				}
			}

			// Append the package registrations
			if (registrations != null)
			{
				foreach (UhtPackage package in Module.Packages)
				{
					builder.AppendPackageRegistration(Linker, package, registrations);
				}
			}
			return builder;
		}

		protected virtual void ExportEnum(StringBuilder builder, UhtEnum enumObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				using UhtCodeBlockComment blockComment = new(builder, enumObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, enumObj.DefineScope);
				builder.AppendEnumDecl(Module, enumObj);
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, enumObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, enumObj.DefineScope);
				builder.AppendEnumDef(Linker, enumObj);
			}
		}

		protected virtual void ExportScriptStruct(StringBuilder builder, UhtScriptStruct scriptStructObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				if (scriptStructObj.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
				{
					using UhtCodeBlockComment blockComment = new(builder, scriptStructObj);
					using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, scriptStructObj.DefineScope);
					builder.AppendScriptStructDecl(DefineFactory, scriptStructObj);
				}
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, scriptStructObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, scriptStructObj.DefineScope);
				builder.AppendScriptStructDef(Linker, scriptStructObj);
				Session.Tables!.CodeGeneratorInjectorTable.Inject(builder, scriptStructObj, UhtCodeGeneratorInjectionLocation.Source);
			}
		}

		protected virtual void ExportPartial(StringBuilder builder, UhtPartial partialObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				using UhtCodeBlockComment blockComment = new(builder, partialObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, partialObj.DefineScope);
				builder.AppendPartialDecl(DefineFactory, partialObj);
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, partialObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, partialObj.DefineScope);
				builder.AppendPartialDef(Linker, partialObj);
			}
		}

		protected virtual void ExportFunction(StringBuilder builder, UhtFunction functionObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				// The functions contained in the export types includes the delegates defined at the
				// package level AND any delegates defined inside a struct.
				using UhtCodeBlockComment blockComment = new(builder, functionObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, functionObj.DefineScope);
				builder.AppendFunction(Linker, functionObj, ReadOnlyMemory<UhtDefineScopeNext<UhtFunction>>.Empty, false, false);
			}
		}

		protected virtual void ExportClass(StringBuilder builder, UhtClass classObj)
		{
			throw new NotImplementedException("The code generator doesn't support exporting classes");
		}

		protected virtual void ExportVerseInterfaceProxy(StringBuilder builder, UhtClass classObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				using UhtCodeBlockComment blockComment = new(builder, classObj, "Verse Interface Proxy");
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
				builder.AppendNativeInterfaceVerseProxyDecl(classObj);
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, classObj, "Verse Interface Proxy Functions");
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
				builder.AppendNativeInterfaceVerseProxyFunctionDefs(classObj);
			}
		}
	}

	/// <summary>
	/// Helper formatting methods
	/// </summary>
	static class UhtPackageCodeGeneratorExtensions
	{
		extension(StringBuilder builder)
		{
			internal StringBuilder AppendLinkingMacros(UhtSession session, IReadOnlyList<UhtModule> sortedReferencedModules)
			{
				if (sortedReferencedModules.Count == 0)
				{
					return builder;
				}

				builder.AppendConstInitBlock(session, () =>
				{
					builder.AppendLine("// Monolithic linking macros");
					builder.AppendLine("#if IS_MONOLITHIC");
					foreach (UhtModule otherModule in sortedReferencedModules)
					{
						builder.AppendLine($"#define UHT_LINK_{otherModule.ShortName}(MODULE_INDEX, OBJECT_INDEX, POINTER) POINTER");
					}

					builder.AppendLine("// Modular linking macros");
					builder.AppendLine("#else // IS_MONOLITHIC");
					foreach (UhtModule otherModule in sortedReferencedModules)
					{
						builder.AppendLine($"#define UHT_LINK_{otherModule.ShortName}(MODULE_INDEX, OBJECT_INDEX, POINTER) UE::CodeGen::ConstInit::FCompiledInObjectReference{{ MODULE_INDEX, OBJECT_INDEX }}");
					}
					builder.AppendLine("#endif // IS_MONOLITHIC");
				});
				return builder;
			}

			internal StringBuilder AppendLinkingMacrosUndef(UhtSession session, IReadOnlyList<UhtModule> sortedReferencedModules)
			{
				if (sortedReferencedModules.Count == 0)
				{
					return builder;
				}

				builder.AppendConstInitBlock(session, () =>
				{
					foreach (UhtModule otherModule in sortedReferencedModules)
					{
						builder.AppendLine($"#undef UHT_LINK_{otherModule.ShortName}");
					}
				});
				return builder;
			}

			/// <summary>
			/// Append a forward declaration for the field
			/// </summary>
			/// <param name="field"></param>
			/// <returns></returns>
			internal StringBuilder AppendForwardDeclarationWithNamespace(UhtField field)
			{
				return field.Namespace.AppendSingleLine(builder, (builder) => builder.AppendForwardDeclaration(field));
			}
		}
	}

	/// <summary>
	/// Extension methods for UhtModule
	/// </summary>
	internal static class UhtModuleExtensions
	{
		extension(UhtModule module)
		{
			internal UhtCppIdentifier VniModuleStatics => new("Z_VerseRegistration_", module.Module.Name, "_Statics");

			// NOTE: This name is generated by V_CPP_MODULE_PACKAGEDESC_NAME macro
			internal UhtCppIdentifier VniPackageDesc => new("UHTAutoModule_", module.Module.Name, "_PackageDesc");
		}
	}
}
