// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Implementation of IActionGraphBuilder which discards all unnecessary operations
/// </summary>
internal sealed class NullActionGraphBuilder : IActionGraphBuilder
{
	private readonly ILogger Logger;
	private readonly FileHashCache? _fileHashCache;

	/// <summary>
	/// Constructor
	/// </summary>
	public NullActionGraphBuilder(ILogger InLogger, FileHashCache? fileHashCache = null)
	{
		Logger = InLogger;
		_fileHashCache = fileHashCache;
	}

	/// <inheritdoc/>
	public void AddAction(IExternalAction Action)
	{
	}

	/// <inheritdoc/>
	public void CreateIntermediateTextFile(FileItem FileItem, string Contents, bool AllowAsync = true)
	{
		if (_fileHashCache != null)
		{
			_fileHashCache.WriteFileIfChanged(FileItem, Contents, Logger, false);
		}
		else
		{
			Utils.WriteFileIfChanged(FileItem, Contents, Logger);
		}
	}

	/// <inheritdoc/>
	public void CreateIntermediateTextFile(FileItem FileItem, IEnumerable<string> ContentLines, bool AllowAsync = true)
	{
		if (_fileHashCache != null)
		{
			_fileHashCache.WriteFileIfChanged(FileItem, ContentLines, Logger, false);
		}
		else
		{
			Utils.WriteFileIfChanged(FileItem, ContentLines, Logger);
		}
	}

	/// <inheritdoc/>
	public void AddSourceDir(DirectoryItem SourceDir)
	{
	}

	/// <inheritdoc/>
	public void AddSourceFiles(DirectoryItem SourceDir, FileItem[] SourceFiles)
	{
	}

	/// <inheritdoc/>
	public void AddHeaderFiles(FileItem[] HeaderFiles)
	{
	}

	/// <inheritdoc/>
	public void AddFileToWorkingSet(FileItem File)
	{
	}

	/// <inheritdoc/>
	public void AddCandidateForWorkingSet(FileItem File)
	{
	}

	/// <inheritdoc/>
	public void AddDiagnostic(string Message)
	{
	}

	/// <inheritdoc/>
	public void SetOutputItemsForModule(string ModuleName, FileItem[] OutputItems)
	{
	}
}
