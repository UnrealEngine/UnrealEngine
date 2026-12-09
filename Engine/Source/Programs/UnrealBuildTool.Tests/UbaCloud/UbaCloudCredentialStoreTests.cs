// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>How UBA Cloud keeps pasted keys: size limits, encodings and hosts without a keychain. No network, no keychain.</summary>
[TestClass]
public sealed class UbaCloudCredentialStoreTests
{
	/// <summary>A whole GCP key file is too large for one Windows credential; its compact form fits and still signs tokens.</summary>
	[TestMethod]
	public void CompactGcpKeyFitsOneWindowsCredential()
	{
		using RSA rsa = RSA.Create(2048);
		string json = JsonSerializer.Serialize(new Dictionary<string, string>
		{
			["type"] = "service_account",
			["project_id"] = "my-studio-builds",
			["private_key_id"] = new string('0', 40),
			["private_key"] = rsa.ExportPkcs8PrivateKeyPem(),
			["client_email"] = "uba-cloud@my-studio-builds.iam.gserviceaccount.com",
			["client_id"] = new string('1', 21),
			["auth_uri"] = "https://accounts.google.com/o/oauth2/auth",
			["token_uri"] = "https://oauth2.googleapis.com/token",
			["auth_provider_x509_cert_url"] = "https://www.googleapis.com/oauth2/v1/certs",
			["client_x509_cert_url"] = "https://www.googleapis.com/robot/v1/metadata/x509/uba-cloud%40my-studio-builds.iam.gserviceaccount.com",
			["universe_domain"] = "googleapis.com",
		});
		Assert.IsTrue(Encoding.Unicode.GetByteCount(json) > UbaCloudCredentials.WindowsMaxBlobBytes);

		string? compact = UbaCloudCredentials.CompactGcpKey(json);
		Assert.IsNotNull(compact);
		Assert.IsTrue(Encoding.UTF8.GetByteCount(compact) <= UbaCloudCredentials.WindowsMaxBlobBytes);
		Assert.AreEqual("uba-cloud@my-studio-builds.iam.gserviceaccount.com", UbaCloudGcpAuth.ClientEmail(compact));

		string[] parts = UbaCloudGcpAuth.JwtAssertion(compact, DateTimeOffset.FromUnixTimeSeconds(1_800_000_000)).Split('.');
		Assert.AreEqual(3, parts.Length);
		Assert.IsTrue(rsa.VerifyData(Encoding.ASCII.GetBytes($"{parts[0]}.{parts[1]}"), FromBase64Url(parts[2]), HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1));
	}

	/// <summary>A key file whose client_email or private_key is missing or not a string is refused, not a crash.</summary>
	[TestMethod]
	public void CompactGcpKeyRefusesMalformedKeys()
	{
		Assert.IsNull(UbaCloudCredentials.CompactGcpKey("{\"client_email\":\"a@b\",\"private_key\":42}"));
		Assert.IsNull(UbaCloudCredentials.CompactGcpKey("{\"client_email\":\"a@b\"}"));
		Assert.IsNull(UbaCloudCredentials.CompactGcpKey("not json"));
	}

	/// <summary>Stored secrets read back from UTF-8 (now written) and from UTF-16 (written by earlier builds).</summary>
	[TestMethod]
	public void WindowsBlobsDecodeFromBothEncodings()
	{
		string sample = string.Join("-", "uba", "cloud", "unit", "test", "sample");
		Assert.AreEqual(sample, UbaCloudCredentials.DecodeWindowsBlob(Encoding.UTF8.GetBytes(sample)));
		Assert.AreEqual(sample, UbaCloudCredentials.DecodeWindowsBlob(Encoding.Unicode.GetBytes(sample)));
	}

	/// <summary>-StoreKey stops with an error where the credential store keeps nothing after UBT exits.</summary>
	[TestMethod]
	public void StoreKeyRefusedWithoutPersistentStore()
	{
		Assert.IsTrue(UbaCloudMode.IsStoreKeyUnsupported(new UbaCloudMemoryCredentialStore(), NullLogger.Instance));
	}

	/// <summary>Decodes base64url without padding.</summary>
	/// <param name="text">The base64url text</param>
	/// <returns>The bytes</returns>
	static byte[] FromBase64Url(string text) => Convert.FromBase64String(text.Replace('-', '+').Replace('_', '/') + new string('=', (4 - (text.Length % 4)) % 4));
}
