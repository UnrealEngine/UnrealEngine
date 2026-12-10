// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.IO;
using System.Linq;
using EpicGames.SourceGenerators.Annotations;
using EpicGames.SourceGenerators.Uht;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;

namespace EpicGames.SourceGenerators.Tests;

/// <summary>
/// Drives <see cref="UhtSourceGenerator"/> over in-memory sources, against a working stand-in for the
/// UHT cache API.
///
/// The stand-in records each write as an (operation, value) pair and makes the reader assert that it is
/// handed the operation it asked for, so a generated read/write pair that disagrees on either order or
/// width fails loudly instead of silently corrupting a cache.
/// </summary>
internal static class UhtInputCacheTestHarness
{
	/// <summary>
	/// A stand-in for the parts of the UHT cache API the generator emits calls against. Kept in sync with
	/// EpicGames.UHT by <c>UhtInputCacheTests.StubMatchesRealApi</c> in spirit: any signature drift shows
	/// up as a compile error in the generated code.
	/// </summary>
	public const string UhtStubs = @"
using System;
using System.Collections.Generic;

namespace EpicGames.UHT.Types
{
	using EpicGames.UHT.Utils;

	public class UhtNamespace
	{
		public string Name { get; set; } = """";
	}

	public abstract class UhtType
	{
		public string SourceName { get; set; } = """";

		public UhtType()
		{
		}

		public UhtType(UhtInputCacheReader reader, UhtType? outer)
		{
		}

		public UhtType(UhtType source, UhtType? outer)
		{
		}

		public virtual void Write(UhtInputCacheWriter writer)
		{
		}

		// Virtual rather than abstract as in EpicGames.UHT, so test types the generator doesn't process still compile.
		public virtual UhtType Clone(UhtType outer) => throw new NotSupportedException();
	}
}

namespace EpicGames.UHT.Utils
{
	using EpicGames.UHT.Types;

	/// <summary>Shared recording buffer, so a writer and a reader can be paired up in a test.</summary>
	public sealed class UhtCacheBuffer
	{
		public List<KeyValuePair<string, object?>> Entries { get; } = new();
		public int Position { get; set; }
	}

	public sealed class UhtInputCacheWriter
	{
		public UhtCacheBuffer Buffer { get; }

		public UhtInputCacheWriter(UhtCacheBuffer buffer) { Buffer = buffer; }

		private void Put(string op, object? value) => Buffer.Entries.Add(new KeyValuePair<string, object?>(op, value));

		public void WriteBoolean(bool value) => Put(""Boolean"", value);
		public void WriteInt8(sbyte value) => Put(""Int8"", value);
		public void WriteInt16(short value) => Put(""Int16"", value);
		public void WriteInt32(int value) => Put(""Int32"", value);
		public void WriteInt64(long value) => Put(""Int64"", value);
		public void WriteUInt8(byte value) => Put(""UInt8"", value);
		public void WriteUInt16(ushort value) => Put(""UInt16"", value);
		public void WriteUInt32(uint value) => Put(""UInt32"", value);
		public void WriteUInt64(ulong value) => Put(""UInt64"", value);
		public void WriteString(string value) => Put(""String"", value);
		public void WriteString(ReadOnlySpan<char> value) => Put(""String"", value.ToString());
		public void WriteOptionalString(string? value) => Put(""OptionalString"", value);
		public void WriteNamespace(UhtNamespace value) => Put(""Namespace"", value);
		public void WriteType(UhtType? value) => Put(""Type"", value);

		public void WriteFixedLengthArray<T>(IReadOnlyList<T> list, Action<UhtInputCacheWriter, T> writeItem)
		{
			for (int idx = 0; idx < list.Count; idx++)
			{
				writeItem(this, list[idx]);
			}
		}

		public void WriteVariableLengthArray<T>(IReadOnlyList<T> list, Action<UhtInputCacheWriter, T> writeItem)
		{
			Put(""Count"", list.Count);
			WriteFixedLengthArray(list, writeItem);
		}

		public void WriteVariableLengthArray<T>(ReadOnlySpan<T> list, Action<UhtInputCacheWriter, T> writeItem)
		{
			Put(""Count"", list.Length);
			for (int idx = 0; idx < list.Length; idx++)
			{
				writeItem(this, list[idx]);
			}
		}

		public void WriteOptionalVariableLengthArray<T>(IReadOnlyList<T>? list, Action<UhtInputCacheWriter, T> writeItem)
		{
			if (list == null)
			{
				Put(""Count"", -1);
				return;
			}
			Put(""Count"", list.Count);
			WriteFixedLengthArray(list, writeItem);
		}

		public void WriteOptionalObject<T>(T? obj, Action<UhtInputCacheWriter> writeObject) where T : class
		{
			if (obj == null)
			{
				Put(""Boolean"", false);
				return;
			}
			Put(""Boolean"", true);
			writeObject(this);
		}
	}

	public sealed class UhtInputCacheReader
	{
		public UhtCacheBuffer Buffer { get; }

		public UhtInputCacheReader(UhtCacheBuffer buffer) { Buffer = buffer; }

		private object? Take(string op)
		{
			if (Buffer.Position >= Buffer.Entries.Count)
			{
				throw new InvalidOperationException($""Read past the end of the cache: wanted '{op}'"");
			}
			KeyValuePair<string, object?> entry = Buffer.Entries[Buffer.Position++];
			if (entry.Key != op)
			{
				throw new InvalidOperationException($""Cache read/write mismatch at {Buffer.Position - 1}: wrote '{entry.Key}', read '{op}'"");
			}
			return entry.Value;
		}

		public bool ReadBoolean() => (bool)Take(""Boolean"")!;
		public sbyte ReadInt8() => (sbyte)Take(""Int8"")!;
		public short ReadInt16() => (short)Take(""Int16"")!;
		public int ReadInt32() => (int)Take(""Int32"")!;
		public long ReadInt64() => (long)Take(""Int64"")!;
		public byte ReadUInt8() => (byte)Take(""UInt8"")!;
		public ushort ReadUInt16() => (ushort)Take(""UInt16"")!;
		public uint ReadUInt32() => (uint)Take(""UInt32"")!;
		public ulong ReadUInt64() => (ulong)Take(""UInt64"")!;
		public string ReadString() => (string)Take(""String"")!;
		public string? ReadOptionalString() => (string?)Take(""OptionalString"");
		public UhtNamespace ReadNamespace() => (UhtNamespace)Take(""Namespace"")!;
		public UhtType? ReadType() => (UhtType?)Take(""Type"");

		public T[] ReadFixedLengthArray<T>(int length, Func<UhtInputCacheReader, T> readItem)
		{
			T[] array = new T[length];
			for (int idx = 0; idx < length; idx++)
			{
				array[idx] = readItem(this);
			}
			return array;
		}

		public T[] ReadVariableLengthArray<T>(Func<UhtInputCacheReader, T> readItem)
			=> ReadFixedLengthArray((int)Take(""Count"")!, readItem);

		public List<T> ReadList<T>(Func<UhtInputCacheReader, T> readItem)
		{
			int length = (int)Take(""Count"")!;
			List<T> list = new();
			for (int idx = 0; idx < length; idx++)
			{
				list.Add(readItem(this));
			}
			return list;
		}

		public List<T>? ReadOptionalList<T>(Func<UhtInputCacheReader, T> readItem)
		{
			int length = (int)Take(""Count"")!;
			if (length == -1)
			{
				return null;
			}
			List<T> list = new();
			for (int idx = 0; idx < length; idx++)
			{
				list.Add(readItem(this));
			}
			return list;
		}

		public T? ReadOptionalObject<T>(Func<UhtInputCacheReader, T> read) where T : class
			=> (bool)Take(""Boolean"")! ? read(this) : null;
	}
}
";

	/// <summary>
	/// Runs the generator over <paramref name="sources"/>, with the UHT stand-in always included.
	/// </summary>
	public static GeneratorResult Run(params string[] sources)
	{
		CSharpParseOptions parseOptions = new(LanguageVersion.Latest);
		List<SyntaxTree> trees = [CSharpSyntaxTree.ParseText(UhtStubs, parseOptions)];
		trees.AddRange(sources.Select(source => CSharpSyntaxTree.ParseText(source, parseOptions)));

		CSharpCompilation compilation = CSharpCompilation.Create(
			"EpicGames.SourceGenerators.UhtTestInput",
			trees,
			s_references,
			new(OutputKind.DynamicallyLinkedLibrary, nullableContextOptions: NullableContextOptions.Enable));

		GeneratorDriver driver = CSharpGeneratorDriver.Create(new UhtSourceGenerator());
		driver = driver.RunGeneratorsAndUpdateCompilation(compilation, out Compilation outputCompilation, out _);

		return new(driver.GetRunResult(), outputCompilation);
	}

	private static readonly ImmutableArray<MetadataReference> s_references = BuildReferences();

	private static ImmutableArray<MetadataReference> BuildReferences()
	{
		Dictionary<string, MetadataReference> byName = new(StringComparer.OrdinalIgnoreCase);

		string trustedAssemblies = (string)(AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") ?? "");
		foreach (string path in trustedAssemblies.Split(Path.PathSeparator))
		{
			if (!String.IsNullOrEmpty(path) && File.Exists(path))
			{
				byName[Path.GetFileNameWithoutExtension(path)] = MetadataReference.CreateFromFile(path);
			}
		}

		// Ensure the markup assembly is available so [UhtNonEngineTypeAttribute] resolves.
		string sharedPath = typeof(UhtNonEngineTypeAttribute).Assembly.Location;
		byName[Path.GetFileNameWithoutExtension(sharedPath)] = MetadataReference.CreateFromFile(sharedPath);

		return [.. byName.Values];
	}
}
