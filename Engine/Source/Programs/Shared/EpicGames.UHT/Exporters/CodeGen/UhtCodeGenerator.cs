// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

/// <summary>
/// Defines what is being exported
/// </summary>
internal enum UhtExportType
{
	/// <summary>
	/// The .generated.h file for a given header
	/// </summary>
	HeaderHFile,

	/// <summary>
	/// The .gen.cpp file for a given header
	/// </summary>
	HeaderCppFile,

	/// <summary>
	/// The .init.gen.cpp file for the whole module
	/// </summary>
	ModuleInitFile,

	/// <summary>
	/// The .Classes.h file for the whole module
	/// </summary>
	ModuleClasses,
}

internal static class UhtExportTypeExtensions
{
	extension(UhtExportType exportType)
	{
		public bool NeedsDeclarations => exportType switch
		{
			UhtExportType.HeaderHFile or UhtExportType.ModuleInitFile => true,
			UhtExportType.HeaderCppFile or UhtExportType.ModuleClasses => false,
			_ => throw new NotImplementedException("Unexpected export type")
		};

		public bool NeedsDefinitions => exportType switch
		{
			UhtExportType.HeaderCppFile or UhtExportType.ModuleInitFile => true,
			UhtExportType.HeaderHFile or UhtExportType.ModuleClasses => false,
			_ => throw new NotImplementedException("Unexpected export type")
		};

		public bool NeedsReferences => exportType.NeedsDefinitions;

		public bool NeedsDefineFactory => exportType.NeedsDeclarations;
	}
}

/// <summary>
/// Type of constructor on the class regardless of explicit or generated.
/// </summary>
internal enum UhtConstructorType
{
	ObjectInitializer,
	Default,
	ForbiddenDefault,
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

[UnrealHeaderTool]
class UhtCodeGenerator(UhtTypeInfo typeInfo, UhtModule module, UhtHeaderFile? headerFile) : UhtObjectLinker(typeInfo, module, headerFile)
{
	#region Public constants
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
	#endregion

	#region Helper Properties
	public UhtObjectLinker Linker => this;
	public bool SaveExportedHeaders => Module.Module.SaveExportedHeaders;
	#endregion

	#region Main entry point to perform code generation
	[UhtExporter(Name = "CodeGen", Description = "Standard UnrealEngine code generation", Options = UhtExporterOptions.Default,
		CppFilters = new string[] { "*.generated.cpp", "*.generated.*.cpp", "*.gen.cpp", "*.gen.*.cpp" },
		HeaderFilters = new string[] { "*.generated.h" })]
	public static void CodeGenerator(IUhtExportFactory factory)
	{
		UhtSession session = factory.Session;
		UhtTypeInfo typeInfo = new(factory);

		Task[] headerTasks = new Task[session.HeaderFileTypeCount];
		List<Task?> prereqs = [];

		// Generate the files for the header files
		foreach (UhtHeaderFile headerFile in session.SortedHeaderFiles)
		{
			prereqs.Clear();
			foreach (UhtHeaderFile referenced in headerFile.ReferencedHeadersNoLock)
			{
				if (headerFile != referenced)
				{
					prereqs.Add(headerTasks[referenced.HeaderFileTypeIndex]);
				}
			}

			headerTasks[headerFile.HeaderFileTypeIndex] = factory.CreateTask(prereqs,
				factory =>
				{
					new UhtCodeGenerator(typeInfo, headerFile.Module, headerFile)
						.GenerateHeaderHFile()
						.GenerateHeaderCppFile()
						;
				});
		}

		// Generate the files for the modules
		List<Task?> generatedModules = new(session.Modules.Count);
		foreach (UhtModule module in session.Modules)
		{
			prereqs.Clear();
			foreach (UhtHeaderFile headerFile in module.Headers)
			{
				prereqs.Add(headerTasks[headerFile.HeaderFileTypeIndex]);
			}
			foreach (UhtHeaderFile headerFile in module.AnonymousReferences.ReferencedHeaders)
			{
				prereqs.Add(headerTasks[headerFile.HeaderFileTypeIndex]);
			}

			generatedModules.Add(factory.CreateTask(prereqs,
				factory =>
				{
					List<UhtHeaderFile> moduleSortedHeaders = module.GetSortedHeaderFiles();
					new UhtCodeGenerator(typeInfo, module, null)
						.GenerateModuleClasses(moduleSortedHeaders)
						.GenerateModuleInit(moduleSortedHeaders);
				}));
		}

		// Wait for all the packages to complete
		List<Task> moduleTasks = new(generatedModules.Count);
		foreach (Task? output in generatedModules)
		{
			if (output != null)
			{
				moduleTasks.Add(output);
			}
		}
		Task.WaitAll([.. moduleTasks]);
	}
	#endregion

	#region Helper methods to export a list exports in a references class
	public StringBuilder AppendExports(StringBuilder builder, UhtExportType exportType, UhtReferenceCollector references)
	{

		// We only generate package registrations for anything generating definitions
		UhtRegistrations? registrations = exportType.NeedsReferences ? new() : null;
		UhtPreprocessorDefineFactory? defineFactory = exportType.NeedsDefineFactory ? new(FileID) : null;

		// Export all the export types in the collector
		foreach (UhtField field in references.ExportTypes)
		{
			if (field is UhtEnum enumObj)
			{
				ExportEnum(builder, exportType, enumObj);
				registrations?.GetOrAdd(enumObj).Enumerations.Add(enumObj);
			}
			else if (field is UhtScriptStruct scriptStructObj)
			{
				ExportScriptStruct(builder, defineFactory, exportType, scriptStructObj);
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
				ExportPartial(builder, defineFactory, exportType, partialObj);
				registrations?.GetOrAdd(partialObj).Partials.Add(partialObj);
			}
			else if (field is UhtFunction functionObj)
			{
				ExportFunction(builder, exportType, functionObj);
			}
			else if (field is UhtClass classObj)
			{
				if (!classObj.ClassFlags.HasAnyFlags(EClassFlags.Intrinsic))
				{
					ExportClass(builder, defineFactory, exportType, classObj);
					if (classObj.ClassType == UhtClassType.Interface && classObj.IsVerseField)
					{
						ExportVerseInterfaceProxy(builder, exportType, classObj);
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

	private void ExportEnum(StringBuilder builder, UhtExportType exportType, UhtEnum enumObj)
	{
		if (exportType.NeedsDeclarations)
		{
			using UhtCodeBlockComment blockComment = new(builder, enumObj);
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, enumObj.DefineScope);
			builder.AppendEnumDecl(Module, enumObj);
		}
		if (exportType.NeedsDefinitions)
		{
			using UhtCodeBlockComment blockComment = new(builder, enumObj);
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, enumObj.DefineScope);
			builder.AppendEnumDef(Linker, enumObj);
		}
	}

	private void ExportScriptStruct(StringBuilder builder, UhtPreprocessorDefineFactory? defineFactory, UhtExportType exportType, UhtScriptStruct scriptStructObj)
	{
		if (exportType.NeedsDeclarations)
		{
			if (scriptStructObj.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
			{
				using UhtCodeBlockComment blockComment = new(builder, scriptStructObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, scriptStructObj.DefineScope);
				builder.AppendScriptStructDecl(defineFactory!, scriptStructObj);
			}
		}
		if (exportType.NeedsDefinitions)
		{
			using UhtCodeBlockComment blockComment = new(builder, scriptStructObj);
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, scriptStructObj.DefineScope);
			builder.AppendScriptStructDef(Linker, scriptStructObj);
			Session.Tables!.CodeGeneratorInjectorTable.Inject(builder, scriptStructObj, UhtCodeGeneratorInjectionLocation.Source);
		}
	}

	private void ExportPartial(StringBuilder builder, UhtPreprocessorDefineFactory? defineFactory, UhtExportType exportType, UhtPartial partialObj)
	{
		if (exportType.NeedsDeclarations)
		{
			using UhtCodeBlockComment blockComment = new(builder, partialObj);
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, partialObj.DefineScope);
			builder.AppendPartialDecl(defineFactory!, partialObj);
		}
		if (exportType.NeedsDefinitions)
		{
			using UhtCodeBlockComment blockComment = new(builder, partialObj);
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, partialObj.DefineScope);
			builder.AppendPartialDef(Linker, partialObj);
		}
	}

	private void ExportFunction(StringBuilder builder, UhtExportType exportType, UhtFunction functionObj)
	{
		if (exportType.NeedsDefinitions)
		{
			// The functions contained in the export types includes the delegates defined at the
			// package level AND any delegates defined inside a struct.
			using UhtCodeBlockComment blockComment = new(builder, functionObj);
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, functionObj.DefineScope);
			builder.AppendFunction(Linker, functionObj, ReadOnlyMemory<UhtDefineScopeNext<UhtFunction>>.Empty, false, false);
		}
	}

	private void ExportClass(StringBuilder builder, UhtPreprocessorDefineFactory? defineFactory, UhtExportType exportType, UhtClass classObj)
	{
		if (exportType.NeedsDeclarations)
		{
			using UhtCodeBlockComment blockComment = new(builder, classObj);
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
			builder.AppendClassDecl(defineFactory!, classObj);
		}
		if (exportType.NeedsDefinitions)
		{
			// Collect the functions to be exported
			List<UhtFunction> sortedFunctions = [.. classObj.Functions];
			sortedFunctions.Sort((x, y) => StringComparerUE.OrdinalIgnoreCase.Compare(x.EngineName, y.EngineName));
			UhtUsedDefineScopes<UhtFunction> functions = new(sortedFunctions);
			using UhtDefineScopeAutoNexts<UhtFunction> functionNexts = new(Session, functions.Instances);

			// Output any functions
			for (int index = 0; index < functions.Instances.Count; index++)
			{
				builder.AppendClassFunction(Linker, classObj, functions.Instances[index], functionNexts.GetNexts(index));
			}

			{
				using UhtCodeBlockComment blockComment = new(builder, classObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
				builder.AppendClassDef(Linker, classObj, functions, functionNexts.GetNexts(-1));
				Session.Tables!.CodeGeneratorInjectorTable.Inject(builder, classObj, UhtCodeGeneratorInjectionLocation.Source);
			}
		}
	}

	private static void ExportVerseInterfaceProxy(StringBuilder builder, UhtExportType exportType, UhtClass classObj)
	{
		if (exportType.NeedsDeclarations)
		{
			using UhtCodeBlockComment blockComment = new(builder, classObj, "Verse Interface Proxy");
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
			builder.AppendNativeInterfaceVerseProxyDecl(classObj);
		}
		if (exportType.NeedsDefinitions)
		{
			using UhtCodeBlockComment blockComment = new(builder, classObj, "Verse Interface Proxy Functions");
			using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
			builder.AppendNativeInterfaceVerseProxyFunctionDefs(classObj);
		}
	}
	#endregion

	#region Code Generators
	/// <summary>
	/// For a given module, generate the .Classes.h file
	/// </summary>
	/// <param name="moduleSortedHeaders">Sorted list of headers by name of all headers in the module</param>
	private UhtCodeGenerator GenerateModuleClasses(List<UhtHeaderFile> moduleSortedHeaders)
	{
		using BorrowStringBuilder borrower = new(StringBuilderCache.Big);
		StringBuilder builder = borrower.StringBuilder;

		builder.Append(HeaderCopyright);
		builder.Append("#pragma once\r\n");
		builder.Append("\r\n");
		builder.Append("\r\n");

		List<UhtHeaderFile> headerFiles = new(moduleSortedHeaders.Count + Module.Headers.Count);
		headerFiles.AddRange(moduleSortedHeaders);

		foreach (UhtHeaderFile headerFile in Module.Headers)
		{
			if (headerFile.HeaderFileType == UhtHeaderFileType.Classes)
			{
				headerFiles.Add(headerFile);
			}
		}

		List<UhtHeaderFile> sortedHeaderFiles = [.. headerFiles.Distinct()];
		sortedHeaderFiles.Sort((x, y) => StringComparerUE.OrdinalIgnoreCase.Compare(x.FilePath, y.FilePath));

		foreach (UhtHeaderFile headerFile in sortedHeaderFiles)
		{
			if (headerFile.HeaderFileType == UhtHeaderFileType.Classes)
			{
				builder.Append($"#include \"{TypeInfo.Headers[headerFile.HeaderFileTypeIndex].IncludePath}\"\r\n");
			}
		}

		builder.Append("\r\n");

		if (SaveExportedHeaders)
		{
			string headerFilePath = Factory.MakePath(Module, "Classes.h");
			Factory.CommitOutput(headerFilePath, builder);
		}
		return this;
	}

	/// <summary>
	/// For a given module, generate the .init.gen.cpp file
	/// </summary>
	/// <param name="moduleSortedHeaders">Sorted list of headers by name of all headers in the package</param>
	private UhtCodeGenerator GenerateModuleInit(List<UhtHeaderFile> moduleSortedHeaders)
	{
		ref UhtTypeInfo.ModuleInfo moduleInfo = ref TypeInfo.Modules[Module.ModuleIndex];
		using BorrowStringBuilder borrower = new(StringBuilderCache.Big);
		StringBuilder builder = borrower.StringBuilder;

		// Collect information from all of the headers
		List<UhtField> singletons = [];
		StringBuilder declarations = new();

		foreach (UhtHeaderFile headerFile in moduleSortedHeaders)
		{
			foreach (UhtObject obj in headerFile.References.SortedDeclarations)
			{
				declarations.Append($"\t{obj.RegisteredExternalDecl}\r\n");
			}
			singletons.AddRange(headerFile.References.Singletons);
		}

		// Add in the anonymous references
		foreach (UhtObject obj in Module.AnonymousReferences.SortedDeclarations)
		{
			declarations.Append($"\t{obj.RegisteredExternalDecl}\r\n");
		}
		singletons.AddRange(Module.AnonymousReferences.Singletons);

		// No need to generate output if we have no declarations and we don't have verse
		bool hasDeclarations = declarations.Length > 0;
		if (!hasDeclarations && !Module.Module.HasVerse)
		{
			if (SaveExportedHeaders)
			{
				// We need to create the directory, otherwise UBT will think that this module has not been properly updated and won't write a Timestamp file
				System.IO.Directory.CreateDirectory(Module.Module.OutputDirectory);
			}
			return this;
		}
		IoHash declarationsHash = IoHash.Compute(declarations.ToString());

		singletons.Sort((lhs, rhs) => Comparer<int>.Default.Compare(lhs.ObjectSortIndex, rhs.ObjectSortIndex));

		List<UhtObject> linkableObjectsOrdered = [.. moduleInfo.LinkableObjects!
					.Select((int order, UhtObject obj) (p) => (p.Value, p.Key))
					.OrderBy(p => p.order)
					.Select(p => p.obj)];

		List<UhtPartial> partials = [.. Module.Packages.SelectMany(p => p.Children.OfType<UhtPartial>().Where(o => o.EngineType != UhtEngineType.NativeInterface))];

		builder.Append(HeaderCopyright);
		builder.Append(RequiredCPPIncludes);
		if (Module.Module.HasVerse)
		{
			builder.Append("#include \"VerseInteropMacros.h\"\r\n");
		}
		builder.Append($"{DisableDeprecationWarnings}\r\n");
		builder.Append($"void EmptyLinkFunctionForGeneratedCode{Module.ShortName}_init() {{}}\r\n");
		builder.AppendCompiledInObjectFormatGuard(Session);

		builder.AppendHFileReferences(Module.AnonymousReferences);
		builder.AppendCppFileReferences(Session, Module, moduleInfo.AnonymousHeaders, Module.AnonymousReferences);

		builder.AppendConstInitBlock(Session, () =>
		{
			builder.Append($"\t{Session.UPackage.ConstInitExternalDecl}\r\n");
		});

		if (Session.IncludeDebugOutput)
		{
			builder.Append("#if 0\r\n");
			foreach (UhtHeaderFile headerFile in moduleSortedHeaders)
			{
				builder.Append($"\t{headerFile.FilePath}\r\n");
			}
			builder.Append(declarations);
			builder.Append("#endif\r\n");
		}

		// Generate the UE packages if we have any declarations
		if (hasDeclarations)
		{
			builder.AppendParamsBlock(Session, () =>
			{
				foreach (UhtObject obj in singletons)
				{
					builder.Append($"\t{obj.RegisteredExternalDecl}\r\n");
				}
			});

			builder.AppendConstInitBlock(Session, () =>
			{
				ref UhtTypeInfo.ModuleInfo moduleInfo = ref TypeInfo.Modules[Module.ModuleIndex];

				foreach (UhtObject obj in singletons)
				{
					builder.Append($"\t{obj.ConstInitExternalDecl}\r\n");
				}

				foreach ((UhtObject obj, int index) in moduleInfo.LinkableObjects!)
				{
					builder.Append($"\t{obj.ConstInitExternalDecl}\r\n");
				}

				foreach (UhtPartial partial in partials)
				{
					builder.Append($"\t{partial.ConstInitExternalDecl}\r\n");
				}

				builder.AppendLine($$"""
						extern {{Module.Api}}UObject* const {{Module.LinkableObjects}}[{{linkableObjectsOrdered.Count}}] = 
						{
						""");
				foreach (UhtObject obj in linkableObjectsOrdered)
				{
					using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, obj.DefineScope);
					builder.AppendLine($"\t{Linker.ConstInitSingletonRef(obj)}, ");
					if (obj.DefineScope != UhtDefineScope.None)
					{
						macroBlockEmitter.SetElse(UhtDefineScope.None);
						builder.AppendLine("\tnullptr, ");
					}
				}
				builder.AppendLine($$"""
						};	

						""");

				if (partials.Count != 0)
				{
					builder.AppendLine($$"""
							extern UE::CoreUObject::Private::FPartialClass* const Z_Partials_{{Module.ShortName}}[{{partials.Count}}] = 
							{
							""");
					foreach (UhtPartial partial in partials)
					{
						using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, partial.DefineScope);
						builder.AppendLine($"\t{Linker.ConstInitSingletonRef(partial)}, ");
						if (partial.DefineScope != UhtDefineScope.None)
						{
							macroBlockEmitter.SetElse(UhtDefineScope.None);
							builder.AppendLine("\tnullptr, ");
						}
					}
					builder.AppendLine($$"""
							};	

							""");
				}

				if (Module.SortedReferencedModules.Count > 0)
				{
					builder.AppendLine("// Linkable object arrays from other modules");
					builder.AppendLine("#if !IS_MONOLITHIC");
					foreach (UhtModule otherModule in Module.SortedReferencedModules)
					{
						builder.AppendLine($"extern {otherModule.Api}UObject* const {otherModule.LinkableObjects}[{TypeInfo.Modules[otherModule.ModuleIndex].LinkableObjects!.Count}];");
					}

					builder.AppendLine($$"""
							const TConstArrayView<UObject* const> {{Module.LinkedModules}}[{{Module.SortedReferencedModules.Count}}] = 
							{
							""");
					foreach (UhtModule otherModule in Module.SortedReferencedModules)
					{
						builder.AppendLine($"\tMakeArrayView({otherModule.LinkableObjects}, {TypeInfo.Modules[otherModule.ModuleIndex].LinkableObjects!.Count}), ");
					}
					builder.AppendLine($$"""
							};	

							""");
					builder.AppendLine("#endif // !IS_MONOLITHIC");
				}
			});

			builder.AppendLinkingMacros(Session, Module.SortedReferencedModules);

			AppendExports(builder, UhtExportType.ModuleInitFile, Module.AnonymousReferences);

			// Compute a composite hash of everything that is contributing to this module
			IoHash bodiesHash = new(UInt64.MaxValue, UInt64.MaxValue, UInt32.MaxValue);
			foreach (UhtHeaderFile headerFile in moduleSortedHeaders)
			{
				ref UhtTypeInfo.HeaderInfo headerInfo = ref TypeInfo.Headers[headerFile.HeaderFileTypeIndex];
				bodiesHash = IoHash.Combine(bodiesHash, headerInfo.BodyHash);
			}
			foreach (UhtObject obj in Module.AnonymousReferences.ExportTypes)
			{
				if (obj is UhtClass classObj && classObj.ClassFlags.HasAnyFlags(EClassFlags.Intrinsic))
				{
					continue;
				}
				bodiesHash = IoHash.Combine(bodiesHash, TypeInfo.Objects[obj.ObjectTypeIndex].Hash);
			}

			// Generate the packages
			foreach (UhtPackage package in Module.Packages)
			{
				builder.AppendPackage(Linker, package, singletons, bodiesHash, declarationsHash);
			}

			builder.AppendModuleRegistration(Linker, linkableObjectsOrdered, partials);
		}

		// Verse registration
		if (Module.Module.HasVerse)
		{
			builder.Append($"namespace {Module.VniModuleStatics}\r\n");
			builder.Append("{\r\n");
			if (Module.Module.VerseDependencies.Count > 0)
			{
				builder.Append("\tconst FVniPackageName Dependencies[] = {\r\n");
				foreach (string dependency in Module.Module.VerseDependencies)
				{
					builder.Append($"\t\t{GetVniPackageName(dependency)},\r\n");
				}
				builder.Append("\t};\r\n");
			}
			builder.Append($"\tconst FVniPackageName Name = {GetVniPackageName(Module.Module.VersePackageName)};\r\n");
			builder.Append("\tV_DEFINE_CPP_MODULE_REGISTRAR(\r\n");
			builder.Append("\t\tUHT,\r\n");
			builder.Append($"\t\t{Module.Module.Name},\r\n");
			builder.Append("\t\tName,\r\n");
			builder.Append($"\t\tTEXT(\"{Module.Module.VerseModulePublicName}\"),\r\n");
			builder.Append($"\t\tTEXT(\"{Module.Module.VersePath}\"),\r\n");
			builder.Append($"\t\tEVerseScope::{Module.Module.VerseScope},\r\n");
			builder.Append($"\t\tTEXT(\"{Module.Module.VerseDirectoryPath}\"),\r\n");
			builder.Append($"\t\t").Append(Module.Module.VerseDependencies.Count > 0 ? "Dependencies" : "nullptr").Append(",\r\n");
			builder.Append($"\t\t{Module.Module.VerseDependencies.Count},\r\n");
			builder.Append($"\t\tnullptr,\r\n");
			builder.Append($"\t\t{(Module.Module.VerseEnableVNI ? "true" : "false")});\r\n");
			builder.Append("}\r\n");
		}

		builder.AppendLinkingMacrosUndef(Session, Module.SortedReferencedModules);

		builder.Append(EnableDeprecationWarnings).Append("\r\n");

		if (SaveExportedHeaders)
		{
			string cppFilePath = Factory.MakePath(Module, ".init.gen.cpp");
			Factory.CommitOutput(cppFilePath, builder);
		}
		return this;
	}

	/// <summary>
	/// For a given header file, generated the .generated.h file
	/// </summary>
	public UhtCodeGenerator GenerateHeaderHFile()
	{
		if (HeaderFile == null)
		{
			throw new UhtIceException("Header file must be set when calling this code generator");
		}

		ref UhtTypeInfo.HeaderInfo headerInfo = ref TypeInfo.Headers[HeaderFile.HeaderFileTypeIndex];
		using BorrowStringBuilder borrower = new(StringBuilderCache.Big);
		StringBuilder builder = borrower.StringBuilder;

		builder.Append(HeaderCopyright);
		builder.Append("// IWYU pragma: private, include \"").Append(HeaderFile.IncludeFilePath).Append("\"\r\n");

		string strippedName = Path.GetFileNameWithoutExtension(HeaderFile.FilePath);
		string defineName = $"{Module.ShortName.ToUpperInvariant()}_{strippedName}_generated_h".Replace('.', '_');

		builder.Append("\r\n");
		builder.Append("#ifdef ").Append(defineName).Append("\r\n");
		builder.Append("#error \"").Append(strippedName).Append(".generated.h already included, missing '#pragma once' in ").Append(strippedName).Append(".h\"\r\n");
		builder.Append("#endif\r\n");
		builder.Append("#define ").Append(defineName).Append("\r\n");
		builder.Append("\r\n");

		// Append the includes
		{
			List<string> includesToAdd = headerInfo.Headers.AddHFileIncludes(Module, HeaderFile.References.ExportTypes, []);
			builder.AppendIncludes(includesToAdd, headerInfo.IncludePath);
		}

		builder.Append("\r\n");
		builder.Append(DisableDeprecationWarnings).Append("\r\n");

		builder.AppendHFileReferences(HeaderFile.References);
		AppendExports(builder, UhtExportType.HeaderHFile, HeaderFile.References);

		builder.Append("\r\n");
		builder.Append("#undef CURRENT_FILE_ID\r\n");
		builder.Append($"#define CURRENT_FILE_ID {Linker.FileID}\r\n");

		builder.Append("\r\n");
		builder.Append(EnableDeprecationWarnings).Append("\r\n");

		if (SaveExportedHeaders)
		{
			string headerFilePath = Factory.MakePath(HeaderFile, ".generated.h");
			Factory.CommitOutput(headerFilePath, builder);
		}
		return this;
	}

	/// <summary>
	/// For a given header file, generated the .gen.cpp file
	/// </summary>
	private void GenerateHeaderCppFile()
	{
		if (HeaderFile == null)
		{
			throw new UhtIceException("Header file must be set when calling this code generator");
		}

		ref UhtTypeInfo.HeaderInfo headerInfo = ref TypeInfo.Headers[HeaderFile.HeaderFileTypeIndex];
		using BorrowStringBuilder borrower = new(StringBuilderCache.Big);
		StringBuilder builder = borrower.StringBuilder;

		builder.Append(HeaderCopyright);
		builder.Append(RequiredCPPIncludes);

		// Append the includes
		{
			builder.AppendInclude(headerInfo.IncludePath);
			List<string> includesToAdd = headerInfo.Headers.AddCppFileIncludes(TypeInfo, HeaderFile, []);
			builder.AppendIncludes(includesToAdd, null);
		}

		builder.Append("\r\n");
		builder.Append($"{DisableDeprecationWarnings}\r\n");
		builder.AppendCompiledInObjectFormatGuard(Session);

		builder.Append("\r\n");
		builder.Append($"void EmptyLinkFunctionForGeneratedCode{HeaderFile.FileNameWithoutExtension.Replace('.', '_')}() {{}}\r\n");

		builder.AppendCppFileReferences(Session, Module, headerInfo.Headers, HeaderFile.References);

		int generatedBodyStart = builder.Length;

		builder.AppendLinkingMacros(Session, HeaderFile.References.SortedReferenceModules);
		builder.AppendLine($$"""
				#define UHT_STRUCT_BASE(INIT) UE::CodeGen::ConstInit::TCompiledInObjectPtr<const FStructBaseChain>(UE::Private::AsStructBaseChain(INIT))
				""");

		// Generate the code for all the exported types
		AppendExports(builder, UhtExportType.HeaderCppFile, HeaderFile.References);

		builder.AppendLinkingMacrosUndef(Session, HeaderFile.References.SortedReferenceModules);
		builder.AppendLine($$"""
				#undef UHT_STRUCT_BASE
				""");

		if (Session.IncludeDebugOutput)
		{
			builder.Append("#if 0\r\n");
			foreach (UhtObject obj in HeaderFile.References.SortedDeclarations)
			{
				builder.Append($"\t{obj.RegisteredExternalDecl}\r\n");
			}
			builder.Append("#endif\r\n");
		}

		int generatedBodyEnd = builder.Length;

		builder.Append("\r\n");
		builder.Append(EnableDeprecationWarnings).Append("\r\n");

		{
			using UhtRentedPoolBuffer<char> borrowBuffer = builder.RentPoolBuffer();
			string cppFilePath = Factory.MakePath(HeaderFile, ".gen.cpp");
			StringView generatedBody = new(borrowBuffer.Buffer.Memory);
			if (SaveExportedHeaders)
			{
				Factory.CommitOutput(cppFilePath, generatedBody);
			}

			// Save the hash of the generated body 
			TypeInfo.Headers[HeaderFile.HeaderFileTypeIndex].BodyHash = IoHash.Compute(generatedBody.Span[generatedBodyStart..generatedBodyEnd]);
		}
	}
	#endregion

	private static string GetVniPackageName(ReadOnlySpan<char> packageName)
	{
		int slashIndex = packageName.IndexOf('/');
		if (slashIndex == -1)
		{
			throw new UhtIceException("Verse package name expects a string containing a \"/\"");
		}
		ReadOnlySpan<char> mountPointName = packageName[..slashIndex];
		ReadOnlySpan<char> cppModuleName = packageName[(slashIndex + 1)..];
		return $"{{ TEXT(\"{mountPointName}\"), TEXT(\"{cppModuleName}\") }}";
	}
}

static class UhtCodeGeneratorTypeExtensions
{
	extension(UhtType typeObj)
	{
		internal string NotifyTypeName => typeObj switch
		{
			UhtProperty property => property.SourceName,
			UhtFunction function => function.CppImplName,
			_ => throw new UhtIceException("Unexpected type in notification code generation"),
		};
	}

	extension(UhtEnum enumObj)
	{

		/// <summary>
		/// Return the name of the enum params
		/// </summary>
		internal string ParamsType => enumObj.IsVerseField ? "FVerseEnumParams" : "FEnumParams";
	}

	extension(UhtField fieldObj)
	{

		/// <summary>
		/// Returns the UE object flags used to create the field
		/// </summary>
		internal string ObjectFlags => fieldObj.IsVerseField && fieldObj is UhtEnum ? "RF_Public|RF_MarkAsNative" : "RF_Public|RF_Transient|RF_MarkAsNative";
	}

	extension(UhtStruct structObj)
	{

		/// <summary>
		/// Return the name of the struct params
		/// </summary>
		internal string ParamsType => structObj.IsVerseField ? "FVerseStructParams" : "FStructParams";
	}

	extension(UhtFunction functionObj)
	{
		/// <summary>
		/// Return the name of the function params type
		/// </summary>
		internal string ParamsType
		{
			get
			{
				switch (functionObj.FunctionType)
				{
					case UhtFunctionType.Function:
						return functionObj.IsVerseField ? "FVerseFunctionParams" : "FFunctionParams";
					case UhtFunctionType.Delegate:
						return "FDelegateFunctionParams";
					case UhtFunctionType.SparseDelegate:
						return "FSparseDelegateFunctionParams";
					default:
						throw new NotImplementedException();
				}
			}
		}

		/// <summary>
		/// Return the name of the function constructor
		/// </summary>
		internal string ConstructorName
		{
			get
			{
				switch (functionObj.FunctionType)
				{
					case UhtFunctionType.Function:
						return functionObj.IsVerseField ? "Verse::CodeGen::Private::ConstructUVerseFunction" : "UECodeGen_Private::ConstructUFunction";
					case UhtFunctionType.Delegate:
						return "UECodeGen_Private::ConstructUDelegateFunction";
					case UhtFunctionType.SparseDelegate:
						return "UECodeGen_Private::ConstructUSparseDelegateFunction";
					default:
						throw new NotImplementedException();
				}
			}
		}
	}

	extension(UhtClass classObj)
	{
		internal bool NeedFieldNotifyCodeGen =>
			!classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasCustomFieldNotify) &&
			classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasFieldNotify);

		/// <summary>
		/// Return the name of the class params
		/// </summary>
		internal string ParamsType => classObj.IsVerseField ? "FVerseClassParams" : "FClassParams";

		/// <summary>
		/// Return the type of constructor the class will have regardless of if one has been explicitly 
		/// declared or will be generated.
		/// </summary>
		internal UhtConstructorType ConstructorType
		{
			get
			{
				if (!classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasConstructor))
				{

					// Assume super class has OI constructor, this may not always be true but we should always be able to check this.
					// In any case, it will default to old behavior before we even checked this.
					bool superClassObjectInitializerConstructorDeclared = true;
					UhtClass? superClass = classObj.SuperClass;
					if (superClass != null)
					{
						if (!superClass.HeaderFile.IsNoExportTypes)
						{
							superClassObjectInitializerConstructorDeclared = superClass.ConstructorType == UhtConstructorType.ObjectInitializer;
						}
					}

					if (superClassObjectInitializerConstructorDeclared)
					{
						return UhtConstructorType.ObjectInitializer;
					}
					else
					{
						return UhtConstructorType.Default;
					}
				}
				else
				{
					if (classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasObjectInitializerConstructor))
					{
						return UhtConstructorType.ObjectInitializer;
					}
					else if (classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasDefaultConstructor))
					{
						return UhtConstructorType.Default;
					}
					else
					{
						return UhtConstructorType.ForbiddenDefault;
					}
				}
			}
		}

		internal UhtUsedDefineScopes<UhtType> GetFieldNotifyTypes()
		{
			List<UhtType> notifyTypes = [..classObj.Children.Where(x =>
				{
					if (x is UhtProperty property)
					{
						return property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.FieldNotify);
					}
					else if (x is UhtFunction function)
					{
						return function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.FieldNotify);
					}
					else
					{
						return false;
					}
				})];

			// We want properties followed by functions
			notifyTypes.SortBy(x => (x is UhtProperty ? 0 : 1) * (int)UhtDefineScope.ScopeCount + x.DefineScope);
			return new(notifyTypes);
		}

		internal UhtUsedDefineScopes<UhtProperty> GetAutoGetterSetterProperties()
		{
			UhtUsedDefineScopes<UhtProperty> properties = new(classObj.Properties.Where(
				x => x.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterSpecifiedAuto | UhtPropertyExportFlags.SetterSpecifiedAuto
				)));
			return properties;
		}

		/// <summary>
		/// A list of sparse data structs that should export accessors for this class.
		/// This list excludes anything that has already been exported by the super class.
		/// </summary>
		/// <returns>Enumeration of structs</returns>
		internal IEnumerable<UhtScriptStruct> GetSparseDataStructsToExport()
		{
			string[]? sparseDataTypes = classObj.MetaData.GetStringArray(UhtNames.SparseClassDataTypes);
			if (sparseDataTypes != null)
			{
				HashSet<string> baseSparseDataTypes = new(classObj.SuperClass?.MetaData.GetStringArray(UhtNames.SparseClassDataTypes) ?? [], StringComparer.OrdinalIgnoreCase);
				foreach (string sparseDataType in sparseDataTypes)
				{
					UhtScriptStruct? sparseScriptStruct = classObj.FindEngineType(UhtFindOptions.ScriptStruct | UhtFindOptions.NoSelf, sparseDataType) as UhtScriptStruct;
					while (sparseScriptStruct != null && !baseSparseDataTypes.Contains(sparseScriptStruct.EngineName))
					{
						yield return sparseScriptStruct;
						sparseScriptStruct = sparseScriptStruct.SuperScriptStruct;
					}
				}
			}
		}

		internal IEnumerable<UhtProperty> EnumerateReplicatedProperties(bool includeSuper)
		{
			if (includeSuper && classObj.SuperClass != null)
			{
				foreach (UhtProperty property in classObj.SuperClass.EnumerateReplicatedProperties(true))
				{
					yield return property;
				}
			}

			foreach (UhtProperty property in classObj.Properties)
			{
				if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.Net))
				{
					yield return property;
				}
			}

			// The runtime links the properties of partials after the class's own properties, ordered by partial name
			foreach (UhtPartial partial in classObj.GetModulePartials())
			{
				foreach (UhtProperty property in partial.NetProperties)
				{
					yield return property;
				}
			}
		}
	}

	extension(UhtModule module)
	{
		internal UhtCppIdentifier VniModuleStatics => new("Z_VerseRegistration_", module.Module.Name, "_Statics");

		// NOTE: This name is generated by V_CPP_MODULE_PACKAGEDESC_NAME macro
		internal UhtCppIdentifier VniPackageDesc => new("UHTAutoModule_", module.Module.Name, "_PackageDesc");

		/// <summary>
		/// Return a module's sorted header file list of all header files that or referenced or have declarations.
		/// </summary>
		/// <returns>Sorted list of the header files</returns>
		internal List<UhtHeaderFile> GetSortedHeaderFiles()
		{
			List<UhtHeaderFile> sortedHeaders = [.. module.Headers];
			sortedHeaders.Sort((lhs, rhs) => { return StringComparerUE.OrdinalIgnoreCase.Compare(lhs.FilePath, rhs.FilePath); });
			return sortedHeaders;
		}

		internal string GenerateFileID(UhtHeaderFile? headerFile) => GenerateFileID(module.Session, headerFile != null ? headerFile.FilePath : module.Module.BaseDirectory);
	}

	private static string GenerateFileID(UhtSession session, string filePath)
	{
		// Try and make a relative path to either the engine or project directory
		bool isRelative = !Path.IsPathRooted(filePath);
		(filePath, isRelative) = MakeRelativePath(filePath, isRelative, session.EngineDirectory);
		(filePath, isRelative) = MakeRelativePath(filePath, isRelative, session.ProjectDirectory);

		// Remove any leading ..\ or ../
		ReadOnlySpan<char> sourceSpan = filePath.AsSpan();
		if (isRelative)
		{
			while (sourceSpan.Length > 2 &&
				sourceSpan[0] == '.' &&
				sourceSpan[1] == '.' &&
				(sourceSpan[2] == '\\' || sourceSpan[2] == '/'))
			{
				sourceSpan = sourceSpan[3..];
			}
		}

		// Copy the remaining characters and replace anything that isn't alpha or numeric with '_'
		Span<char> destinationSpan = stackalloc char[sourceSpan.Length];
		sourceSpan.CopyTo(destinationSpan);
		for (int index = 0; index < destinationSpan.Length; ++index)
		{
			if (!UhtFCString.IsAlnum(destinationSpan[index]))
			{
				destinationSpan[index] = '_';
			}
		}

		// Format the final string
		return $"FID_{destinationSpan}";
	}

	private static (string filePath, bool isRelative) MakeRelativePath(string filePath, bool isRelative, string? possibleRoot)
	{
		if (!isRelative && possibleRoot != null)
		{
			string? directory = Path.GetDirectoryName(possibleRoot);
			if (!String.IsNullOrEmpty(directory))
			{
				filePath = Path.GetRelativePath(directory, filePath);
				isRelative = !Path.IsPathRooted(filePath);
			}
		}
		return (filePath, isRelative);
	}
}

/// <summary>
/// Helper formatting methods
/// </summary>
static class UhtCodeGeneratorStringBuilderExtensions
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

		/// <summary>
		/// Appends a structure initialization expression for a constant-initialized UObject, followed
		/// by a comma and newline for use in a larger aggregate initialization expression
		/// </summary>
		/// <param name="field"></param>
		/// <param name="linker"></param>
		/// <param name="tabs"></param>
		/// <param name="additionalObjectFlags"></param>
		/// <returns></returns>
		public StringBuilder AppendConstInitObjectParams(UhtField field, IUhtObjectLinker linker, int tabs, string? additionalObjectFlags = null)
		{
			if (field == field.Session.UClass)
			{
				builder.AppendLine($"{tabs.Tabs}UE::CodeGen::ConstInit::EClass::Class, ");
			}
			else if (field == field.Session.UObject)
			{
				builder.AppendLine($"{tabs.Tabs}UE::CodeGen::ConstInit::EObject::Object, ");
			}
			builder.Append($"{tabs.Tabs}UE::CodeGen::ConstInit::FObjectParams{{\r\n");
			builder.Append($"{(tabs + 1).Tabs}.Flags = {field.ObjectFlags}{additionalObjectFlags},\r\n");
			// Can't take a pointer to Class to initialize itself because of TNoDestroy, null class signals to take the address of Class in the constructor 
			if (field != field.EngineClass)
			{
				builder.AppendLine($"{(tabs + 1).Tabs}.Class = {linker.ConstInitSingletonRef(field.EngineClass)}, ");
			}
			UhtObject? outer = field.Outer as UhtObject;
			if (outer is UhtPartial partial)
			{
				outer = partial.OwnerClass;
			}
			builder.Append($"{(tabs + 1).Tabs}.NameUTF8 = UTF8TEXT({field.EngineName.Utf8Literal}),\r\n");
			builder.AppendLine($"{(tabs + 1).Tabs}.Outer = {linker.ConstInitSingletonRef(outer)},");
			builder.Append($"{tabs.Tabs}}},\r\n");
			return builder;
		}

		/// <summary>
		/// Append the parameter names for a function
		/// </summary>
		/// <param name="function">Function in question</param>
		/// <returns>Destination builder</returns>
		public StringBuilder AppendFunctionThunkParameterNames(UhtFunction function)
		{
			UhtFirstAppend firstAppend = new(builder);
			foreach (UhtProperty property in function.ParameterProperties.Span)
			{
				firstAppend.AppendNotFirst(",");
				bool needsGCBarrier = property.NeedsGCBarrierWhenPassedToFunction();
				if (needsGCBarrier)
				{
					builder.Append("P_ARG_GC_BARRIER(");
				}
				builder.AppendFunctionThunkParameterArg(property);
				if (needsGCBarrier)
				{
					builder.Append(')');
				}
			}
			return builder;
		}
	}
}
