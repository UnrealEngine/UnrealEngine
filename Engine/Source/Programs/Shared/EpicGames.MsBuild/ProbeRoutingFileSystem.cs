// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using Microsoft.Build.Evaluation.Context;
using Microsoft.Build.FileSystem;

namespace EpicGames.MsBuild;

/// <summary>
/// The file system of an evaluation context shared by many evaluations, so that they share what it caches, such as
/// the SDK each project resolves to. What each evaluation tests for goes to the <see cref="ProbeRecordingFileSystem"/>
/// it was started with, so that each project's build record lists only what its own evaluation tested for.
/// </summary>
internal sealed class ProbeRoutingFileSystem : MSBuildFileSystemBase
{
	/// <summary>
	/// Initializes a new instance of the <see cref="ProbeRoutingFileSystem"/> class, with an evaluation context of its
	/// own
	/// </summary>
	public ProbeRoutingFileSystem()
	{
		Context = EvaluationContext.Create(EvaluationContext.SharingPolicy.Shared, this);
	}

	/// <summary>
	/// The evaluation context to evaluate projects in, whose file system this is
	/// </summary>
	public EvaluationContext Context { get; }

	/// <summary>
	/// Runs an evaluation, recording what it tests for, including in any work it starts on other threads, to the given
	/// file system.
	/// </summary>
	/// <typeparam name="T">What the evaluation returns, such as the evaluated project</typeparam>
	/// <param name="probes">File system to record to</param>
	/// <param name="evaluate">Evaluates in <see cref="Context"/></param>
	/// <returns>What the evaluation returned</returns>
	public T Evaluate<T>(ProbeRecordingFileSystem probes, Func<EvaluationContext, T> evaluate)
	{
		ProbeRecordingFileSystem? previous = _current.Value;
		_current.Value = probes;
		try
		{
			return evaluate(Context);
		}
		finally
		{
			_current.Value = previous;
		}
	}

	/// <inheritdoc/>
	public override bool FileExists(string path) => _current.Value?.FileExists(path) ?? base.FileExists(path);

	/// <inheritdoc/>
	public override bool FileOrDirectoryExists(string path) => _current.Value?.FileOrDirectoryExists(path) ?? base.FileOrDirectoryExists(path);

	/// <summary>
	/// The file system the evaluation running on this thread, or that started this work, records to
	/// </summary>
	private readonly AsyncLocal<ProbeRecordingFileSystem?> _current = new();
}
