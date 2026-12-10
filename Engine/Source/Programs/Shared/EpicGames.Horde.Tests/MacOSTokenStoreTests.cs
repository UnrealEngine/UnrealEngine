// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.OIDC;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Horde.Tests;

/// <summary>
/// Tests for <see cref="MacOSTokenStore"/> and the keychain helper it uses.
/// </summary>
[TestClass]
public sealed class MacOSTokenStoreTests
{
	/// <summary>
	/// Exit code zero from the security tool is a success.
	/// </summary>
	[TestMethod]
	public void GetStatus_Zero_ReturnsSuccess()
	{
		Assert.AreEqual(KeychainStatus.Success, KeychainHelper.GetStatus(0));
	}

	/// <summary>
	/// The low byte of errSecItemNotFound (-25300) means the item doesn't exist.
	/// </summary>
	[TestMethod]
	public void GetStatus_ItemNotFound_ReturnsNotFound()
	{
		Assert.AreEqual(KeychainStatus.NotFound, KeychainHelper.GetStatus(-25300 & 0xFF));
	}

	/// <summary>
	/// The low byte of errSecInteractionNotAllowed (-25308) means the keychain is locked, which must not be mistaken for a missing token.
	/// </summary>
	[TestMethod]
	public void GetStatus_InteractionNotAllowed_ReturnsInteractionNotAllowed()
	{
		Assert.AreEqual(KeychainStatus.InteractionNotAllowed, KeychainHelper.GetStatus(-25308 & 0xFF));
	}

	/// <summary>
	/// Other exit codes, such as the low byte of errSecAuthFailed (-25293), have no specific meaning, so the caller treats them as errors.
	/// </summary>
	[TestMethod]
	public void GetStatus_OtherExitCode_ReturnsNull()
	{
		Assert.IsNull(KeychainHelper.GetStatus(1));
		Assert.IsNull(KeychainHelper.GetStatus(-25293 & 0xFF));
	}
}
