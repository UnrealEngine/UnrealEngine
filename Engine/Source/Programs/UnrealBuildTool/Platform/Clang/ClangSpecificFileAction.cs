// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Single
	/// </summary>
	internal class ClangSpecificFileAction : Action, ISpecificFileAction
	{
		readonly DirectoryReference _sourceDir;
		readonly DirectoryReference _outputDir;

		readonly Dictionary<string, List<FileItem>> _singleFiles = [];

		internal ClangSpecificFileAction(DirectoryReference source, DirectoryReference output, Action action) : base(action)
		{
			ProducedItems.Clear();
			DependencyListFile = null;

			_sourceDir = source;
			_outputDir = output;
			ArtifactMode = ArtifactMode.None;
		}

		public ClangSpecificFileAction(BinaryArchiveReader reader) : base(reader)
		{
			_sourceDir = reader.ReadCompactDirectoryReference();
			_outputDir = reader.ReadCompactDirectoryReference();
		}

		public new void Write(BinaryArchiveWriter writer)
		{
			base.Write(writer);
			writer.WriteCompactDirectoryReference(_sourceDir);
			writer.WriteCompactDirectoryReference(_outputDir);
		}

		public DirectoryReference RootDirectory => _sourceDir;

		public IExternalAction? CreateAction(FileItem SourceFile, ILogger Logger)
		{
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(_outputDir, "SingleFile"));

			// Keep track of all specific files, so the output file can be renamed if there's a naming conflict
			string filename = $"SingleFile/{SourceFile.Name}";
			if (!_singleFiles.TryGetValue(SourceFile.Name, out List<FileItem>? value))
			{
				_singleFiles[SourceFile.Name] = [];
			}
			else
			{
				filename = $"SingleFile/{Path.GetFileNameWithoutExtension(SourceFile.Name)}{value.Count}{Path.GetExtension(SourceFile.Name)}";
			}
			_singleFiles[SourceFile.Name].Add(SourceFile);

			string dummyName = "SingleFile.cpp";
			string uniqueDummyName = filename;

			// clang-tidy actions start with the quoted source file, followed by the response file after --
			bool isClangTidy = CommandPath.GetFileNameWithoutExtension().EndsWith("clang-tidy", System.StringComparison.OrdinalIgnoreCase);
			int dummyPathStart = isClangTidy ? 1 : 2;
			int fileNameIndex = CommandArguments.IndexOf(dummyName, System.StringComparison.Ordinal);
			string dummyPath = CommandArguments.Substring(dummyPathStart, fileNameIndex + dummyName.Length - dummyPathStart);

			List<string> newRspLines = [];

			if (SourceFile.HasExtension(".h"))
			{
				ClangWarnings.GetHeaderDisabledWarnings(newRspLines);

				string includeFileString = SourceFile.AbsolutePath;
				if (SourceFile.Location.IsUnderDirectory(Unreal.RootDirectory))
				{
					includeFileString = SourceFile.Location.MakeRelativeTo(Unreal.EngineSourceDirectory);
				}

				List<string> generatedHeaderCppContents = UEBuildModuleCPP.GenerateHeaderCpp(SourceFile.Name, includeFileString);
				SourceFile = FileItem.GetItemByFileReference(FileReference.Combine(_outputDir, $"{uniqueDummyName}.cpp"));
				File.WriteAllLines(SourceFile.FullName, generatedHeaderCppContents);
			}

			foreach (string l in ResponseFileContents)
			{
				string line = l;
				if (line.Contains(".cpp.bc", System.StringComparison.Ordinal) ||
					line.Contains(".cpp.d", System.StringComparison.Ordinal) ||
					line.Contains(".cpp.i", System.StringComparison.Ordinal) ||
					line.Contains(".cpp.json", System.StringComparison.Ordinal) ||
					line.Contains(".cpp.o", System.StringComparison.Ordinal))
				{
					line = line.Replace("SingleFile.cpp", uniqueDummyName, System.StringComparison.Ordinal);
				}
				else
				{
					line = line.Replace(dummyPath, SourceFile.FullName.Replace('\\', '/'), System.StringComparison.Ordinal);
				}
				newRspLines.Add(line);
			}

			string commandArguments;
			if (isClangTidy)
			{
				// The response file name extends the source name, while the source file argument ends with its closing quote
				commandArguments = CommandArguments
					.Replace($"{dummyName}.", $"{uniqueDummyName}.", System.StringComparison.Ordinal)
					.Replace($"{dummyPath}\"", $"{SourceFile.FullName.Replace('\\', '/')}\"", System.StringComparison.Ordinal);
			}
			else
			{
				int responseFileEnd = CommandArguments.StartsWith("@\"", System.StringComparison.Ordinal) ? CommandArguments.IndexOf('"', 2) : -1;
				if (responseFileEnd == -1)
				{
					throw new BuildException("Unable to find response file argument in single file compile command line '{0}'", CommandArguments);
				}
				commandArguments = CommandArguments.Substring(0, responseFileEnd + 1).Replace(dummyName, uniqueDummyName, System.StringComparison.Ordinal);
			}

			Action action = new(this);
			action.CommandArguments = commandArguments;
			action.DependencyListFile = null;
			action.StatusDescription = SourceFile.Name;

			// We have to add a produced item so this action is not skipped.
			// Note we on purpose use a different extension than what the compiler produce because otherwise up-to-date checker might see it as up-to-date
			// even though we want it to always be built
			FileItem producedItem = FileItem.GetItemByFileReference(FileReference.Combine(_outputDir, uniqueDummyName + ".n"));
			action.ProducedItems.Add(producedItem);

			if (ResponseFileContents.Any(x => x.Contains(".cpp.i", System.StringComparison.Ordinal)))
			{
				FileItem preprocessedItem = FileItem.GetItemByFileReference(FileReference.Combine(_outputDir, uniqueDummyName + ".i"));
				action.ProducedItems.Add(preprocessedItem);
			}

			int responseFileStart = commandArguments.IndexOf("@\"", System.StringComparison.Ordinal);
			if (responseFileStart != -1)
			{
				int responseFilePathEnd = commandArguments.IndexOf('"', responseFileStart + 2);
				FileReference responseFile = RootPaths.GetLocalPath(new(commandArguments[(responseFileStart + 2)..responseFilePathEnd]));
				File.WriteAllLines(responseFile.FullName, newRspLines);
			}

			return action;
		}
	}

	class ClangSpecificFileActionSerializer : ActionSerializerBase<ClangSpecificFileAction>
	{
		/// <inheritdoc/>
		public override ClangSpecificFileAction Read(BinaryArchiveReader Reader)
		{
			return new ClangSpecificFileAction(Reader);
		}

		/// <inheritdoc/>
		public override void Write(BinaryArchiveWriter Writer, ClangSpecificFileAction Action)
		{
			Action.Write(Writer);
		}
	}

	class ClangSpecificFileActionGraphBuilder : ForwardingActionGraphBuilder
	{
		public ClangSpecificFileActionGraphBuilder(ILogger logger) : base(new NullActionGraphBuilder(logger))
		{
		}
		public override void CreateIntermediateTextFile(FileItem Location, IEnumerable<string> ContentLines, bool AllowAsync = true)
		{
			// The template's response file is never written; CreateAction writes one for each file from the template's ResponseFileContents
		}
	}
}
