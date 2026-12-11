// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;

namespace EpicGames.OplogFormat
{
	// Adding a new attachment: create OplogAttachment<Name>.cs containing OplogAttachment<Name> : OplogAttachment,
	// mirroring FOplogAttachment<Name>, and add a sample of it to both tests.

	/// <summary>
	/// Base class for the schema of an attachment in a package's OplogEntry in the cooker's oplog. The C# counterpart of
	/// FOplogAttachment in the C++ OplogFormat module (Engine/Source/Developer/OplogFormat), which documents where the
	/// attachment is in the oplog and how attachments are named.
	///
	/// Each subclass mirrors the C++ class of the same name with an F prefix, which documents the attachment's schema.
	/// The two have to save and load the same schema: change them together. OplogFormatSampleTests and the C++
	/// CookOplogFormatTests.cpp check a sample of each against the same saved bytes.
	/// </summary>
	public abstract class OplogAttachment
	{
		/// <summary>The attachment's field name in the OplogEntry.</summary>
		public abstract string GetName();

		/// <summary>Write the attachment's fields into the object that writer has already begun.</summary>
		public abstract void Save(CbWriter writer);

		/// <summary>Read the attachment from its object. Returns false if any required field is missing or malformed.</summary>
		public abstract bool TryLoad(CbObject obj);

		/// <summary>Save the attachment into a standalone object.</summary>
		public CbObject SaveToObject()
		{
			CbWriter writer = new();
			writer.BeginObject();
			Save(writer);
			writer.EndObject();
			return writer.ToObject();
		}
	}
}
