// Copyright Epic Games, Inc. All Rights Reserved.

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
	public virtual void AddAction(IExternalAction Action)
	{
		_inner.AddAction(Action);
	}

	/// <inheritdoc/>
	public virtual void CreateIntermediateTextFile(FileItem FileItem, string Contents, bool AllowAsync = true)
	{
		_inner.CreateIntermediateTextFile(FileItem, Contents, AllowAsync);
	}

	/// <inheritdoc/>
	public virtual void CreateIntermediateTextFile(FileItem FileItem, IEnumerable<string> ContentLines, bool AllowAsync = true)
	{
		_inner.CreateIntermediateTextFile(FileItem, ContentLines, AllowAsync);
	}

	/// <inheritdoc/>
	public virtual void AddSourceDir(DirectoryItem SourceDir)
	{
		_inner.AddSourceDir(SourceDir);
	}

	/// <inheritdoc/>
	public virtual void AddSourceFiles(DirectoryItem SourceDir, FileItem[] SourceFiles)
	{
		_inner.AddSourceFiles(SourceDir, SourceFiles);
	}

	/// <inheritdoc/>
	public virtual void AddHeaderFiles(FileItem[] HeaderFiles)
	{
		_inner.AddHeaderFiles(HeaderFiles);
	}

	/// <inheritdoc/>
	public virtual void AddFileToWorkingSet(FileItem File)
	{
		_inner.AddFileToWorkingSet(File);
	}

	/// <inheritdoc/>
	public virtual void AddCandidateForWorkingSet(FileItem File)
	{
		_inner.AddCandidateForWorkingSet(File);
	}

	/// <inheritdoc/>
	public virtual void AddDiagnostic(string Message)
	{
		_inner.AddDiagnostic(Message);
	}

	/// <inheritdoc/>
	public virtual void SetOutputItemsForModule(string ModuleName, FileItem[] OutputItems)
	{
		_inner.SetOutputItemsForModule(ModuleName, OutputItems);
	}
}
