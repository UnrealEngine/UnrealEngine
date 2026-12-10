// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers.Binary;
using System.Text;

namespace HordeServer.Tests.Perforce;

/// <summary>
/// Builds command output in the marshalled record format produced by 'p4 -G'. Lengths and integers are little-endian, as p4 writes them.
/// </summary>
static class MarshalledRecords
{
	/// <summary>
	/// Builds a record whose values are all strings
	/// </summary>
	public static byte[] Create(params (string Key, string Value)[] fields)
	{
		List<byte> data = new List<byte> { (byte)'{' };
		foreach ((string key, string value) in fields)
		{
			AddString(data, key);
			AddString(data, value);
		}
		data.Add((byte)'0');
		return data.ToArray();
	}

	/// <summary>
	/// Appends a string, used for keys and string values
	/// </summary>
	public static void AddString(List<byte> data, string text)
	{
		byte[] bytes = Encoding.UTF8.GetBytes(text);
		data.Add((byte)'s');
		AddInt32(data, bytes.Length);
		data.AddRange(bytes);
	}

	/// <summary>
	/// Appends an integer value
	/// </summary>
	public static void AddInteger(List<byte> data, int value)
	{
		data.Add((byte)'i');
		AddInt32(data, value);
	}

	static void AddInt32(List<byte> data, int value)
	{
		byte[] bytes = new byte[4];
		BinaryPrimitives.WriteInt32LittleEndian(bytes, value);
		data.AddRange(bytes);
	}
}
