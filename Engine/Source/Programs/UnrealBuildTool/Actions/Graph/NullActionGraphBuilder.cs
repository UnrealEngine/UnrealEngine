// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Implementation of IActionGraphBuilder which discards all unnecessary operations
/// </summary>
internal sealed class NullActionGraphBuilder : IActionGraphBuilder
{
	private readonly ILogger _logger;
	private readonly FileHashCache? _fileHashCache;

	/// <summary>
	/// Constructor
	/// </summary>
	public NullActionGraphBuilder(ILogger inLogger, FileHashCache? fileHashCache = null)
	{
		_logger = inLogger;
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
			// API is silly, we can discard the task because we pass `allowAsync: false`.
			_ = _fileHashCache.WriteFileIfChangedAsync(FileItem, Contents, _logger, allowAsync: false);
		}
		else
		{
			Utils.WriteFileIfChanged(FileItem, Contents, _logger);
		}
	}

	/// <inheritdoc/>
	public void CreateIntermediateTextFile(FileItem FileItem, IEnumerable<string> ContentLines, bool AllowAsync = true)
	{
		if (_fileHashCache != null)
		{
			// API is silly, we can discard the task because we pass `allowAsync: false`.
			_ = _fileHashCache.WriteFileIfChangedAsync(FileItem, ContentLines, _logger, allowAsync: false);
		}
		else
		{
			Utils.WriteFileIfChanged(FileItem, ContentLines, _logger);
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
