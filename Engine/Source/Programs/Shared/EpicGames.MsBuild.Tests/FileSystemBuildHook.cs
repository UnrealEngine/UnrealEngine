// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Hashing;
using EpicGames.Core;

namespace EpicGames.MsBuild.Tests;

/// <summary>
/// A build hook that reads write times and hashes straight from the file system, for tests that write build records of
/// projects built outside a script module build.
/// </summary>
internal sealed class FileSystemBuildHook : ICsProjBuildHook
{
	/// <inheritdoc/>
	public IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> ValidBuildRecords { get; } = new Dictionary<FileReference, CsProjBuildRecordEntry>();

	/// <inheritdoc/>
	public IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> ReusableBuildRecords { get; } = new Dictionary<FileReference, CsProjBuildRecordEntry>();

	/// <inheritdoc/>
	public IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> InvalidBuildRecords { get; } = new Dictionary<FileReference, CsProjBuildRecordEntry>();

	/// <inheritdoc/>
	public DirectoryReference EngineDirectory => throw new NotSupportedException();

	/// <inheritdoc/>
	public DirectoryReference WritableEngineDirectory => throw new NotSupportedException();

	/// <inheritdoc/>
	public DirectoryReference DotnetDirectory => _dotnet.DotnetDirectory;

	/// <inheritdoc/>
	public FileReference DotnetPath => _dotnet.DotnetPath;

	/// <inheritdoc/>
	public DateTime GetLastWriteTime(DirectoryReference basePath, string relativeFilePath) => GetLastWriteTime(basePath.FullName, relativeFilePath);

	/// <inheritdoc/>
	public DateTime GetLastWriteTime(string basePath, string relativeFilePath) => File.GetLastWriteTime(Path.GetFullPath(relativeFilePath, basePath));

	/// <inheritdoc/>
	public ulong GetFileHash(string basePath, string relativeFilePath) => XxHash3.HashToUInt64(File.ReadAllBytes(Path.GetFullPath(relativeFilePath, basePath)));

	/// <inheritdoc/>
	public ulong? GetHostDepsFileHash(FileReference projectFile) => null;

	/// <inheritdoc/>
	public DirectoryReference GetBuildRecordDirectory(DirectoryReference basePath) => throw new NotSupportedException();

	/// <inheritdoc/>
	public void ValidateRecursively(Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords, IReadOnlyCollection<FileReference> projectPaths) => throw new NotSupportedException();

	/// <inheritdoc/>
	public void SetValidBuildRecords(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> records) => throw new NotSupportedException();

	/// <summary>
	/// The dotnet install running the tests, which MSBuild is registered from
	/// </summary>
	private readonly RunningDotnet _dotnet = new();
}
