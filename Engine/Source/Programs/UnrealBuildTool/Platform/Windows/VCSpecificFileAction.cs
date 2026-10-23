// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	internal class VcSpecificFileAction : Action, ISpecificFileAction
	{
		readonly DirectoryReference _sourceDir;
		readonly DirectoryReference _outputDir;
		readonly VCCompileAction _baseAction;

		// TODO: Entire CppCompileEnvironment needs to be saved with BinaryArchiveWriter, some options may still be unused
		readonly bool _preprocessOnly;
		readonly bool _withAssembly;

		readonly Dictionary<string, List<FileItem>> _singleFiles = [];

		internal VcSpecificFileAction(DirectoryReference source, DirectoryReference output, VCCompileAction action, CppCompileEnvironment? compileEnvironment = null) : base(ActionType.Compile)
		{
			_sourceDir = source;
			_outputDir = output;
			_baseAction = action;
			_preprocessOnly = compileEnvironment?.PreprocessOnly ?? false;
			_withAssembly = compileEnvironment?.WithAssembly ?? false;
		}

		public VcSpecificFileAction(BinaryArchiveReader reader) : base(ActionType.Compile)
		{
			_sourceDir = reader.ReadCompactDirectoryReference();
			_outputDir = reader.ReadCompactDirectoryReference();
			_preprocessOnly = reader.ReadBool();
			_withAssembly = reader.ReadBool();
			_baseAction = new VCCompileAction(reader);
		}

		public new void Write(BinaryArchiveWriter writer)
		{
			writer.WriteCompactDirectoryReference(_sourceDir);
			writer.WriteCompactDirectoryReference(_outputDir);
			writer.WriteBool(_preprocessOnly);
			writer.WriteBool(_withAssembly);
			_baseAction.Write(writer);
		}

		public DirectoryReference RootDirectory => _sourceDir;

		public IExternalAction? CreateAction(FileItem sourceFile, ILogger logger)
		{
			DirectoryReference intermediateDirectory = DirectoryReference.Combine(_outputDir, "SingleFile");
			// Keep track of all specific files, so the output file can be renamed if there's a naming conflict
			string filename = sourceFile.Name;
			if (!_singleFiles.ContainsKey(sourceFile.Name))
			{
				_singleFiles[sourceFile.Name] = [];
			}
			else
			{
				filename = $"{Path.GetFileNameWithoutExtension(sourceFile.Name)}{_singleFiles[filename].Count}{Path.GetExtension(sourceFile.Name)}";
			}
			_singleFiles[sourceFile.Name].Add(sourceFile);

			if (!sourceFile.HasExtension(".cpp") && !sourceFile.HasExtension(".h"))
			{
				return null;
			}

			DirectoryReference.CreateDirectory(intermediateDirectory);
			VCCompileAction action = new(_baseAction);
			action.ArtifactMode = ArtifactMode.None;
			action.SourceFile = sourceFile;
			if (sourceFile.HasExtension(".h"))
			{
				if (_baseAction.CompilerType.IsClang())
				{
					ClangWarnings.GetHeaderDisabledWarnings(action.Arguments);
				}

				string includeFileString = sourceFile.AbsolutePath;
				if (sourceFile.Location.IsUnderDirectory(Unreal.RootDirectory))
				{
					includeFileString = sourceFile.Location.MakeRelativeTo(Unreal.EngineSourceDirectory);
				}

				List<string> generatedHeaderCppContents = UEBuildModuleCPP.GenerateHeaderCpp(sourceFile.Name, includeFileString);
				action.SourceFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{sourceFile.Name}.cpp"));
				File.WriteAllLines(action.SourceFile.FullName, generatedHeaderCppContents);
			}
			
			if (_preprocessOnly)
			{
				action.PreprocessedFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.i"));
			}
			else
			{
				action.ObjectFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.obj"));
				if (_baseAction.CompilerType.IsMSVC() && _withAssembly)
				{
					action.AssemblyFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.asm"));
				}
			}

			if (_baseAction.CompilerType.IsMSVC())
			{
				action.DependencyListFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.dep.json"));
			}
			else if (_baseAction.CompilerType.IsClang())
			{
				action.DependencyListFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.d"));
			}
			action.ResponseFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.rsp"));
			File.WriteAllLines(action.ResponseFile.FullName, action.GetCompilerArguments());
			action.Arguments.Clear();

			return action;
		}
	}

	class VcSpecificFileActionSerializer : ActionSerializerBase<VcSpecificFileAction>
	{
		/// <inheritdoc/>
		public override VcSpecificFileAction Read(BinaryArchiveReader reader)
		{
			return new VcSpecificFileAction(reader);
		}

		/// <inheritdoc/>
		public override void Write(BinaryArchiveWriter writer, VcSpecificFileAction action)
		{
			action.Write(writer);
		}
	}
}