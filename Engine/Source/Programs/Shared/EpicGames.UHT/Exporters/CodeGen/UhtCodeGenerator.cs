// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	[UnrealHeaderTool]
	sealed class UhtCodeGenerator
	{
		[UhtExporter(Name = "CodeGen", Description = "Standard UnrealEngine code generation", Options = UhtExporterOptions.Default,
			CppFilters = new string[] { "*.generated.cpp", "*.generated.*.cpp", "*.gen.cpp", "*.gen.*.cpp" },
			HeaderFilters = new string[] { "*.generated.h" })]
		public static void CodeGenerator(IUhtExportFactory factory)
		{
			UhtCodeGenerator generator = new(factory);
			generator.Generate();
		}

		public readonly IUhtExportFactory Factory;
		public UhtSession Session => Factory.Session;

		public UhtTypeInfo TypeInfo { get; }

		private UhtCodeGenerator(IUhtExportFactory factory)
		{
			Factory = factory;
			TypeInfo = new(factory);
		}

		private void Generate()
		{
			Task[] headerTasks = new Task[Session.HeaderFileTypeCount];
			List<Task?> prereqs = [];

			// Generate the files for the header files
			foreach (UhtHeaderFile headerFile in Session.SortedHeaderFiles)
			{
				prereqs.Clear();
				foreach (UhtHeaderFile referenced in headerFile.ReferencedHeadersNoLock)
				{
					if (headerFile != referenced)
					{
						prereqs.Add(headerTasks[referenced.HeaderFileTypeIndex]);
					}
				}

				headerTasks[headerFile.HeaderFileTypeIndex] = Factory.CreateTask(prereqs,
					factory =>
					{
						UhtObjectLinker linker = new(TypeInfo, headerFile.Module, headerFile);
						new UhtHeaderCodeGeneratorHFile(linker).Generate(factory);
						new UhtHeaderCodeGeneratorCppFile(linker).Generate(factory);
					});
			}

			// Generate the files for the modules
			List<Task?> generatedModules = new(Session.Modules.Count);
			foreach (UhtModule module in Session.Modules)
			{
				bool writeHeader = false;
				prereqs.Clear();
				foreach (UhtHeaderFile headerFile in module.Headers)
				{
					prereqs.Add(headerTasks[headerFile.HeaderFileTypeIndex]);
					if (!writeHeader)
					{
						foreach (UhtType type in headerFile.Children)
						{
							if (type is UhtClass classObj)
							{
								if (classObj.ClassType != UhtClassType.NativeInterface &&
									classObj.ClassFlags.HasExactFlags(EClassFlags.Native | EClassFlags.Intrinsic, EClassFlags.Native) &&
									!classObj.ClassExportFlags.HasAllFlags(UhtClassExportFlags.NoExport))
								{
									writeHeader = true;
									break;
								}
							}
						}
					}
				}

				generatedModules.Add(Factory.CreateTask(prereqs,
					factory =>
					{
						List<UhtHeaderFile> moduleSortedHeaders = GetSortedHeaderFiles(module);
						UhtObjectLinker linker = new(TypeInfo, module);
						if (writeHeader)
						{
							new UhtPackageCodeGeneratorHFile(linker).Generate(factory, moduleSortedHeaders);
						}
						new UhtPackageCodeGeneratorCppFile(linker).Generate(factory, moduleSortedHeaders);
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

		#region Utility functions
		/// <summary>
		/// Return a module's sorted header file list of all header files that or referenced or have declarations.
		/// </summary>
		/// <param name="module">The module in question</param>
		/// <returns>Sorted list of the header files</returns>
		private static List<UhtHeaderFile> GetSortedHeaderFiles(UhtModule module)
		{
			List<UhtHeaderFile> sortedHeaders = [.. module.Headers];
			sortedHeaders.Sort((lhs, rhs) => { return StringComparerUE.OrdinalIgnoreCase.Compare(lhs.FilePath, rhs.FilePath); });
			return sortedHeaders;
		}
		#endregion
	}
}
