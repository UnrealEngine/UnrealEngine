// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;
using System.Collections.Generic;

namespace EpicGames.OplogFormat
{
	/// <summary>
	/// Reads and writes the field types shared by the <see cref="OplogKey"/> and <see cref="OplogAttachment"/> schemas,
	/// in the form that the C++ CompactBinary serialization of the same types uses.
	/// </summary>
	internal static class OplogFormatUtils
	{
		/// <summary>Writes names as C++ writes a TArray of FName: an array of strings.</summary>
		public static void WriteNames(CbWriter writer, string fieldName, IEnumerable<string> names)
		{
			writer.BeginArray(fieldName);
			foreach (string name in names)
			{
				writer.WriteStringValue(name);
			}
			writer.EndArray();
		}

		/// <summary>Replaces the contents of names with the field's strings. Returns false if the field is not an array of strings.</summary>
		public static bool TryReadNames(CbField field, List<string> names)
		{
			names.Clear();
			if (!field.IsArray())
			{
				return false;
			}
			bool ok = true;
			foreach (CbField nameField in field.AsArray())
			{
				ok &= nameField.IsString();
				names.Add(nameField.AsString());
			}
			return ok;
		}
	}
}
