// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

[TestClass]
public class PortableRootTests
{
	static string Root => Unreal.RootDirectory.FullName;
	static string PortableRootPath => PortableRoot.Root.FullName;

	[TestMethod]
	public void NormalizeText()
	{
		char sep = Path.DirectorySeparatorChar;
		string text = $"cl.exe @\"{Root}{sep}Game{sep}A.rsp\" -Root=\"{Root}\" -Dir={Root} -Dirs={Root};{Root}.Old {Root}Sibling{sep}B {Root}";
		string expected = $"cl.exe @\"{PortableRootPath}{sep}Game{sep}A.rsp\" -Root=\"{PortableRootPath}\" -Dir={PortableRootPath} -Dirs={PortableRootPath};{Root}.Old {Root}Sibling{sep}B {PortableRootPath}";
		Assert.AreEqual(expected, PortableRoot.Normalize(text));

		string unchanged = "link.exe @\"../Intermediate/Build/A.rsp\"";
		Assert.AreSame(unchanged, PortableRoot.Normalize(unchanged));
	}

	[TestMethod]
	public void NormalizeTextWithForwardSlashes()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}
		string root = Root.Replace('\\', '/');
		string portableRoot = PortableRootPath.Replace('\\', '/');
		Assert.AreEqual($"-I{portableRoot}/Game/Public", PortableRoot.Normalize($"-I{root}/Game/Public"));
	}

	[TestMethod]
	public void NormalizeAndLocalizePaths()
	{
		char sep = Path.DirectorySeparatorChar;
		string underRoot = $"{Root}{sep}Game{sep}A.h";
		string portable = $"{PortableRootPath}{sep}Game{sep}A.h";
		Assert.AreEqual(portable, PortableRoot.NormalizePath(underRoot));
		Assert.AreEqual(underRoot, PortableRoot.LocalizePath(portable));

		// The roots themselves map to each other
		Assert.AreEqual(PortableRootPath, PortableRoot.NormalizePath(Root));
		Assert.AreEqual(Root, PortableRoot.LocalizePath(PortableRootPath));
		Assert.AreEqual(PortableRoot.Root, PortableRoot.Normalize(Unreal.RootDirectory));
		Assert.AreEqual(Unreal.RootDirectory, PortableRoot.Localize(PortableRoot.Root));

		// Paths outside, and siblings sharing a root's prefix, are kept
		string outside = Path.Combine(Path.GetTempPath(), "Outside.h");
		Assert.AreSame(outside, PortableRoot.NormalizePath(outside));
		Assert.AreSame(outside, PortableRoot.LocalizePath(outside));
		string sibling = $"{Root}Sibling{sep}A.h";
		Assert.AreSame(sibling, PortableRoot.NormalizePath(sibling));
		string portableSibling = $"{PortableRootPath}Sibling{sep}A.h";
		Assert.AreSame(portableSibling, PortableRoot.LocalizePath(portableSibling));
	}

	[TestMethod]
	public void NormalizeAndLocalizeSpans()
	{
		char sep = Path.DirectorySeparatorChar;
		string underRoot = $"{Root}{sep}Game{sep}{new string('A', 300)}.h";
		string portable = $"{PortableRootPath}{sep}Game{sep}{new string('A', 300)}.h";

		// The buffer grows to fit
		char[] buffer = new char[16];
		Assert.AreEqual(portable, PortableRoot.NormalizePath(underRoot, ref buffer).ToString());
		Assert.IsTrue(buffer.Length >= portable.Length);
		Assert.AreEqual(underRoot, PortableRoot.LocalizePath(portable.AsSpan()));

		// Paths outside, and siblings sharing a root's prefix, are kept
		string outside = Path.Combine(Path.GetTempPath(), "Outside.h");
		Assert.AreEqual(outside, PortableRoot.NormalizePath(outside, ref buffer).ToString());
		Assert.AreEqual(outside, PortableRoot.LocalizePath(outside.AsSpan()));
		string sibling = $"{Root}Sibling{sep}A.h";
		Assert.AreEqual(sibling, PortableRoot.NormalizePath(sibling, ref buffer).ToString());
		string portableSibling = $"{PortableRootPath}Sibling{sep}A.h";
		Assert.AreEqual(portableSibling, PortableRoot.LocalizePath(portableSibling.AsSpan()));
	}

	[TestMethod]
	public void PortableActionHistory()
	{
		FileReference underRoot = FileReference.Combine(Unreal.RootDirectory, "Game", "Intermediate", "Module.obj");
		FileReference outsideRoot = new(Path.Combine(Path.GetTempPath(), "PortableRootTests", "Outside.obj"));
		ActionHistoryLayerData data = new(new() { [underRoot] = IoHash.Compute("a"u8), [outsideRoot] = IoHash.Compute("b"u8) });

		// The history names outputs under the root by the portable root only
		string json = System.Text.Json.JsonSerializer.Serialize(data, Serialization.UnrealBuildToolJsonSerializerContext.Default.ActionHistoryLayerData);
		Assert.IsFalse(json.Contains(System.Text.Json.JsonEncodedText.Encode(Root).Value, StringComparison.OrdinalIgnoreCase));
		Assert.IsTrue(json.Contains(System.Text.Json.JsonEncodedText.Encode(PortableRootPath).Value, StringComparison.Ordinal));

		// and is keyed by the outputs as they are once loaded
		ActionHistoryLayerData loaded = System.Text.Json.JsonSerializer.Deserialize(json, Serialization.UnrealBuildToolJsonSerializerContext.Default.ActionHistoryLayerData);
		Assert.AreEqual(2, loaded.OutputToAttributeHash.Count);
		Assert.AreEqual(IoHash.Compute("a"u8), loaded.OutputToAttributeHash[underRoot]);
		Assert.AreEqual(IoHash.Compute("b"u8), loaded.OutputToAttributeHash[outsideRoot]);
	}

	[TestMethod]
	public void PortableArchive()
	{
		FileReference underRoot = FileReference.Combine(Unreal.RootDirectory, "Game", "Source", "A.h");
		FileReference underRootSameDir = FileReference.Combine(Unreal.RootDirectory, "Game", "Source", "B.h");
		FileReference outsideRoot = new(Path.Combine(Path.GetTempPath(), "PortableRootTests", "Outside", "C.h"));

		using MemoryStream stream = new();
		using (BinaryArchiveWriter writer = new(stream))
		{
			CppDependencyCache.WritePortableCompactFileItem(writer, FileItem.GetItemByFileReference(underRoot));
			CppDependencyCache.WritePortableCompactFileItem(writer, FileItem.GetItemByFileReference(underRoot));
			CppDependencyCache.WritePortableCompactFileItem(writer, FileItem.GetItemByFileReference(underRootSameDir));
			CppDependencyCache.WritePortableCompactFileItem(writer, FileItem.GetItemByFileReference(outsideRoot));
			CppDependencyCache.WritePortableCompactFileItem(writer, FileItem.GetItemByFileReference(underRootSameDir));
		}
		byte[] data = stream.ToArray();

		// The archive names files under the root by the portable root only
		string text = System.Text.Encoding.UTF8.GetString(data);
		Assert.IsFalse(text.Contains(Root, StringComparison.OrdinalIgnoreCase));
		Assert.IsTrue(text.Contains(PortableRootPath, StringComparison.Ordinal));

		using BinaryArchiveReader reader = new(data);
		FileItem key = CppDependencyCache.ReadPortableCompactFileItem(reader);
		FileItem compact = CppDependencyCache.ReadPortableCompactFileItem(reader);
		FileItem sameDir = CppDependencyCache.ReadPortableCompactFileItem(reader);
		FileItem outside = CppDependencyCache.ReadPortableCompactFileItem(reader);
		FileItem sameDirAgain = CppDependencyCache.ReadPortableCompactFileItem(reader);

		Assert.AreEqual(underRoot, key.Location);
		Assert.AreSame(key, compact);
		Assert.AreEqual(underRootSameDir, sameDir.Location);
		Assert.AreEqual(outsideRoot, outside.Location);
		Assert.AreSame(sameDir, sameDirAgain);
	}
}
