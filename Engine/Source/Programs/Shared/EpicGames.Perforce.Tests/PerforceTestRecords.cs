// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			AddString(bytes, text);
		}
		bytes.Add((byte)'0');
		return [.. bytes];
	}

	/// <summary>
	/// Encodes an error record the way p4 -G marshals it, with the severity and generic codes as integers rather than strings
	/// </summary>
	/// <param name="severity">Severity of the error</param>
	/// <param name="generic">Generic error code</param>
	/// <param name="data">Error message</param>
	/// <returns>The marshalled record</returns>
	public static byte[] ErrorRecord(PerforceSeverityCode severity, PerforceGenericCode generic, string data)
	{
		List<byte> bytes = [(byte)'{'];
		AddString(bytes, "code");
		AddString(bytes, "error");
		AddString(bytes, "data");
		AddString(bytes, data);
		AddString(bytes, "severity");
		AddInteger(bytes, (int)severity);
		AddString(bytes, "generic");
		AddInteger(bytes, (int)generic);
		bytes.Add((byte)'0');
		return [.. bytes];
	}

	private static void AddString(List<byte> bytes, string text)
	{
		byte[] data = Encoding.UTF8.GetBytes(text);
		bytes.Add((byte)'s');
		AddInt32(bytes, data.Length);
		bytes.AddRange(data);
	}

	private static void AddInteger(List<byte> bytes, int value)
	{
		bytes.Add((byte)'i');
		AddInt32(bytes, value);
	}

	private static void AddInt32(List<byte> bytes, int value)
	{
		byte[] encoded = new byte[4];
		BinaryPrimitives.WriteInt32LittleEndian(encoded, value);
		bytes.AddRange(encoded);
	}
}
