// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// Represents a source file in UHT
	/// </summary>
	public class UhtSourceFile : IUhtMessageSite, IUhtMessageSession, IUhtMessageSource, IUhtMessageLineNumber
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

		#region IUhtMessageSite implementation
		/// <inheritdoc/>
		[JsonIgnore]
		public IUhtMessageSession MessageSession => this;

		/// <inheritdoc/>
		[JsonIgnore]
		public IUhtMessageSource? MessageSource => this;

		/// <inheritdoc/>
		[JsonIgnore]
		public IUhtMessageLineNumber? MessageLineNumber => this;
		#endregion

		#region IUhtMessageSesstion implementation
		/// <inheritdoc/>
		public void AddMessage(UhtMessage message)
		{
			Session.AddMessage(message);
		}
		#endregion

		#region IUhtMessageSource implementation
		/// <inheritdoc/>
		[JsonIgnore]
		public string MessageFilePath => FilePath;
		#endregion

		#region IUhtMessageLineNumber implementation
		[JsonIgnore]
		int IUhtMessageLineNumber.MessageLineNumber => 1;
		#endregion

		/// <summary>
		/// Construct a new instance of a source file
		/// </summary>
		/// <param name="session">The owning session</param>
		/// <param name="filePath">The full file path</param>
		public UhtSourceFile(UhtSession session, string filePath)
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
	}
}
