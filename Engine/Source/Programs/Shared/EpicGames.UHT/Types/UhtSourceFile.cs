// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// Represents a source file in UHT
	/// </summary>
	public abstract class UhtSourceFile : IUhtMessageSite
	{

		/// <summary>
		/// The session associated with the source
		/// </summary>
		[JsonIgnore]
		public UhtSession Session { get; }

		/// <summary>
		/// The full file path
		/// </summary>
		[JsonIgnore]
		public string FilePath { get; }

		/// <summary>
		/// The file name
		/// </summary>
		[JsonIgnore]
		public string FileName { get; }

		/// <summary>
		/// The contents of the source file
		/// </summary>
		[JsonIgnore]
		public StringView Data { get; internal set; } = new();

		/// <summary>
		/// Which resolve phases have already been completed
		/// </summary>
		public UhtResolvePhase CompletedResolvePhase { get; set; } = UhtResolvePhase.None;

		#region IUhtMessageSite Implementation
		/// <inheritdoc/>
		public void AddMessage(UhtMessage message) => Session.AddMessage(message);

		/// <inheritdoc/>
		[JsonIgnore]
		public string? MessageFilePath => FilePath;

		/// <inheritdoc/>
		[JsonIgnore]
		public int MessageLineNumber => 1;
		#endregion

		/// <summary>
		/// Construct a new instance of a source file
		/// </summary>
		/// <param name="session">The owning session</param>
		/// <param name="filePath">The full file path</param>
		protected UhtSourceFile(UhtSession session, string filePath)
		{
			Session = session;
			FilePath = filePath;
			FileName = Path.GetFileNameWithoutExtension(FilePath);
		}

		/// <summary>
		/// Read the contents of the source file
		/// </summary>
		public virtual void Read()
		{
			Data = Session.ReadSource(FilePath);
		}

		/// <summary>
		/// Sets the source fragment from the given string
		/// </summary>
		/// <param name="source"></param>
		public void SetSource(StringView source)
		{
			Data = source;
		}

		/// <summary>
		/// Resolve all types owned by the header
		/// </summary>
		/// <param name="resolvePhase">Phase of the resolution process</param>
		public abstract void Resolve(UhtResolvePhase resolvePhase);
	}
}
