// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using EpicGames.Core;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// Represents a source file in UHT
	/// </summary>
	public class UhtSourceFile : IUhtMessageSite, IUhtMessageSource
	{
		private readonly UhtSimpleMessageSite _messageSite;

		/// <summary>
		/// The session associated with the source
		/// </summary>
		public UhtSession Session { get; }

		/// <summary>
		/// The full file path
		/// </summary>
		public string FilePath { get; }

		/// <summary>
		/// The file name
		/// </summary>
		public string FileName { get; }

		/// <summary>
		/// The contents of the source file
		/// </summary>
		public StringView Data { get; internal set; } = new();

		#region IUHTMessageSite implementation
		/// <inheritdoc/>
		public IUhtMessageSession MessageSession => _messageSite.MessageSession;

		/// <inheritdoc/>
		public IUhtMessageSource? MessageSource => _messageSite.MessageSource;

		/// <inheritdoc/>
		public IUhtMessageLineNumber? MessageLineNumber => null;
		#endregion

		#region IUHTMessageSource implementation
		/// <inheritdoc/>
		public string MessageFilePath => FilePath;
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
			_messageSite = new UhtSimpleMessageSite(Session, this);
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
