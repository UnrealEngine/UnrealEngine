// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// Source-generated serializer metadata for the manifest.  The reflection-based path spends
	/// a noticeable amount of serial startup time building JsonTypeInfo for the manifest graph.
	/// </summary>
	[JsonSerializable(typeof(UHTManifest))]
	internal sealed partial class UhtManifestJsonContext : JsonSerializerContext
	{
	}

	/// <summary>
	/// Represents the UHT manifest file
	/// </summary>
	public class UhtManifestFile : UhtSourceFile
	{
		/// <summary>
		/// Force the serializer metadata for the manifest to be configured.  Even source-generated
		/// contexts configure their JsonTypeInfo graph lazily on first use, which costs a
		/// noticeable amount of time on the critical path; hosts can call this on a background
		/// task during startup so the metadata is ready before the manifest is read.
		/// </summary>
		public static void WarmSerializerMetadata()
		{
			_ = UhtManifestJsonContext.Default.UHTManifest;
		}


		/// <summary>
		/// Loaded manifest from the json manifest file
		/// </summary>
		public UHTManifest? Manifest { get; set; } = null;

		/// <summary>
		/// Construct a new manifest file
		/// </summary>
		/// <param name="session">Current session</param>
		/// <param name="filePath">Path of the file</param>
		public UhtManifestFile(UhtSession session, string filePath) : base(session, filePath)
		{
		}

		/// <summary>
		/// Read the contents of the file
		/// </summary>
		public override void Read()
		{
			base.Read();
			// Span overload also avoids materializing the multi-megabyte manifest as a string
			Manifest = JsonSerializer.Deserialize(Data.Span, UhtManifestJsonContext.Default.UHTManifest);
		}
	}
}
