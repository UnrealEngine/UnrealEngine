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

		public IExternalAction? CreateAction(FileItem sourceFile, ILogger logger)
		{
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(_outputDir, "SingleFile"));

			// Keep track of all specific files, so the output file can be renamed if there's a naming conflict
			string filename = $"SingleFile/{sourceFile.Name}";
			if (!_singleFiles.TryGetValue(sourceFile.Name, out List<FileItem>? value))
			{
				_singleFiles[sourceFile.Name] = [];
			}
			else
			{
				filename = $"SingleFile/{Path.GetFileNameWithoutExtension(sourceFile.Name)}{value.Count}{Path.GetExtension(sourceFile.Name)}";
			}
			_singleFiles[sourceFile.Name].Add(sourceFile);

			string dummyName = "SingleFile.cpp";
			string uniqueDummyName = filename;

			// clang-tidy actions start with the quoted source file, followed by the response file after --
			bool isClangTidy = CommandPath.GetFileNameWithoutExtension().EndsWith("clang-tidy", System.StringComparison.OrdinalIgnoreCase);
			int dummyPathStart = isClangTidy ? 1 : 2;
			int fileNameIndex = CommandArguments.IndexOf(dummyName, System.StringComparison.Ordinal);
			string dummyPath = CommandArguments.Substring(dummyPathStart, fileNameIndex + dummyName.Length - dummyPathStart);

			List<string> newRspLines = [];

			if (sourceFile.HasExtension(".h"))
			{
				ClangWarnings.GetHeaderDisabledWarnings(newRspLines);

				string includeFileString = sourceFile.AbsolutePath;
				if (sourceFile.Location.IsUnderDirectory(Unreal.RootDirectory))
				{
					includeFileString = sourceFile.Location.MakeRelativeTo(Unreal.EngineSourceDirectory);
				}

				List<string> generatedHeaderCppContents = UEBuildModuleCPP.GenerateHeaderCpp(sourceFile.Name, includeFileString);
				sourceFile = FileItem.GetItemByFileReference(FileReference.Combine(_outputDir, $"{uniqueDummyName}.cpp"));
				File.WriteAllLines(sourceFile.FullName, generatedHeaderCppContents);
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
					line = line.Replace(dummyPath, sourceFile.FullName.Replace('\\', '/'), System.StringComparison.Ordinal);
				}
				newRspLines.Add(line);
			}

			string commandArguments;
			if (isClangTidy)
			{
				// The response file name extends the source name, while the source file argument ends with its closing quote
				commandArguments = CommandArguments
					.Replace($"{dummyName}.", $"{uniqueDummyName}.", System.StringComparison.Ordinal)
					.Replace($"{dummyPath}\"", $"{sourceFile.FullName.Replace('\\', '/')}\"", System.StringComparison.Ordinal);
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
			action.StatusDescription = sourceFile.Name;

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
		public override ClangSpecificFileAction Read(BinaryArchiveReader reader)
		{
			return new ClangSpecificFileAction(reader);
		}

		/// <inheritdoc/>
		public override void Write(BinaryArchiveWriter writer, ClangSpecificFileAction action)
		{
			action.Write(writer);
		}
	}

	class ClangSpecificFileActionGraphBuilder : ForwardingActionGraphBuilder
	{
		public ClangSpecificFileActionGraphBuilder(ILogger logger) : base(new NullActionGraphBuilder(logger))
		{
		}
		public override void CreateIntermediateTextFile(FileItem location, IEnumerable<string> contentLines, bool allowAsync = true)
		{
			// The template's response file is never written; CreateAction writes one for each file from the template's ResponseFileContents
		}
	}
}
