// Copyright Epic Games, Inc. All Rights Reserved.

using System.Buffers.Binary;
using System.Collections.Generic;
using System.Text;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// Builds the marshalled byte stream that 'p4 -G' produces
/// </summary>
static class PerforceTestRecords
{
	/// <summary>
	/// Encodes one record the way p4 -G marshals it: '{', then string key and string value fields, then '0'
	/// </summary>
	/// <param name="keyValues">Alternating field names and values</param>
	/// <returns>The marshalled record</returns>
	public static byte[] Record(params string[] keyValues)
	{
		List<byte> bytes = [(byte)'{'];
		foreach (string text in keyValues)
		{
			byte[] data = Encoding.UTF8.GetBytes(text);
			bytes.Add((byte)'s');
			byte[] length = new byte[4];
			BinaryPrimitives.WriteInt32LittleEndian(length, data.Length);
			bytes.AddRange(length);
			bytes.AddRange(data);
		}
		bytes.Add((byte)'0');
		return [.. bytes];
	}
}
