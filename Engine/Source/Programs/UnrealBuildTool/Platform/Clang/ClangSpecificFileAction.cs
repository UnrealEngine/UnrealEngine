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
		readonly IEnumerable<string> _rspLines;

		readonly Dictionary<string, List<FileItem>> _singleFiles = [];

		internal ClangSpecificFileAction(DirectoryReference source, DirectoryReference output, Action action, IEnumerable<string> contentLines) : base(action)
		{
			ProducedItems.Clear();
			DependencyListFile = null;

			_sourceDir = source;
			_outputDir = output;
			_rspLines = contentLines;
			ArtifactMode = ArtifactMode.None;
		}

		public ClangSpecificFileAction(BinaryArchiveReader reader) : base(reader)
		{
			_sourceDir = reader.ReadCompactDirectoryReference();
			_outputDir = reader.ReadCompactDirectoryReference();
			_rspLines = reader.ReadList(() => reader.ReadString())!;
		}

		public new void Write(BinaryArchiveWriter writer)
		{
			base.Write(writer);
			writer.WriteCompactDirectoryReference(_sourceDir);
			writer.WriteCompactDirectoryReference(_outputDir);
			writer.WriteList(_rspLines.ToList(), (str) => writer.WriteString(str));
		}

		public DirectoryReference RootDirectory => _sourceDir;

		public IExternalAction? CreateAction(FileItem SourceFile, ILogger Logger)
		{
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(_outputDir, "SingleFile"));

			// Keep track of all specific files, so the output file can be renamed if there's a naming conflict
			string filename = $"SingleFile/{SourceFile.Name}";
			if (!_singleFiles.ContainsKey(SourceFile.Name))
			{
				_singleFiles[SourceFile.Name] = [];
			}
			else
			{
				filename = $"SingleFile/{Path.GetFileNameWithoutExtension(SourceFile.Name)}{_singleFiles[SourceFile.Name].Count}{Path.GetExtension(SourceFile.Name)}";
			}
			_singleFiles[SourceFile.Name].Add(SourceFile);

			string dummyName = "SingleFile.cpp";
			string uniqueDummyName = filename;

			int fileNameIndex = CommandArguments.IndexOf(dummyName, System.StringComparison.Ordinal);
			string dummyPath = CommandArguments.Substring(2, fileNameIndex + dummyName.Length - 2);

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

			foreach (string l in _rspLines)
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

			int responseFileEnd = CommandArguments.StartsWith("@\"", System.StringComparison.Ordinal) ? CommandArguments.IndexOf('"', 2) : -1;
			if (responseFileEnd == -1)
			{
				throw new BuildException("Unable to find response file argument in single file compile command line '{0}'", CommandArguments);
			}
			string responseFileArgument = CommandArguments.Substring(0, responseFileEnd + 1);

			Action action = new(this);
			action.CommandArguments = responseFileArgument.Replace(dummyName, uniqueDummyName, System.StringComparison.Ordinal);
			action.DependencyListFile = null;
			action.StatusDescription = SourceFile.Name;

			// We have to add a produced item so this action is not skipped.
			// Note we on purpose use a different extension than what the compiler produce because otherwise up-to-date checker might see it as up-to-date
			// even though we want it to always be built
			FileItem producedItem = FileItem.GetItemByFileReference(FileReference.Combine(_outputDir, uniqueDummyName + ".n"));
			action.ProducedItems.Add(producedItem);

			if (_rspLines.Any(x => x.Contains(".cpp.i", System.StringComparison.Ordinal)))
			{
				FileItem preprocessedItem = FileItem.GetItemByFileReference(FileReference.Combine(_outputDir, uniqueDummyName + ".i"));
				action.ProducedItems.Add(preprocessedItem);
			}

			FileReference responseFile = RootPaths.GetLocalPath(new(action.CommandArguments.Substring(1).Trim('"')));
			File.WriteAllLines(responseFile.FullName, newRspLines);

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
			this.ContentLines = ContentLines;
		}

		public IEnumerable<string> ContentLines = [];
	}
}
