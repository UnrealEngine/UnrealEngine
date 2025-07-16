// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Data;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using Microsoft.Extensions.Logging;
using OpenTracing;
using OpenTracing.Util;
using UnrealBuildBase;
using UnrealBuildTool.Modes;

namespace UnrealBuildTool
{
	/// <summary>
	/// Information about a module that needs to be passed to protoc for code generation
	/// </summary>
	public class ProtoModuleInfo
	{
		/// <summary>
		/// Module name
		/// </summary>
		public required string ModuleName;

		/// <summary>
		/// Path to the module rules file
		/// </summary>
		public required FileReference ModuleRulesFile;
		
		/// <summary>
		/// Directory containing generated code
		/// </summary>
		public required DirectoryItem GeneratedCodeDirectory;
		
		/// <summary>
		/// Directory containing proto source files
		/// </summary>
		public required DirectoryReference ProtoDirectory;
		
		/// <summary>
		/// List of source files to compile
		/// </summary>
		public List<FileItem> ProtoFiles = new List<FileItem>();
		
		/// <summary>
		/// Object initializer for ProtoModuleInfo
		/// </summary>
		public ProtoModuleInfo()
		{
		}
		
		/// <summary>
		/// Load ProtoModuleInfo from a binary archive
		/// </summary>
		/// <param name="Reader"></param>
		[SetsRequiredMembers]
		public ProtoModuleInfo(BinaryArchiveReader Reader)
		{
			ModuleName = Reader.ReadString()!;
			ModuleRulesFile = Reader.ReadFileReference();
			GeneratedCodeDirectory = Reader.ReadDirectoryItem()!;
			ProtoDirectory = Reader.ReadDirectoryReference()!;
			ProtoFiles = Reader.ReadList(() => Reader.ReadFileItem()!) ?? new List<FileItem>();
		}

		/// <summary>
		/// Write ProtoModuleInfo as a binary archive
		/// </summary>
		/// <param name="Writer"></param>
		public void Write(BinaryArchiveWriter Writer)
		{
			Writer.WriteString(ModuleName);
			Writer.WriteFileReference(ModuleRulesFile);
			Writer.WriteDirectoryItem(GeneratedCodeDirectory);
			Writer.WriteDirectoryReference(ProtoDirectory);
			Writer.WriteList(ProtoFiles, x => Writer.WriteFileItem(x));
		}
	}

	class ProtocAction : Action
	{
		public ProtocAction(ProtoModuleInfo Module, FileItem ProtoFile) : base(ActionType.Compile)
		{
			DirectoryReference ProtobufIncludeDir = DirectoryReference.Combine(ProtoExecution.GetProtobufDirectory(), "include");
			DirectoryReference ProtoDir = DirectoryReference.Combine(Module.ModuleRulesFile.Directory, "Proto");

			PrerequisiteItems.Add(ProtoFile);
			string ProducedName = Path.GetRelativePath(DirectoryReference.Combine(Module.ModuleRulesFile.Directory, "Proto").ToString(), ProtoFile.FullName);
			ProducedItems.Add(FileItem.GetItemByPath(Path.ChangeExtension(ProducedName, "pb.h")));
			ProducedItems.Add(FileItem.GetItemByPath(Path.ChangeExtension(ProducedName, "pb.cc")));
			CommandPath = ProtoExecution.GetProtocPath();
			CommandArguments = $" -I {ProtobufIncludeDir}";
			CommandArguments += $" -I {ProtoDir}";
			CommandArguments += $" --cpp_out={Module.GeneratedCodeDirectory}";
		}

		public ProtocAction(BinaryArchiveReader Reader) : base(ActionType.Compile)
		{
			PrerequisiteItems = Reader.ReadSortedSet(Reader.ReadFileItem)!;
			ProducedItems = Reader.ReadSortedSet(Reader.ReadFileItem)!;
			CommandPath = Reader.ReadFileReference()!;
			CommandArguments = Reader.ReadString()!;
		}

		/// <inheritdoc/>
		public new void Write(BinaryArchiveWriter Writer)
		{
			Writer.WriteSortedSet(PrerequisiteItems, Writer.WriteFileItem);
			Writer.WriteSortedSet(ProducedItems, Writer.WriteFileItem);
			Writer.WriteFileReference(CommandPath);
			Writer.WriteString(CommandArguments);
		}
	}

	/// <summary>
	/// Serializer for <see cref="ProtocAction"/> instances
	/// </summary>
	class ProtocActionSerializer : ActionSerializerBase<ProtocAction>
	{
		/// <inheritdoc/>
		public override ProtocAction Read(BinaryArchiveReader reader)
		{
			return new(reader);
		}

		/// <inheritdoc/>
		public override void Write(BinaryArchiveWriter writer, ProtocAction action)
		{
			action.Write(writer);
		}
	}


	enum ProtocOutput
	{
		Cpp,
		GrpcCpp,
	}

	static class ProtocOutputExtension
	{
		public static string GetArgs(this ProtocOutput Output, DirectoryReference OutputLocation)
		{
			switch (Output)
			{
				case ProtocOutput.Cpp:
					return $"--cpp_out={OutputLocation}";
				case ProtocOutput.GrpcCpp:
					return $"--plugin=\"protoc-gen-grpc={ProtoExecution.GetGrpcCppPluginPath()}\" --grpc_out={OutputLocation}";
			}

			return "";
		}
	}

	class ProtoExecution
	{
		public static readonly string ProtobufVersion = "31.1";
		public static readonly string GrpcVersion = "1.72.1";

		public static void SetupProtoModules(
			IEnumerable<UEBuildModuleCPP> Modules,
			TargetMakefile Makefile,
			ILogger Logger)
		{
			foreach (UEBuildModuleCPP Module in Modules)
			{
				Makefile.ProtoModules.AddRange(SetupProtoModulesRecursively(Module));
			}
		}

		static List<ProtoModuleInfo> SetupProtoModulesRecursively(UEBuildModuleCPP Module)
		{
			List<ProtoModuleInfo> ProtoModules = new List<ProtoModuleInfo>();

			if (Module.bHasProto)
			{
				DirectoryItem GeneratedCodeDirectory = DirectoryItem.GetItemByDirectoryReference(Module.GeneratedCodeDirectoryProto!);

				ProtoModuleInfo ProtoModule = new ProtoModuleInfo
				{
					ModuleName = Module.Name,
					ModuleRulesFile = Module.Rules.File,
					GeneratedCodeDirectory = GeneratedCodeDirectory,
					ProtoDirectory = DirectoryReference.Combine(Module.Rules.File.Directory, "Proto"),
				};

				ProtoModules.Add(ProtoModule);

				// Module.GeneratedCppDirectories ??= new List<string>();
				// Module.GeneratedCppDirectories.Add(GeneratedCodeDirectory.FullName);
			}

			// if (Module.PublicDependencyModules != null)
			// {
			// 	foreach (UEBuildModuleCPP DependencyModule in Module.PublicDependencyModules.OfType<UEBuildModuleCPP>())
			// 	{
			// 		ProtoModules.AddRange(SetupProtoModulesRecursively(DependencyModule));
			// 	}
			// }

			// if (Module.PrivateDependencyModules != null)
			// {
			// 	foreach (UEBuildModuleCPP DependencyModule in Module.PrivateDependencyModules.OfType<UEBuildModuleCPP>())
			// 	{
			// 		ProtoModules.AddRange(SetupProtoModulesRecursively(DependencyModule));
			// 	}
			// }

			return ProtoModules;
		}

		public static void CreateProtocActions(TargetMakefileBuilder MakefileBuilder)
		{
			if (MakefileBuilder.Makefile.ProtoModules.Count > 0)
			{
				foreach (ProtoModuleInfo ProtoModule in MakefileBuilder.Makefile.ProtoModules)
				{
					DirectoryItem ProtoDirectory = DirectoryItem.GetItemByDirectoryReference(ProtoModule.ProtoDirectory);
					foreach (FileReference ProtoFile in DirectoryReference.EnumerateFiles(ProtoModule.ProtoDirectory, "*.proto", SearchOption.AllDirectories))
					{
						MakefileBuilder.AddAction(new ProtocAction(ProtoModule, FileItem.GetItemByFileReference(ProtoFile)));
					}
				}
			}
		}

		public static void ExecuteProtocActions(TargetMakefile Makefile, ILogger Logger)
		{
			if (Makefile.ProtoModules.Count > 0)
			{
				foreach (ProtoModuleInfo ProtoModule in Makefile.ProtoModules)
				{
					DirectoryReference.CreateDirectory(ProtoModule.GeneratedCodeDirectory.Location);
					foreach (FileReference ProtoFile in DirectoryReference.EnumerateFiles(ProtoModule.ProtoDirectory, "*.proto", SearchOption.AllDirectories))
					{
						// TODO: Compile multiple files in one exec
						ExecuteProtocAction(ProtoModule, ProtoFile, ProtocOutput.Cpp, Logger);
						// TODO: Make the check for gRPC more efficient
						if (FileReference.ReadAllText(ProtoFile).Contains("service"))
						{
							ExecuteProtocAction(ProtoModule, ProtoFile, ProtocOutput.GrpcCpp, Logger);
						}
					}
				}
			}
		}

		private static void ExecuteProtocAction(ProtoModuleInfo Module, FileReference ProtoFile, ProtocOutput Output, ILogger Logger)
		{
			DirectoryReference ProtobufIncludeDir = DirectoryReference.Combine(ProtoExecution.GetProtobufDirectory(), "include");
			DirectoryReference ProtoDir = DirectoryReference.Combine(Module.ModuleRulesFile.Directory, "Proto");

			FileReference CommandPath = ProtoExecution.GetProtocPath();
			string Args = $" -I {ProtobufIncludeDir}";
			Args += $" -I {ProtoDir}";
			Args += $" {ProtoFile}";
			Args += $" {Output.GetArgs(Module.GeneratedCodeDirectory.Location)}";

			// TODO: Hide warnings
			// TODO: Run async and parallel?
			int Result = ExternalExecution.RunExternalNativeExecutable(CommandPath, Args, Logger);
			// TODO: Handle Result
		}

		public static DirectoryReference GetProtobufDirectory()
		{
			return DirectoryReference.Combine(Unreal.EngineDirectory, "Source", "ThirdParty", "Protobuf", ProtobufVersion);
		}

		public static DirectoryReference GetGrpcDirectory()
		{
			return DirectoryReference.Combine(Unreal.EngineDirectory, "Source", "ThirdParty", "gRPC", GrpcVersion);
		}

		public static FileReference GetProtocPath()
		{
			// TODO: Support other platforms
			string PlatformDir = "Win64";
			string ArchDir = "x64";
			string ExecutableName = "protoc.exe";

			return FileReference.Combine(GetProtobufDirectory(), "bin", PlatformDir, ArchDir, "Release", ExecutableName);
		}

		public static FileReference GetGrpcCppPluginPath()
		{
			// TODO: Support other platforms
			string PlatformDir = "Win64";
			string ArchDir = "x64";
			string ExecutableName = "grpc_cpp_plugin.exe";

			DirectoryReference GrpcDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Source", "ThirdParty", "gRPC", GrpcVersion);
			return FileReference.Combine(GrpcDirectory, "bin", PlatformDir, ArchDir, "Release", ExecutableName);
		}
	}
}
