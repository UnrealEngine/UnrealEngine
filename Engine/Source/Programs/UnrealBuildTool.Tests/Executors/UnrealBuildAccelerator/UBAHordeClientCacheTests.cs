// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using EpicGames.Horde;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for <see cref="UBAHordeClientCache"/>.
/// </summary>
[TestClass]
public sealed class UBAHordeClientCacheTests
{
	/// <summary>
	/// Executors for later build passes get the client created for the first, so they share its login.
	/// </summary>
	[TestMethod]
	public async Task GetClient_SameSettings_ReturnsSameClientAsync()
	{
		UBAHordeClientCache cache = new();
		try
		{
			IHordeClient first = cache.GetClient(s_serverUrl, AccessToken, false, true);
			IHordeClient second = cache.GetClient(s_serverUrl, AccessToken, false, true);
			Assert.AreSame(first, second);
		}
		finally
		{
			await cache.DisposeClientsAsync();
		}
	}

	/// <summary>
	/// Each server gets its own client.
	/// </summary>
	[TestMethod]
	public async Task GetClient_DifferentServers_ReturnsDifferentClientsAsync()
	{
		UBAHordeClientCache cache = new();
		try
		{
			IHordeClient first = cache.GetClient(s_serverUrl, AccessToken, false, true);
			IHordeClient second = cache.GetClient(new Uri("http://localhost:2/"), AccessToken, false, true);
			Assert.AreNotSame(first, second);
			Assert.AreEqual(new Uri("http://localhost:2/"), second.ServerUrl);
		}
		finally
		{
			await cache.DisposeClientsAsync();
		}
	}

	/// <summary>
	/// A client isn't reused after it has been disposed.
	/// </summary>
	[TestMethod]
	public async Task DisposeClientsAsync_ThenGetClient_ReturnsNewClientAsync()
	{
		UBAHordeClientCache cache = new();
		try
		{
			IHordeClient first = cache.GetClient(s_serverUrl, AccessToken, false, true);
			await cache.DisposeClientsAsync();
			IHordeClient second = cache.GetClient(s_serverUrl, AccessToken, false, true);
			Assert.AreNotSame(first, second);
		}
		finally
		{
			await cache.DisposeClientsAsync();
		}
	}

	/// <summary>
	/// An interactive session outside SSH may open a browser to log in.
	/// </summary>
	[TestMethod]
	public void CanPromptForLogin_InteractiveSession_ReturnsTrue()
	{
		Assert.IsTrue(UBAHordeClientCache.CanPromptForLogin(false, CreateEnvironment()));
	}

	/// <summary>
	/// Nobody can complete a login on a build machine.
	/// </summary>
	[TestMethod]
	public void CanPromptForLogin_BuildMachine_ReturnsFalse()
	{
		Assert.IsFalse(UBAHordeClientCache.CanPromptForLogin(true, CreateEnvironment()));
	}

	/// <summary>
	/// SSH sessions are detected from either variable that OpenSSH sets.
	/// </summary>
	[TestMethod]
	public void CanPromptForLogin_SshSession_ReturnsFalse()
	{
		Assert.IsFalse(UBAHordeClientCache.CanPromptForLogin(false, CreateEnvironment(("SSH_CONNECTION", "10.0.0.1 50000 10.0.0.2 22"))));
		Assert.IsFalse(UBAHordeClientCache.CanPromptForLogin(false, CreateEnvironment(("SSH_CLIENT", "10.0.0.1 50000 22"))));
	}

	/// <summary>
	/// Server for the tests. Creating a client doesn't connect to it.
	/// </summary>
	private static readonly Uri s_serverUrl = new("http://localhost:1/");

	/// <summary>
	/// Access token for the tests, so creating a client never needs a login.
	/// </summary>
	private const string AccessToken = "test-token";

	/// <summary>
	/// Creates a lookup for a fixed set of environment variables.
	/// </summary>
	/// <param name="variables">Names and values of the variables that are set.</param>
	/// <returns>Function returning the value of a variable, or null if it isn't set.</returns>
	private static Func<string, string?> CreateEnvironment(params (string Name, string Value)[] variables)
	{
		Dictionary<string, string> values = [];
		foreach ((string name, string value) in variables)
		{
			values.Add(name, value);
		}
		return name => values.GetValueOrDefault(name);
	}
}
