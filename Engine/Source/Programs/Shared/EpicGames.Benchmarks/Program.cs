// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading.Tasks;
using BenchmarkDotNet.Running;

namespace EpicGames.Benchmarks;

internal class Program
{
	private static async Task<int> Main(string[] args)
	{
		// Some workloads are too large or too I/O bound to measure sensibly under BenchmarkDotNet and get their own runner.
		if (args.Length > 0 && String.Equals(args[0], "zip", StringComparison.OrdinalIgnoreCase))
		{
			return await ZipHarness.RunAsync(args[1..]);
		}

		_ = BenchmarkRunner.Run(typeof(Program).Assembly, args: args);
		return 0;
	}
}
