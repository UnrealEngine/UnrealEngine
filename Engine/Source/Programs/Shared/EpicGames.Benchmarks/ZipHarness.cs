// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.IO.Hashing;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.ParallelZip;

namespace EpicGames.Benchmarks;

/// <summary>
/// Full scale runner for the zip implementations, for corpora too large to measure under BenchmarkDotNet.
/// </summary>
/// <remarks>
/// A BuildGraph Zip task can spend ten minutes producing a thirty gigabyte archive. Measuring that under BenchmarkDotNet
/// is the wrong tool: the run is dominated by the filesystem and the OS page cache rather than by anything the harness can
/// isolate, a single pass costs more than a whole benchmark budget, and the interesting output is a breakdown of where the
/// time went rather than a distribution of means. This runs each implementation once over a real directory and reports
/// throughput, ratio and the pipeline's own stall counters.
/// </remarks>
public static class ZipHarness
{
	/// <summary>
	/// Entry point for the corpus runner.
	/// </summary>
	/// <param name="args">Command line arguments, excluding the leading verb</param>
	/// <returns>Zero when every case produced an archive that verified, one otherwise</returns>
	public static async Task<int> RunAsync(string[] args)
	{
		if (args.Contains("-help", StringComparer.OrdinalIgnoreCase) || args.Contains("--help", StringComparer.OrdinalIgnoreCase))
		{
			PrintHelp();
			return 0;
		}

		string? corpusDir = GetArgument(args, "-corpus=");
		string? generate = GetArgument(args, "-generate=");
		string outputDir = GetArgument(args, "-out=") ?? Path.Combine(Path.GetTempPath(), "EpicGames.Benchmarks.Zip", "Output");
		long generateSize = ParseSize(GetArgument(args, "-size=") ?? "4gb");
		int runs = Int32.Parse(GetArgument(args, "-runs=") ?? "1", CultureInfo.InvariantCulture);
		bool verify = !args.Contains("-noverify", StringComparer.OrdinalIgnoreCase);
		bool keep = args.Contains("-keep", StringComparer.OrdinalIgnoreCase);

		ZipCorpus corpus;
		if (corpusDir != null)
		{
			corpus = ZipCorpus.FromDirectory(new DirectoryReference(corpusDir));
		}
		else if (generate != null)
		{
			ZipCorpusShape shape = Enum.Parse<ZipCorpusShape>(generate, true);
			DirectoryReference root = new(GetArgument(args, "-corpusdir=") ?? Path.Combine(Path.GetTempPath(), "EpicGames.Benchmarks.Zip", $"Corpus.{shape}"));
			Console.WriteLine($"Generating {shape} corpus of {FormatBytes(generateSize)} in {root}...");
			corpus = ZipCorpus.Generate(root, shape, generateSize);
		}
		else
		{
			PrintHelp();
			return 1;
		}

		Console.WriteLine($"Corpus     : {corpus.RootDir}");
		Console.WriteLine($"Files      : {corpus.Files.Count:n0}");
		Console.WriteLine($"Total size : {FormatBytes(corpus.TotalSize)}");
		Console.WriteLine($"Largest    : {FormatBytes(corpus.LargestFileSize)}");
		Console.WriteLine($"Cores      : {Environment.ProcessorCount}");
		Console.WriteLine();

		List<Case> cases = BuildCases(args);
		List<Result> results = [];
		int failures = 0;

		foreach (Case current in cases)
		{
			for (int run = 0; run < runs; run++)
			{
				FileReference outputFile = FileReference.Combine(new DirectoryReference(outputDir), $"{current.Name}.zip");
				Console.Write($"{current.Name,-44} ");

				ParallelZipStats stats;
				try
				{
					stats = await ZipRunner.RunAsync(corpus, outputFile, current.Implementation, current.Options, current.Level);
				}
				catch (Exception ex)
				{
					Console.WriteLine($"FAILED: {ex.Message}");
					failures++;
					continue;
				}

				string? failure = verify ? Verify(corpus, outputFile) : null;
				if (failure != null)
				{
					failures++;
				}

				string verifyResult = verify ? failure ?? "ok" : "not verified";
				Console.WriteLine($"{stats.Elapsed.TotalSeconds,8:n2}s {Throughput(corpus.TotalSize, stats.Elapsed),9} {(double)stats.CompressedSize / corpus.TotalSize,8:P1}  {verifyResult}");

				if (stats.WriterStallTime > TimeSpan.Zero || stats.ReaderStallTime > TimeSpan.Zero)
				{
					Console.WriteLine($"{"",44} writer waited {stats.WriterStallTime.TotalSeconds:n1}s for data, reader waited {stats.ReaderStallTime.TotalSeconds:n1}s for space");
				}

				results.Add(new Result(current.Name, stats));

				if (!keep)
				{
					FileUtils.ForceDeleteFile(outputFile);
				}
			}
		}

		PrintSummary(corpus, results);

		if (failures > 0)
		{
			Console.WriteLine();
			Console.WriteLine($"{failures:n0} case(s) failed to produce a sound archive.");
		}

		return failures == 0 ? 0 : 1;
	}

	/// <summary>
	/// Read size used when hashing a file or an archive entry. Also the largest array <see cref="ArrayPool{T}.Shared"/>
	/// pools by default, so asking for more would allocate afresh every time and defeat the renting.
	/// </summary>
	private const int CrcBufferSize = 1024 * 1024;

	private sealed record Case(string Name, ZipImplementation Implementation, ParallelZipOptions Options, CompressionLevel Level);

	private sealed record Result(string Name, ParallelZipStats Stats);

	private static List<Case> BuildCases(string[] args)
	{
		string? only = GetArgument(args, "-case=");
		int cores = Environment.ProcessorCount;

		// An explicit combination overrides the standard set, so a promising corner can be swept without editing the list.
		// Each of -chunk, -level and -workers accepts a comma separated list and the cases are their cross product.
		string? chunks = GetArgument(args, "-chunk=");
		string? levels = GetArgument(args, "-level=");
		string? workers = GetArgument(args, "-workers=");
		string? queues = GetArgument(args, "-queue=");

		if (chunks != null || levels != null || workers != null || queues != null)
		{
			List<Case> sweep = [];
			foreach (string chunk in (chunks ?? "4096").Split(','))
			{
				foreach (string level in (levels ?? "Fastest").Split(','))
				{
					foreach (string worker in (workers ?? cores.ToString(CultureInfo.InvariantCulture)).Split(','))
					{
						foreach (string queue in (queues ?? "1").Split(','))
						{
							ParallelZipOptions options = new(
								MaxWorkers: Int32.Parse(worker, CultureInfo.InvariantCulture),
								ChunkSize: Int32.Parse(chunk, CultureInfo.InvariantCulture) * 1024,
								QueueDepth: Int32.Parse(queue, CultureInfo.InvariantCulture));
							sweep.Add(new($"chunk={chunk}k {level} workers={worker} queue={queue}", ZipImplementation.ParallelZipWriter, options,
								Enum.Parse<CompressionLevel>(level, true)));
						}
					}
				}
			}

			if (args.Contains("-baseline", StringComparer.OrdinalIgnoreCase))
			{
				sweep.Insert(0, new("ZipArchive (baseline)", ZipImplementation.FrameworkZipArchive, new ParallelZipOptions(), CompressionLevel.Fastest));
			}

			return sweep;
		}

		List<Case> cases =
		[
			new("ZipArchive (baseline)", ZipImplementation.FrameworkZipArchive, new ParallelZipOptions(), CompressionLevel.Fastest),
			new("ParallelZipWriter", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(), CompressionLevel.Fastest),
			new("ParallelZipWriter chunk=256k", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(ChunkSize: 256 * 1024), CompressionLevel.Fastest),
			new("ParallelZipWriter chunk=4m", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(ChunkSize: 4 * 1024 * 1024), CompressionLevel.Fastest),
			new("ParallelZipWriter workers=1/2", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(MaxWorkers: Math.Max(cores / 2, 1)), CompressionLevel.Fastest),
			new("ParallelZipWriter workers=1/4", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(MaxWorkers: Math.Max(cores / 4, 1)), CompressionLevel.Fastest),
			new("ParallelZipWriter queue=2", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(QueueDepth: 2), CompressionLevel.Fastest),
			new("ParallelZipWriter Optimal", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(), CompressionLevel.Optimal),
			new("ParallelZipWriter SmallestSize", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(), CompressionLevel.SmallestSize),
			new("ParallelZipWriter NoCompression", ZipImplementation.ParallelZipWriter, new ParallelZipOptions(), CompressionLevel.NoCompression),
		];

		if (only != null)
		{
			cases = [.. cases.Where(x => x.Name.Contains(only, StringComparison.OrdinalIgnoreCase))];
		}

		return cases;
	}

	/// <summary>
	/// Reads the archive back and checks every entry twice: once by decompressing it, and once against the CRC the
	/// archive recorded for it.
	/// </summary>
	/// <remarks>
	/// Decompressing is the check that matters for a writer that assembles deflate streams by hand, and it is why the
	/// recorded CRC cannot be trusted on its own. That value is computed from the uncompressed input, so comparing it to
	/// the source file proves only that the per block CRCs were combined correctly; a payload whose deflate blocks had
	/// been misassembled would still carry a CRC matching its source and be reported sound. The two checks cover
	/// different halves of the writer, so both are worth making.
	///
	/// Each worker opens the archive for itself, because one <see cref="ZipArchive"/> cannot be read from several threads.
	/// </remarks>
	/// <returns>Null when the archive is sound, otherwise a description of what was wrong with it</returns>
	private static string? Verify(ZipCorpus corpus, FileReference outputFile)
	{
		try
		{
			using (ZipArchive archive = ZipFile.OpenRead(outputFile.FullName))
			{
				if (archive.Entries.Count != corpus.Files.Count)
				{
					return $"MISMATCH: {archive.Entries.Count:n0} entries, expected {corpus.Files.Count:n0}";
				}
			}

			int corruptPayloads = 0;
			int badRecordedCrcs = 0;

			Parallel.For(
				0,
				corpus.Files.Count,
				() => ZipFile.OpenRead(outputFile.FullName),
				(idx, _, archive) =>
				{
					uint source = ComputeCrc32(corpus.Files[idx]);
					ZipArchiveEntry entry = archive.Entries[idx];

					if ((uint)entry.Crc32 != source)
					{
						Interlocked.Increment(ref badRecordedCrcs);
					}

					try
					{
						if (ComputeCrc32(entry) != source)
						{
							Interlocked.Increment(ref corruptPayloads);
						}
					}
					catch (InvalidDataException)
					{
						// A payload the framework refuses to decompress is the failure this is looking for, so it counts
						// as one bad entry rather than abandoning the whole archive as unreadable.
						Interlocked.Increment(ref corruptPayloads);
					}

					return archive;
				},
				archive => archive.Dispose());

			if (corruptPayloads > 0 || badRecordedCrcs > 0)
			{
				return $"MISMATCH: {corruptPayloads:n0} corrupt payloads, {badRecordedCrcs:n0} bad recorded CRCs";
			}

			return null;
		}
		catch (Exception ex)
		{
			return $"UNREADABLE: {ex.Message}";
		}
	}

	private static uint ComputeCrc32(FileReference file)
	{
		using FileStream stream = FileReference.Open(file, FileMode.Open, FileAccess.Read);
		return ComputeCrc32(stream);
	}

	private static uint ComputeCrc32(ZipArchiveEntry entry)
	{
		using Stream stream = entry.Open();
		return ComputeCrc32(stream);
	}

	/// <summary>
	/// Streams the contents through CRC-32 rather than loading them, so verification of a corpus containing
	/// multi-gigabyte files does not need multi-gigabyte buffers.
	/// </summary>
	/// <remarks>
	/// The buffer is rented because of how often this runs: twice per entry, on every worker. A megabyte is past the large
	/// object heap threshold, so allocating one per call would put every one of them on a heap that only a gen2 collection
	/// reclaims. Verifying a corpus of forty thousand small files would churn tens of gigabytes of them to hash files
	/// averaging twenty four kilobytes, and a real staging tree of hundreds of thousands of files far more.
	///
	/// It stays a megabyte rather than shrinking below the threshold because the read size is what makes verifying the
	/// large entries quick: a <see cref="FileStream"/> passes a request this size straight to the OS instead of filling
	/// its own buffer.
	/// </remarks>
	private static uint ComputeCrc32(Stream stream)
	{
		byte[] buffer = ArrayPool<byte>.Shared.Rent(CrcBufferSize);
		try
		{
			Crc32 hash = new();

			int read;
			while ((read = stream.Read(buffer, 0, CrcBufferSize)) > 0)
			{
				hash.Append(buffer.AsSpan(0, read));
			}

			return hash.GetCurrentHashAsUInt32();
		}
		finally
		{
			ArrayPool<byte>.Shared.Return(buffer);
		}
	}

	private static void PrintSummary(ZipCorpus corpus, List<Result> results)
	{
		if (results.Count == 0)
		{
			return;
		}

		Console.WriteLine();
		Console.WriteLine($"{"Case",-44} {"Best",9} {"Throughput",11} {"Ratio",8} {"Speedup",9}");

		var best = results
			.GroupBy(x => x.Name)
			.Select(x => new { Name = x.Key, Stats = x.MinBy(y => y.Stats.Elapsed)!.Stats })
			.ToList();

		double? baseline = best.FirstOrDefault(x => x.Name.Contains("baseline", StringComparison.OrdinalIgnoreCase))?.Stats.Elapsed.TotalSeconds;

		foreach (var entry in best)
		{
			double seconds = entry.Stats.Elapsed.TotalSeconds;
			string speedup = baseline.HasValue ? $"{baseline.Value / seconds,8:n2}x" : "";
			Console.WriteLine($"{entry.Name,-44} {seconds,8:n2}s {Throughput(corpus.TotalSize, entry.Stats.Elapsed),11} {(double)entry.Stats.CompressedSize / corpus.TotalSize,8:P1} {speedup,9}");
		}
	}

	private static string Throughput(long bytes, TimeSpan elapsed)
		=> elapsed.TotalSeconds <= 0 ? "-" : $"{bytes / elapsed.TotalSeconds / (1024 * 1024):n0} MiB/s";

	private static string FormatBytes(long bytes)
		=> bytes >= 1024L * 1024 * 1024 ? $"{bytes / (1024.0 * 1024 * 1024):n2} GiB" : $"{bytes / (1024.0 * 1024):n1} MiB";

	private static long ParseSize(string value)
	{
		value = value.Trim();
		long scale = 1;
		if (value.EndsWith("gb", StringComparison.OrdinalIgnoreCase))
		{
			scale = 1024L * 1024 * 1024;
			value = value[..^2];
		}
		else if (value.EndsWith("mb", StringComparison.OrdinalIgnoreCase))
		{
			scale = 1024L * 1024;
			value = value[..^2];
		}
		return (long)(Double.Parse(value, CultureInfo.InvariantCulture) * scale);
	}

	private static string? GetArgument(string[] args, string prefix)
		=> args.FirstOrDefault(x => x.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))?[prefix.Length..];

	private static void PrintHelp()
	{
		Console.WriteLine("Usage: EpicGames.Benchmarks zip [options]");
		Console.WriteLine();
		Console.WriteLine("  -corpus=<dir>       Zip an existing directory");
		Console.WriteLine("  -generate=<shape>   Generate a corpus instead: ManySmall, FewLarge or Mixed");
		Console.WriteLine("  -size=<n>[mb|gb]    Size of the generated corpus (default 4gb)");
		Console.WriteLine("  -corpusdir=<dir>    Where to generate the corpus");
		Console.WriteLine("  -out=<dir>          Where to write archives (default under the temp directory)");
		Console.WriteLine("  -case=<substring>   Only run matching cases");
		Console.WriteLine("  -chunk=<list>       Block sizes in KB, comma separated. Replaces the standard case list");
		Console.WriteLine("  -level=<list>       Compression levels, comma separated");
		Console.WriteLine("  -workers=<list>     Worker counts, comma separated");
		Console.WriteLine("  -queue=<list>       Queue depths, comma separated");
		Console.WriteLine("  -baseline           Include the single threaded baseline in a swept run");
		Console.WriteLine("  -runs=<n>           Repeat each case n times and report the best (default 1)");
		Console.WriteLine("  -noverify           Skip reading each archive back to check its CRCs");
		Console.WriteLine("  -keep               Leave the archives in place instead of deleting them");
	}
}
