// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;

namespace EpicGames.OplogFormat
{
	// Adding a new key: create OplogKey<Name>.cs containing OplogKey<Name> : OplogKey, mirroring FOplogKey<Name>, and add
	// a sample of it to both tests.

	/// <summary>
	/// Base class for the schema of a key in the cooker's oplog: an oplog element that holds data for the entire cook
	/// rather than for one package. The C# counterpart of FOplogKey in the C++ OplogFormat module
	/// (Engine/Source/Developer/OplogFormat), which documents where the key is in the oplog and how keys are named.
	///
	/// Each subclass mirrors the C++ class of the same name with an F prefix, which documents the key's schema. The two
	/// have to save and load the same schema: change them together. OplogFormatSampleTests and the C++
	/// CookOplogFormatTests.cpp check a sample of each against the same saved bytes.
	/// </summary>
	public abstract class OplogKey
	{
		/// <summary>The value of the OplogEntry's "key" field.</summary>
		public abstract string GetName();

		/// <summary>Write the key's fields into the object that writer has already begun.</summary>
		public abstract void Save(CbWriter writer);

		/// <summary>Read the key from its object. Returns false if any required field is missing or malformed.</summary>
		public abstract bool TryLoad(CbObject obj);

		/// <summary>Save the key into a standalone object.</summary>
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
