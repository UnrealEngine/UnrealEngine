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
		readonly bool _bPreprocessOnly;
		readonly bool _bWithAssembly;

		readonly Dictionary<string, List<FileItem>> _singleFiles = [];

		internal VcSpecificFileAction(DirectoryReference source, DirectoryReference output, VCCompileAction action, CppCompileEnvironment? compileEnvironment = null) : base(ActionType.Compile)
		{
			_sourceDir = source;
			_outputDir = output;
			_baseAction = action;
			_bPreprocessOnly = compileEnvironment?.bPreprocessOnly ?? false;
			_bWithAssembly = compileEnvironment?.bWithAssembly ?? false;
		}

		public VcSpecificFileAction(BinaryArchiveReader reader) : base(ActionType.Compile)
		{
			_sourceDir = reader.ReadCompactDirectoryReference();
			_outputDir = reader.ReadCompactDirectoryReference();
			_bPreprocessOnly = reader.ReadBool();
			_bWithAssembly = reader.ReadBool();
			_baseAction = new VCCompileAction(reader);
		}

		public new void Write(BinaryArchiveWriter writer)
		{
			writer.WriteCompactDirectoryReference(_sourceDir);
			writer.WriteCompactDirectoryReference(_outputDir);
			writer.WriteBool(_bPreprocessOnly);
			writer.WriteBool(_bWithAssembly);
			_baseAction.Write(writer);
		}

		public DirectoryReference RootDirectory => _sourceDir;

		public IExternalAction? CreateAction(FileItem SourceFile, ILogger Logger)
		{
			DirectoryReference intermediateDirectory = DirectoryReference.Combine(_outputDir, "SingleFile");
			// Keep track of all specific files, so the output file can be renamed if there's a naming conflict
			string filename = SourceFile.Name;
			if (!_singleFiles.ContainsKey(SourceFile.Name))
			{
				_singleFiles[SourceFile.Name] = [];
			}
			else
			{
				filename = $"{Path.GetFileNameWithoutExtension(SourceFile.Name)}{_singleFiles[filename].Count}{Path.GetExtension(SourceFile.Name)}";
			}
			_singleFiles[SourceFile.Name].Add(SourceFile);

			if (!SourceFile.HasExtension(".cpp") && !SourceFile.HasExtension(".h"))
			{
				return null;
			}

			DirectoryReference.CreateDirectory(intermediateDirectory);
			VCCompileAction action = new(_baseAction);
			action.ArtifactMode = ArtifactMode.None;
			action.SourceFile = SourceFile;
			if (SourceFile.HasExtension(".h"))
			{
				if (_baseAction.CompilerType.IsClang())
				{
					ClangWarnings.GetHeaderDisabledWarnings(action.Arguments);
				}

				string includeFileString = SourceFile.AbsolutePath;
				if (SourceFile.Location.IsUnderDirectory(Unreal.RootDirectory))
				{
					includeFileString = SourceFile.Location.MakeRelativeTo(Unreal.EngineSourceDirectory);
				}

				List<string> generatedHeaderCppContents = UEBuildModuleCPP.GenerateHeaderCpp(SourceFile.Name, includeFileString);
				action.SourceFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{SourceFile.Name}.cpp"));
				File.WriteAllLines(action.SourceFile.FullName, generatedHeaderCppContents);
			}
			
			if (_bPreprocessOnly)
			{
				action.PreprocessedFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.i"));
			}
			else
			{
				action.ObjectFile = FileItem.GetItemByFileReference(FileReference.Combine(intermediateDirectory, $"{filename}.obj"));
				if (_baseAction.CompilerType.IsMSVC() && _bWithAssembly)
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
		public override VcSpecificFileAction Read(BinaryArchiveReader Reader)
		{
			return new VcSpecificFileAction(Reader);
		}

		/// <inheritdoc/>
		public override void Write(BinaryArchiveWriter Writer, VcSpecificFileAction Action)
		{
			Action.Write(Writer);
		}
	}
}