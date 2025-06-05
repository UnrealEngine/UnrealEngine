// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Text;
using EpicGames.Horde.Compute;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Horde.Tests.Compute;

[TestClass]
public class UbaCryptoTests
{
	private readonly byte[] _key = [0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF, 0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10];
	
	private const string Decrypted1 = "This is 15 char";
	private const string Encrypted1 = "54 68 69 73 20 69 73 20 31 35 20 63 68 61 72";
	private const string Decrypted2 = "This is 16 chars";
	private const string Encrypted2 = "B6 72 E4 F2 3B 6F 86 05 2A BC AA B3 69 30 39 42";
	private const string Decrypted3 = "This is 17 chars!";
	private const string Encrypted3 = "81 98 1C 37 C8 48 09 25 6A 0D C2 24 E7 82 71 9D 21";
	
	[TestMethod]
	[DataRow(Decrypted1, Encrypted1)]
	[DataRow(Decrypted2, Encrypted2)]
	[DataRow(Decrypted3, Encrypted3)]
	public void Encrypt(string data, string expected)
	{
		using UbaCrypto crypto = new(_key);
		byte[] actual = crypto.Encrypt(Encoding.UTF8.GetBytes(data));
		Assert.AreEqual(expected.Replace(" ", "", StringComparison.Ordinal), Convert.ToHexString(actual));
	}
	
	[TestMethod]
	[DataRow(Encrypted1, Decrypted1)]
	[DataRow(Encrypted2, Decrypted2)]
	[DataRow(Encrypted3, Decrypted3)]
	public void Decrypt(string encryptedHexString, string expected)
	{
		byte[] encryptedData = Convert.FromHexString(encryptedHexString.Replace(" ", "", StringComparison.Ordinal));
		using UbaCrypto crypto = new(_key);
		byte[] actual = crypto.Decrypt(encryptedData);
		Assert.AreEqual(expected, Encoding.UTF8.GetString(actual));
	}
}

