// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Linq;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	/// <summary>
	/// Construct an instance of this generator object
	/// </summary>
	/// <param name="linker">Linker object with information about code generation</param>
	internal sealed class UhtPackageCodeGeneratorCppFile(UhtObjectLinker linker) : UhtPackageCodeGenerator(linker)
	{
		private IoHash _bodiesHash = new(UInt64.MaxValue, UInt64.MaxValue, UInt32.MaxValue);
		public override UhtExportTypeMode ExportTypeMode => UhtExportTypeMode.All;

		/// <summary>
		/// For a given UE header file, generated the generated cpp file
		/// </summary>
		/// <param name="factory">Requesting factory</param>
		/// <param name="packageSortedHeaders">Sorted list of headers by name of all headers in the package</param>
		public void Generate(IUhtExportFactory factory, List<UhtHeaderFile> packageSortedHeaders)
		{
			ref UhtTypeInfo.ModuleInfo moduleInfo = ref TypeInfo.Modules[Module.ModuleIndex];

			{
				using BorrowStringBuilder borrower = new(StringBuilderCache.Big);
				StringBuilder builder = borrower.StringBuilder;

				// Collect information from all of the headers
				List<UhtField> singletons = [];
				StringBuilder declarations = new();

				foreach (UhtHeaderFile headerFile in packageSortedHeaders)
				{
					ref UhtTypeInfo.HeaderInfo headerInfo = ref TypeInfo.Headers[headerFile.HeaderFileTypeIndex];
					foreach (UhtObject obj in headerFile.References.SortedDeclarations)
					{
						declarations.Append($"\t{obj.RegisteredExternalDecl}\r\n");
					}
					singletons.AddRange(headerFile.References.Singletons);
					_bodiesHash = IoHash.Combine(_bodiesHash, headerInfo.BodyHash);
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
					return;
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
					foreach (UhtHeaderFile headerFile in packageSortedHeaders)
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

					AppendExports(builder, Module.AnonymousReferences);

					foreach (UhtPackage package in Module.Packages)
					{
						builder.AppendPackage(Linker, package, singletons, _bodiesHash, declarationsHash);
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
					string cppFilePath = factory.MakePath(Module, ".init.gen.cpp");
					factory.CommitOutput(cppFilePath, builder);
				}
			}
		}

		protected override void ExportFunction(StringBuilder builder, UhtFunction functionObj)
		{
			base.ExportFunction(builder, functionObj);
			_bodiesHash = IoHash.Combine(_bodiesHash, TypeInfo.Objects[functionObj.ObjectTypeIndex].Hash);
		}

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
}
