// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Implementation of IActionGraphBuilder which forwards calls to an underlying implementation, allowing derived classes to intercept certain calls
/// </summary>
class ForwardingActionGraphBuilder : IActionGraphBuilder
{
	/// <summary>
	/// The inner graph builder
	/// </summary>
	readonly IActionGraphBuilder _inner;

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="inner">Builder to pass all calls to</param>
	public ForwardingActionGraphBuilder(IActionGraphBuilder inner)
	{
		_inner = inner;
	}

	/// <inheritdoc/>
	public virtual void AddAction(IExternalAction action)
	{
		_inner.AddAction(action);
	}

	/// <inheritdoc/>
	public virtual void CreateIntermediateTextFile(FileItem fileItem, string contents, bool allowAsync = true)
	{
		_inner.CreateIntermediateTextFile(fileItem, contents, allowAsync);
	}

	/// <inheritdoc/>
	public virtual void CreateIntermediateTextFile(FileItem fileItem, IEnumerable<string> contentLines, bool allowAsync = true)
	{
		_inner.CreateIntermediateTextFile(fileItem, contentLines, allowAsync);
	}

	/// <inheritdoc/>
	public virtual void AddSourceDir(DirectoryItem sourceDir)
	{
		_inner.AddSourceDir(sourceDir);
	}

	/// <inheritdoc/>
	public virtual void AddSourceFiles(DirectoryItem sourceDir, FileItem[] sourceFiles)
	{
		_inner.AddSourceFiles(sourceDir, sourceFiles);
	}

	/// <inheritdoc/>
	public virtual void AddSourceHashScan(DirectoryItem[] moduleDirectories, bool includeTestFiles, Dictionary<DirectoryItem, FileItem[]> directoryToSourceHashFiles)
	{
		_inner.AddSourceHashScan(moduleDirectories, includeTestFiles, directoryToSourceHashFiles);
	}

	/// <inheritdoc/>
	public virtual void AddHeaderFiles(FileItem[] headerFiles)
	{
		_inner.AddHeaderFiles(headerFiles);
	}

	/// <inheritdoc/>
	public virtual void AddFileToWorkingSet(FileItem file)
	{
		_inner.AddFileToWorkingSet(file);
	}

	/// <inheritdoc/>
	public virtual void AddCandidateForWorkingSet(FileItem file)
	{
		_inner.AddCandidateForWorkingSet(file);
	}

	/// <inheritdoc/>
	public virtual void AddDiagnostic(string message)
	{
		_inner.AddDiagnostic(message);
	}

	/// <inheritdoc/>
	public virtual void SetOutputItemsForModule(string moduleName, FileItem[] outputItems)
	{
		_inner.SetOutputItemsForModule(moduleName, outputItems);
	}
}
