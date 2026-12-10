// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		// The toolchain's command line spelling of _sourceDir, which a regular compile action would extend to spell a file under it
		readonly string _sourceDirSpelling;

		internal ClangSpecificFileAction(DirectoryReference source, string sourceSpelling, DirectoryReference output, Action action) : base(action)
		{
			ProducedItems.Clear();
			DependencyListFile = null;

			_sourceDir = source;
			_sourceDirSpelling = sourceSpelling;
			_outputDir = output;
			ArtifactMode = ArtifactMode.None;
		}

		public ClangSpecificFileAction(BinaryArchiveReader reader) : base(reader)
		{
			_sourceDir = reader.ReadCompactDirectoryReference();
			_sourceDirSpelling = reader.ReadString()!;
			_outputDir = reader.ReadCompactDirectoryReference();
		}

		public new void Write(BinaryArchiveWriter writer)
		{
			base.Write(writer);
			writer.WriteCompactDirectoryReference(_sourceDir);
			writer.WriteString(_sourceDirSpelling);
			writer.WriteCompactDirectoryReference(_outputDir);
		}

		public DirectoryReference RootDirectory => _sourceDir;

		public IExternalAction? CreateAction(FileItem sourceFile, ILogger logger)
		{
			string outputSubdirectory = ISpecificFileAction.GetOutputSubdirectory(sourceFile);
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(_outputDir, outputSubdirectory));

			string dummyName = "SingleFile.cpp";
			string uniqueDummyName = $"{outputSubdirectory}/{sourceFile.Name}";

			// clang-tidy actions start with the quoted source file, followed by the response file after --
			bool isClangTidy = CommandPath.GetFileNameWithoutExtension().EndsWith("clang-tidy", System.StringComparison.OrdinalIgnoreCase);
			int dummyPathStart = isClangTidy ? 1 : 2;
			int fileNameIndex = CommandArguments.IndexOf(dummyName, System.StringComparison.Ordinal);
			string dummyPath = CommandArguments.Substring(dummyPathStart, fileNameIndex + dummyName.Length - dummyPathStart);

			List<string> newRspLines = [];

			// Spelled as a regular compile action spells it, because the AutoRTFM module defaults (.adm) file
			// only matches directories by the toolchain's spelling, such as the virtual path under UBA
			string sourcePath;
			if (sourceFile.HasExtension(".h"))
			{
				ClangWarnings.GetHeaderDisabledWarnings(newRspLines);
				sourceFile = ISpecificFileAction.WriteHeaderCpp(sourceFile, RootPaths, FileReference.Combine(_outputDir, $"{uniqueDummyName}.cpp"));
				sourcePath = string.Concat(dummyPath.AsSpan(0, dummyPath.Length - dummyName.Length), uniqueDummyName, ".cpp");
			}
			else
			{
				sourcePath = $"{_sourceDirSpelling}/{sourceFile.Location.MakeRelativeTo(_sourceDir).Replace('\\', '/')}";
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
					line = line.Replace(dummyPath, sourcePath, System.StringComparison.Ordinal);
				}
				newRspLines.Add(line);
			}

			string commandArguments;
			if (isClangTidy)
			{
				// The response file name extends the source name, while the source file argument ends with its closing quote
				commandArguments = CommandArguments
					.Replace($"{dummyName}.", $"{uniqueDummyName}.", System.StringComparison.Ordinal)
					.Replace($"{dummyPath}\"", $"{sourcePath}\"", System.StringComparison.Ordinal);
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

			// A no-write placeholder would create the .n file
			action.UBANoWriteOutputs = false;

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
