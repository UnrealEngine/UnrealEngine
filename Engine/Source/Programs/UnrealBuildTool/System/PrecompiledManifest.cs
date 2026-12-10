// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using UnrealBuildTool.Serialization;

namespace UnrealBuildTool
{
	/// <summary>
	/// Stores information about a compiled binary or module, including the build products and intermediate folders.
	/// </summary>
	internal sealed class PrecompiledManifest
	{
		/// <summary>
		/// List of files produced by compiling the module. These are within the module output directory.
		/// </summary>
		public List<FileReference> OutputFiles { get; } = [];

		/// <summary>
		/// The MSVC toolchain version used to compile the precompiled objects.
		/// Null for non-MSVC or manifests produced before this field was added.
		/// </summary>
		public VersionNumber? ToolChainVersion { get; set; }

		/// <summary>
		/// The compiler used to compile the precompiled objects.
		/// Null on non-Microsoft platforms, or for manifests produced before this field was added.
		/// </summary>
		public WindowsCompiler? Compiler { get; set; }

		/// <summary>
		/// The version of the compiler used to compile the precompiled objects.
		/// Null on non-Microsoft platforms, or for manifests produced before this field was added.
		/// </summary>
		public VersionNumber? CompilerVersion { get; set; }

		/// <summary>
		/// Read a receipt from disk.
		/// </summary>
		/// <param name="location">Filename to read from</param>
		public static PrecompiledManifest Read(FileReference location)
		{
			DirectoryReference baseDir = location.Directory;
			
			using FileStream fs = FileReference.Open(location, FileMode.Open, FileAccess.Read, FileShare.Read);
			PrecompiledManifestWithRelativePaths payload = JsonSerializer.Deserialize(fs, UnrealBuildToolJsonSerializerContext.Default.PrecompiledManifestWithRelativePaths);

			PrecompiledManifest manifest = new();
			manifest.OutputFiles.AddRange(payload.OutputFiles.Select(x => FileReference.Combine(baseDir, x)));
			manifest.ToolChainVersion = payload.ToolChainVersion;
			if (Enum.TryParse(payload.Compiler, out WindowsCompiler compiler) && Enum.IsDefined(compiler))
			{
				manifest.Compiler = compiler;
			}
			manifest.CompilerVersion = payload.CompilerVersion;
			return manifest;
		}

		/// <summary>
		/// Write the receipt to disk if it's modified.
		/// </summary>
		/// <param name="location">Output filename</param>
		public void WriteIfModified(FileReference location)
		{
			DirectoryReference baseDir = location.Directory;
			using MemoryStream memoryStream = new();
			PrecompiledManifestWithRelativePaths payload = new([.. OutputFiles.Select(x => x.MakeRelativeTo(baseDir).Replace('\\', '/'))], ToolChainVersion, Compiler?.ToString(), CompilerVersion);
			JsonSerializer.Serialize(memoryStream, payload, UnrealBuildToolJsonSerializerContext.Default.PrecompiledManifestWithRelativePaths);

			// Cast is safe in practice, no precompiled manifest will ever be >2GB in size.
			int payloadLength = (int)memoryStream.Length;
			FileReference.WriteAllBytesIfDifferent(location, memoryStream.GetBuffer().AsSpan()[0..payloadLength]);
		}
	}

	internal readonly record struct PrecompiledManifestWithRelativePaths(
		[property: JsonRequired] ImmutableArray<string> OutputFiles,
		VersionNumber? ToolChainVersion,
		string? Compiler,
		VersionNumber? CompilerVersion
	);
}
