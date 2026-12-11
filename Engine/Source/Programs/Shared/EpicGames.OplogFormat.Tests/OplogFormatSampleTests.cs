// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that the C# classes of EpicGames.OplogFormat save and load the samples in OplogFormatSamples.inl.
//
// To run, from the root directory of the workspace:
//   Engine\Build\BatchFiles\RunDotnet.bat test Source\Programs\Shared\EpicGames.OplogFormat.Tests -c Development
// RunDotnet.bat runs the bundled dotnet from the Engine directory, so the path of the test project is relative to it.
// The tests can also be run from the Test Explorer of Visual Studio.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.OplogFormat.Tests;

/// <summary>
/// Checks each class against the bytes that its C++ counterpart saves, which are in OplogFormatSamples.inl; see the
/// comment in that file. The samples are the same ones that CookOplogFormatTests.cpp constructs.
/// </summary>
[TestClass]
public class OplogFormatSampleTests
{
	static readonly Dictionary<string, CbObject> s_samples = ReadSamples();

	static Dictionary<string, CbObject> ReadSamples()
	{
		using Stream stream = typeof(OplogFormatSampleTests).Assembly.GetManifestResourceStream("OplogFormatSamples.inl")!;
		using StreamReader reader = new(stream);
		Dictionary<string, CbObject> samples = [];
		foreach (Match match in Regex.Matches(reader.ReadToEnd(), "^OPLOGFORMAT_SAMPLE\\((\\w+), \"([0-9a-f]*)\"\\)", RegexOptions.Multiline))
		{
			samples.Add(match.Groups[1].Value, new CbObject(Convert.FromHexString(match.Groups[2].Value)));
		}
		return samples;
	}

	/// <summary>Checks that saved holds the same fields as the sample of the class, and returns the sample.</summary>
	static CbObject CheckSaved(string className, CbObject saved)
	{
		CbObject sample = s_samples[className];
		// Compared as JSON because the C++ writer chooses uniform arrays and objects and the C# writer does not.
		Assert.AreEqual(sample.ToJson(), saved.ToJson(), $"{className} does not save what its C++ counterpart saves.");
		return sample;
	}

	[TestMethod]
	public void AttachmentGeneratedSample()
	{
		OplogAttachmentGenerated value = new();
		value.PackageSavedHash = IoHash.Parse("000102030405060708090a0b0c0d0e0f10111213");
		// No ImportedClasses: an empty array.
		value.IsMap = true;

		OplogAttachmentGenerated loaded = new();
		Assert.IsTrue(loaded.TryLoad(CheckSaved(nameof(OplogAttachmentGenerated), value.SaveToObject())));
		Assert.AreEqual(value.PackageSavedHash, loaded.PackageSavedHash);
		CollectionAssert.AreEqual(value.ImportedClasses, loaded.ImportedClasses);
		Assert.AreEqual(value.IsMap, loaded.IsMap);
	}

	[TestMethod]
	public void AttachmentGeneratorSample()
	{
		OplogAttachmentGenerator value = new();
		value.GeneratedPackages.Add("/Game/Maps/GeneratorA/_Generated_/CellA");
		value.GeneratedPackages.Add("/Game/Maps/GeneratorA/_Generated_/CellB");

		OplogAttachmentGenerator loaded = new();
		Assert.IsTrue(loaded.TryLoad(CheckSaved(nameof(OplogAttachmentGenerator), value.SaveToObject())));
		CollectionAssert.AreEqual(value.GeneratedPackages, loaded.GeneratedPackages);
	}

	[TestMethod]
	public void KeyGeneratorsSample()
	{
		OplogKeyGenerators value = new();
		value.Generators.Add("/Game/Maps/GeneratorA");
		value.Generators.Add("/Game/Maps/GeneratorB");

		OplogKeyGenerators loaded = new();
		Assert.IsTrue(loaded.TryLoad(CheckSaved(nameof(OplogKeyGenerators), value.SaveToObject())));
		CollectionAssert.AreEqual(value.Generators, loaded.Generators);
	}

	[TestMethod]
	public void KeyReferencedUncookableSample()
	{
		OplogKeyReferencedUncookable value = new();
		// A single package: an array of one element.
		value.UncookablePackages.Add("/Game/Editor/UncookableA");

		OplogKeyReferencedUncookable loaded = new();
		Assert.IsTrue(loaded.TryLoad(CheckSaved(nameof(OplogKeyReferencedUncookable), value.SaveToObject())));
		CollectionAssert.AreEqual(value.UncookablePackages, loaded.UncookablePackages);
	}
}
