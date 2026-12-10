// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the source file hashes behind module source hashes
/// </summary>
[TestClass]
public class WriteMetadataModeTests
{
	/// <summary>
	/// Hashes a string's UTF-8 bytes like a source file
	/// </summary>
	/// <param name="text">The file contents</param>
	/// <returns>The hash</returns>
	private static IoHash Hash(string text) => WriteMetadataMode.ComputeSourceFileHash(Encoding.UTF8.GetBytes(text));

	/// <summary>
	/// Checks that a file hashes the same with Windows and Unix line endings, including a line ending at the end of the file
	/// </summary>
	[TestMethod]
	public void TestLineEndingsDoNotChangeHash()
	{
		Assert.AreEqual(Hash("int A;\nint B;\n"), Hash("int A;\r\nint B;\r\n"));
		Assert.AreEqual(Hash("int A;\nint B;"), Hash("int A;\r\nint B;"));
		Assert.AreEqual(Hash("\n\n"), Hash("\r\n\r\n"));
	}

	/// <summary>
	/// Checks that a file without carriage returns hashes like its raw contents, so LF files keep the hash they had before line endings were normalized
	/// </summary>
	[TestMethod]
	public void TestLfFileHashesRawContents()
	{
		byte[] data = Encoding.UTF8.GetBytes("int A;\nint B;\n");
		Assert.AreEqual(IoHash.Compute(data), WriteMetadataMode.ComputeSourceFileHash(data));
	}

	/// <summary>
	/// Checks that a UTF-16 file hashes the same with Windows and Unix line endings, and that a CR and LF from adjacent code units are not a line ending
	/// </summary>
	[TestMethod]
	public void TestUtf16LineEndingsDoNotChangeHash()
	{
		foreach (Encoding encoding in new[] { Encoding.Unicode, Encoding.BigEndianUnicode })
		{
			IoHash Hash16(string text) => WriteMetadataMode.ComputeSourceFileHash([.. encoding.GetPreamble(), .. encoding.GetBytes(text)]);
			Assert.AreEqual(Hash16("A\nB\n"), Hash16("A\r\nB\r\n"));
			Assert.AreNotEqual(Hash16("A\n"), Hash16("A\r\r\n"));
		}

		// U+0D00 and U+0A00 in UTF-16LE contain the bytes of a CRLF across the code unit boundary
		byte[] straddling = [0xFF, 0xFE, 0x00, 0x0D, 0x0A, 0x00];
		Assert.AreEqual(IoHash.Compute(straddling), WriteMetadataMode.ComputeSourceFileHash(straddling));
	}

	/// <summary>
	/// Checks that carriage returns outside a CRLF pair, and content changes, still change the hash
	/// </summary>
	[TestMethod]
	public void TestOtherChangesChangeHash()
	{
		Assert.AreNotEqual(Hash("int A;\nint B;\n"), Hash("int A;\rint B;\r"));
		Assert.AreNotEqual(Hash("int A;\n"), Hash("int A;\r\r\n"));
		Assert.AreNotEqual(Hash("int A;\n"), Hash("int B;\n"));
	}
}
