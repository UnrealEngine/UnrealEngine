// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics.CodeAnalysis;
using System.IO.Hashing;
using BenchmarkDotNet.Attributes;
using EpicGames.Core;
using Microsoft.VSDiagnostics;

namespace EpicGames.Benchmarks;

// For more information on the VS BenchmarkDotNet Diagnosers see https://learn.microsoft.com/visualstudio/profiling/profiling-with-benchmark-dotnet
[CPUUsageDiagnoser]
[MemoryDiagnoser]
public class HashBenchmarks
{
	[Params(1_000, 10_000, 1_000_000)]
	public int DataLength { get; set; }

	private byte[] _data = [];

	[GlobalSetup]
	[SuppressMessage("Security", "CA5394:Do not use insecure randomness", Justification = "Using Random for deterministic test data generation")]
	public void Setup()
	{
		_data = new byte[DataLength];
		new Random(0).NextBytes(_data);
	}

	[Benchmark]
	public IoHash IOHash() => IoHash.Compute(_data);

	[Benchmark]
	public ContentHash ContentHashSHA1() => ContentHash.SHA1(_data);

	[Benchmark]
	public ContentHash ContentHashMD5() => ContentHash.MD5(_data);

	[Benchmark]
	public Md5Hash MD5Hash() => Md5Hash.Compute(_data);

	[Benchmark]
	public UInt128 XxHash128ToUInt128() => XxHash128.HashToUInt128(_data);
}
