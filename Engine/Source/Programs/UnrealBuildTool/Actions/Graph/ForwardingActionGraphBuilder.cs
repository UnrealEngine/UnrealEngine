// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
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
	readonly IActionGraphBuilder Inner;

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="Inner">Builder to pass all calls to</param>
	public ForwardingActionGraphBuilder(IActionGraphBuilder Inner)
	{
		this.Inner = Inner;
	}

	/// <inheritdoc/>
	public virtual void AddAction(IExternalAction Action)
	{
		Inner.AddAction(Action);
	}

	/// <inheritdoc/>
	public virtual void CreateIntermediateTextFile(FileItem FileItem, string Contents, bool AllowAsync = true)
	{
		Inner.CreateIntermediateTextFile(FileItem, Contents, AllowAsync);
	}

	/// <inheritdoc/>
	public virtual void CreateIntermediateTextFile(FileItem FileItem, IEnumerable<string> ContentLines, bool AllowAsync = true)
	{
		Inner.CreateIntermediateTextFile(FileItem, ContentLines, AllowAsync);
	}

	/// <inheritdoc/>
	public virtual void AddSourceDir(DirectoryItem SourceDir)
	{
		Inner.AddSourceDir(SourceDir);
	}

	/// <inheritdoc/>
	public virtual void AddSourceFiles(DirectoryItem SourceDir, FileItem[] SourceFiles)
	{
		Inner.AddSourceFiles(SourceDir, SourceFiles);
	}

	/// <inheritdoc/>
	public virtual void AddHeaderFiles(FileItem[] HeaderFiles)
	{
		Inner.AddHeaderFiles(HeaderFiles);
	}

	/// <inheritdoc/>
	public virtual void AddFileToWorkingSet(FileItem File)
	{
		Inner.AddFileToWorkingSet(File);
	}

	/// <inheritdoc/>
	public virtual void AddCandidateForWorkingSet(FileItem File)
	{
		Inner.AddCandidateForWorkingSet(File);
	}

	/// <inheritdoc/>
	public virtual void AddDiagnostic(string Message)
	{
		Inner.AddDiagnostic(Message);
	}

	/// <inheritdoc/>
	public virtual void SetOutputItemsForModule(string ModuleName, FileItem[] OutputItems)
	{
		Inner.SetOutputItemsForModule(ModuleName, OutputItems);
	}
}
