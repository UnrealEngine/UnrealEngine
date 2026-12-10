// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	public void AddAction(IExternalAction action)
	{
	}

	/// <inheritdoc/>
	public void CreateIntermediateTextFile(FileItem fileItem, string contents, bool allowAsync = true)
	{
		if (_fileHashCache != null)
		{
			// API is silly, we can discard the task because we pass `allowAsync: false`.
			_ = _fileHashCache.WriteFileIfChangedAsync(fileItem, contents, _logger, allowAsync: false);
		}
		else
		{
			Utils.WriteFileIfChanged(fileItem, contents, _logger);
		}
	}

	/// <inheritdoc/>
	public void CreateIntermediateTextFile(FileItem fileItem, IEnumerable<string> contentLines, bool allowAsync = true)
	{
		if (_fileHashCache != null)
		{
			// API is silly, we can discard the task because we pass `allowAsync: false`.
			_ = _fileHashCache.WriteFileIfChangedAsync(fileItem, contentLines, _logger, allowAsync: false);
		}
		else
		{
			Utils.WriteFileIfChanged(fileItem, contentLines, _logger);
		}
	}

	/// <inheritdoc/>
	public void AddSourceDir(DirectoryItem sourceDir)
	{
	}

	/// <inheritdoc/>
	public void AddSourceFiles(DirectoryItem sourceDir, FileItem[] sourceFiles)
	{
	}

	/// <inheritdoc/>
	public void AddSourceHashScan(DirectoryItem[] moduleDirectories, bool includeTestFiles, Dictionary<DirectoryItem, FileItem[]> directoryToSourceHashFiles)
	{
	}

	/// <inheritdoc/>
	public void AddHeaderFiles(FileItem[] headerFiles)
	{
	}

	/// <inheritdoc/>
	public void AddFileToWorkingSet(FileItem file)
	{
	}

	/// <inheritdoc/>
	public void AddCandidateForWorkingSet(FileItem file)
	{
	}

	/// <inheritdoc/>
	public void AddDiagnostic(string message)
	{
	}

	/// <inheritdoc/>
	public void SetOutputItemsForModule(string moduleName, FileItem[] outputItems)
	{
	}
}
