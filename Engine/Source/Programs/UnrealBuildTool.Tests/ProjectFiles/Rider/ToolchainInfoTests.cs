// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the toolchain definitions and undefinitions of the Rider toolchain information
/// </summary>
[TestClass]
public class ToolchainInfoTests
{
	private const string AlphaDefinition = "ALPHA=1";
	private const string BetaName = "BETA";
	private const string DefinitionsKey = "Definitions";
	private const string UndefinitionsKey = "Undefinitions";

	/// <summary>
	/// Checks that all fields of an object with the definition ALPHA=1 and the undefinition BETA hold both lists
	/// </summary>
	[TestMethod]
	public void WriteAllFieldsWritesDefinitionsAlphaEquals1AndUndefinitionsBeta()
	{
		ToolchainInfo info = Create([AlphaDefinition], [BetaName]);

		JsonElement json = Write(writer => info.WriteAllFields(writer, new TestLogger()));

		List<string> expectedDefinitions = [AlphaDefinition];
		CollectionAssert.AreEqual(expectedDefinitions, GetStrings(json, DefinitionsKey));
		List<string> expectedUndefinitions = [BetaName];
		CollectionAssert.AreEqual(expectedUndefinitions, GetStrings(json, UndefinitionsKey));
	}

	/// <summary>
	/// Checks that all fields of an object with empty lists hold neither key
	/// </summary>
	[TestMethod]
	public void WriteAllFieldsWritesNoDefinitionsOrUndefinitionsForEmptyLists()
	{
		ToolchainInfo info = Create([], []);

		JsonElement json = Write(writer => info.WriteAllFields(writer, new TestLogger()));

		Assert.IsFalse(json.TryGetProperty(DefinitionsKey, out _));
		Assert.IsFalse(json.TryGetProperty(UndefinitionsKey, out _));
	}

	/// <summary>
	/// Checks that the diff of a module without definitions against a root with ALPHA=1 writes an empty definition list, and no undefinitions when both have none
	/// </summary>
	[TestMethod]
	public void WriteDiffWritesEmptyDefinitionsAndNoUndefinitionsForAModuleWithNoneAgainstARootWithAlphaEquals1()
	{
		ToolchainInfo root = Create([AlphaDefinition], []);
		ToolchainInfo module = Create([], []);

		JsonElement json = Write(writer => module.WriteDiff(root, writer, new TestLogger()));

		Assert.AreEqual(0, GetStrings(json, DefinitionsKey).Length);
		Assert.IsFalse(json.TryGetProperty(UndefinitionsKey, out _));
	}

	/// <summary>
	/// Checks that the diff of a module and a root that both have ALPHA=1 in their own lists writes no definitions
	/// </summary>
	[TestMethod]
	public void WriteDiffWritesNoDefinitionsForAModuleAndARootThatBothHaveAlphaEquals1()
	{
		ToolchainInfo root = Create([AlphaDefinition], []);
		ToolchainInfo module = Create([AlphaDefinition], []);

		JsonElement json = Write(writer => module.WriteDiff(root, writer, new TestLogger()));

		Assert.IsFalse(json.TryGetProperty(DefinitionsKey, out _));
	}

	/// <summary>
	/// Checks that two objects with ALPHA=1 in two new lists are equal
	/// </summary>
	[TestMethod]
	public void EqualsIsTrueForDefinitionsAlphaEquals1InTwoNewLists()
	{
		ToolchainInfo first = Create([AlphaDefinition], []);
		ToolchainInfo second = Create([AlphaDefinition], []);

		Assert.IsTrue(first.Equals(second));
	}

	/// <summary>
	/// Checks that two objects with the undefinition BETA in two new lists are equal
	/// </summary>
	[TestMethod]
	public void EqualsIsTrueForUndefinitionsBetaInTwoNewLists()
	{
		ToolchainInfo first = Create([], [BetaName]);
		ToolchainInfo second = Create([], [BetaName]);

		Assert.IsTrue(first.Equals(second));
	}

	/// <summary>
	/// Checks that the definitions ALPHA=1, BETA and the definitions BETA, ALPHA=1 make two objects unequal
	/// </summary>
	[TestMethod]
	public void EqualsIsFalseForDefinitionsAlphaBetaAgainstBetaAlpha()
	{
		ToolchainInfo first = Create([AlphaDefinition, BetaName], []);
		ToolchainInfo second = Create([BetaName, AlphaDefinition], []);

		Assert.IsFalse(first.Equals(second));
	}

	/// <summary>
	/// Creates toolchain information with a supported C++ standard and new definition and undefinition lists
	/// </summary>
	/// <param name="definitions">The definitions</param>
	/// <param name="undefinitions">The undefinitions</param>
	/// <returns>The toolchain information</returns>
	private static ToolchainInfo Create(string[] definitions, string[] undefinitions)
	{
		return new() { CppStandard = CppStandardVersion.Cpp20, Definitions = [.. definitions], Undefinitions = [.. undefinitions] };
	}

	/// <summary>
	/// Writes fields inside a JSON object and parses the text
	/// </summary>
	/// <param name="write">Writes the fields</param>
	/// <returns>The parsed object</returns>
	private static JsonElement Write(Action<JsonWriter> write)
	{
		using StringWriter text = new();
		using (JsonWriter writer = new(text, leaveOpen: true))
		{
			writer.WriteObjectStart();
			write(writer);
			writer.WriteObjectEnd();
		}
		using JsonDocument document = JsonDocument.Parse(text.ToString());
		return document.RootElement.Clone();
	}

	/// <summary>
	/// Gets the strings of an array field, and fails when the field is missing
	/// </summary>
	/// <param name="json">The object</param>
	/// <param name="key">The key of the field</param>
	/// <returns>The strings in order</returns>
	private static string?[] GetStrings(JsonElement json, string key)
	{
		Assert.IsTrue(json.TryGetProperty(key, out JsonElement array), $"No {key} in {json}");
		return [.. array.EnumerateArray().Select(x => x.GetString())];
	}
}
