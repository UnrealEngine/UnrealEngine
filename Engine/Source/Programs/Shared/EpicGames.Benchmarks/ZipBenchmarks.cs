// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.IO.Compression;
using System.Threading.Tasks;
using BenchmarkDotNet.Attributes;
using BenchmarkDotNet.Engines;
using EpicGames.Core;
using EpicGames.ParallelZip;

namespace EpicGames.Benchmarks;

/// <summary>
/// Compares zip implementations over a generated corpus.
/// </summary>
/// <remarks>
/// These run under <see cref="RunStrategy.Monitoring"/> with an explicit iteration count. The default strategy assumes a
/// benchmark is short, pure and unaffected by the machine around it; creating a multi-gigabyte archive is none of those,
/// and BenchmarkDotNet's pilot stage would otherwise run the operation hundreds of times looking for a stable invocation
/// count. Monitoring mode runs each case a fixed number of times and reports the distribution of those runs, which is the
/// right model for an I/O bound operation.
///
/// The corpus is deliberately small enough that a case takes seconds rather than minutes. For a full scale measurement
/// against a real staging directory, use the corpus runner instead - see <see cref="ZipHarness"/>.
/// </remarks>
[SimpleJob(RunStrategy.Monitoring, launchCount: 1, warmupCount: 1, iterationCount: 5, invocationCount: 1)]
[MemoryDiagnoser(displayGenColumns: false)]
public class ZipBenchmarks
{
	/// <summary>
	/// Total size of the generated corpus.
	/// </summary>
	public const long CorpusSize = 1024L * 1024 * 1024;

	/// <summary>
	/// Distribution of file sizes in the corpus.
	/// </summary>
	[Params(ZipCorpusShape.ManySmall, ZipCorpusShape.FewLarge, ZipCorpusShape.Mixed)]
	public ZipCorpusShape Shape { get; set; }

	/// <summary>
	/// Generates the corpus for the current parameter set.
	/// </summary>
	[GlobalSetup]
	public void Setup()
	{
		_corpus = ZipCorpus.Generate(DirectoryReference.Combine(WorkingDir, $"Corpus.{Shape}"), Shape, CorpusSize);
		_outputFile = FileReference.Combine(WorkingDir, "Output", $"{Shape}.zip");
	}

	/// <summary>
	/// Removes the archive produced by the last iteration.
	/// </summary>
	[IterationCleanup]
	public void CleanupIteration()
	{
		if (FileReference.Exists(_outputFile))
		{
			FileUtils.ForceDeleteFile(_outputFile);
		}
	}

	/// <summary>
	/// One ZipArchive written on a single thread, as CommandUtils.ZipFiles used to do.
	/// </summary>
	[Benchmark(Baseline = true, Description = "ZipArchive, single thread")]
	public async Task<long> FrameworkZipArchiveAsync()
		=> (await ZipRunner.RunAsync(_corpus, _outputFile, ZipImplementation.FrameworkZipArchive, new ParallelZipOptions(), CompressionLevel.Fastest)).CompressedSize;

	/// <summary>
	/// Block parallel writer at its default settings.
	/// </summary>
	[Benchmark(Description = "ParallelZipWriter")]
	public async Task<long> ParallelAsync()
		=> (await ZipRunner.RunAsync(_corpus, _outputFile, ZipImplementation.ParallelZipWriter, new ParallelZipOptions(), CompressionLevel.Fastest)).CompressedSize;

	/// <summary>
	/// Block parallel writer spending the extra cores on a better ratio instead of a shorter runtime.
	/// </summary>
	[Benchmark(Description = "ParallelZipWriter, Optimal level")]
	public async Task<long> ParallelOptimalAsync()
		=> (await ZipRunner.RunAsync(_corpus, _outputFile, ZipImplementation.ParallelZipWriter, new ParallelZipOptions(), CompressionLevel.Optimal)).CompressedSize;

	private ZipCorpus _corpus = null!;
	private FileReference _outputFile = null!;

	/// <summary>
	/// Directory used for generated corpora and archives. Override with the ZIP_BENCHMARK_DIR environment variable to put
	/// the working set on a specific drive.
	/// </summary>
	private static DirectoryReference WorkingDir
		=> new(Environment.GetEnvironmentVariable("ZIP_BENCHMARK_DIR") ?? Path.Combine(Path.GetTempPath(), "EpicGames.Benchmarks.Zip"));
}

/// <summary>
/// Sweeps the block size and worker count of the parallel writer over the corpus shape that is hardest to parallelise.
/// </summary>
[SimpleJob(RunStrategy.Monitoring, launchCount: 1, warmupCount: 1, iterationCount: 5, invocationCount: 1)]
public class ZipTuningBenchmarks
{
	/// <summary>
	/// Size of the blocks files are split into, in KB.
	/// </summary>
	[Params(256, 1024, 4096, 16384)]
	public int ChunkSizeKb { get; set; }

	/// <summary>
	/// Number of compression threads, as a fraction of the logical core count.
	/// </summary>
	[Params(1, 2, 4)]
	public int WorkerDivisor { get; set; }

	/// <summary>
	/// Generates the corpus shared by every case in the sweep.
	/// </summary>
	[GlobalSetup]
	public void Setup()
	{
		_corpus = ZipCorpus.Generate(DirectoryReference.Combine(WorkingDir, "Corpus.Mixed"), ZipCorpusShape.Mixed, ZipBenchmarks.CorpusSize);
		_outputFile = FileReference.Combine(WorkingDir, "Output", "Tuning.zip");
	}

	/// <summary>
	/// Removes the archive produced by the last iteration.
	/// </summary>
	[IterationCleanup]
	public void CleanupIteration()
	{
		if (FileReference.Exists(_outputFile))
		{
			FileUtils.ForceDeleteFile(_outputFile);
		}
	}

	/// <summary>
	/// Writes the corpus with the current block size and worker count.
	/// </summary>
	[Benchmark]
	public async Task<long> WriteAsync()
	{
		ParallelZipOptions options = new(
			ChunkSize: ChunkSizeKb * 1024,
			MaxWorkers: Math.Max(Environment.ProcessorCount / WorkerDivisor, 1));
		return (await ZipRunner.RunAsync(_corpus, _outputFile, ZipImplementation.ParallelZipWriter, options, CompressionLevel.Fastest)).CompressedSize;
	}

	private ZipCorpus _corpus = null!;
	private FileReference _outputFile = null!;

	private static DirectoryReference WorkingDir
		=> new(Environment.GetEnvironmentVariable("ZIP_BENCHMARK_DIR") ?? Path.Combine(Path.GetTempPath(), "EpicGames.Benchmarks.Zip"));
}
