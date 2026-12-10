// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreReconcileTests
{
	[TestMethod]
	[DataRow(true)]
	[DataRow(false)]
	public async Task ReconcileContinuesWhenAnotherPodCollectsExpiredSegmentAsync(bool allowUploads)
	{
		using ReconcileFixture fixture = new();
		string expired = fixture.Store.AddSegment(DateTime.UtcNow.AddDays(-15));
		string fresh = fixture.Store.AddSegment(DateTime.UtcNow.AddDays(-1));
		using FilesystemDataStoreTableLog reader = fixture.CreateLog("starting-pod");
		using FilesystemDataStoreTableLog collector = fixture.CreateLog("existing-pod");
		fixture.Store.BeforeGet = async (path, token) =>
		{
			if (path == expired)
			{
				// The reader has already listed this segment; another pod deletes it before GET.
				await collector.RunGarbageCollectionAsync(token);
			}
		};

		await reader.ReconcileLogEntriesAsync(allowUploads);

		Assert.IsFalse(fixture.Store.Files.ContainsKey(expired));
		Assert.AreEqual(1, fixture.Store.Deletes);
		Assert.IsFalse(File.Exists(Path.Combine(reader.GetStateDirectory().FullName, Path.GetFileName(expired))));
		CollectionAssert.AreEqual(fixture.Store.Files[fresh].Data,
			await File.ReadAllBytesAsync(Path.Combine(reader.GetStateDirectory().FullName, Path.GetFileName(fresh))));
	}

	[TestMethod]
	[DataRow(-15)]
	[DataRow(-1)]
	public async Task AvailableSegmentsAreStillDownloadedAsync(int ageDays)
	{
		using ReconcileFixture fixture = new();
		string path = fixture.Store.AddSegment(DateTime.UtcNow.AddDays(ageDays));
		using FilesystemDataStoreTableLog reader = fixture.CreateLog("reader");

		await reader.ReconcileLogEntriesAsync();

		CollectionAssert.AreEqual(fixture.Store.Files[path].Data,
			await File.ReadAllBytesAsync(Path.Combine(reader.GetStateDirectory().FullName, Path.GetFileName(path))));
	}

	[TestMethod]
	public async Task MissingLiveSegmentStillFailsAsync()
	{
		using ReconcileFixture fixture = new();
		string path = fixture.Store.AddSegment(DateTime.UtcNow);
		using FilesystemDataStoreTableLog reader = fixture.CreateLog("reader");
		fixture.Store.BeforeGet = (remotePath, token) =>
		{
			fixture.Store.Files.TryRemove(remotePath, out _);
			return Task.CompletedTask;
		};

		Exception exception = await Assert.ThrowsExactlyAsync<Exception>(() => reader.ReconcileLogEntriesAsync());

		Assert.AreEqual($"Failed to download missing remote file {Path.GetFileName(path)} from location {path}", exception.Message);
	}

	[TestMethod]
	public async Task RetentionCutoffIsRecheckedAfterDownloadAsync()
	{
		using ReconcileFixture fixture = new();
		fixture.Store.AddSegment(DateTime.UtcNow.AddDays(-1));
		using FilesystemDataStoreTableLog reader = fixture.CreateLog("reader");
		using FilesystemDataStoreTableLog collector = fixture.CreateLog("collector");
		fixture.Store.BeforeGet = async (_, token) =>
		{
			// Change retention after listing to deterministically exercise the download-time cutoff.
			fixture.GcSettings.LastAccessCutoff = TimeSpan.Zero;
			await collector.RunGarbageCollectionAsync(token);
		};

		await reader.ReconcileLogEntriesAsync();

		Assert.AreEqual(1, fixture.Store.Deletes);
	}

	[TestMethod]
	public async Task ExpiredSegmentDownloadErrorsStillPropagateAsync()
	{
		using ReconcileFixture fixture = new();
		fixture.Store.AddSegment(DateTime.UtcNow.AddDays(-15));
		using FilesystemDataStoreTableLog reader = fixture.CreateLog("reader");
		IOException failure = new("Storage unavailable");
		fixture.Store.BeforeGet = (_, _) => throw failure;

		IOException exception = await Assert.ThrowsExactlyAsync<IOException>(() => reader.ReconcileLogEntriesAsync());

		Assert.AreSame(failure, exception);
	}

	[TestMethod]
	public async Task MissingExpiredSegmentDoesNotHideCancellationAsync()
	{
		using ReconcileFixture fixture = new();
		fixture.Store.AddSegment(DateTime.UtcNow.AddDays(-15));
		using FilesystemDataStoreTableLog reader = fixture.CreateLog("reader");
		using CancellationTokenSource cancellation = new();
		fixture.Store.BeforeGet = async (path, token) =>
		{
			fixture.Store.Files.TryRemove(path, out _);
			await cancellation.CancelAsync();
		};

		await Assert.ThrowsAsync<OperationCanceledException>(() => reader.ReconcileLogEntriesAsync(cancellationToken: cancellation.Token));
	}

	private sealed class ReconcileFixture : IDisposable
	{
		private readonly string _root = Directory.CreateTempSubdirectory("reconcile-tests-").FullName;
		public TestObjectStore Store { get; } = new();
		public GCSettings GcSettings { get; } = new() { LastAccessCutoff = TimeSpan.FromDays(14) };

		public FilesystemDataStoreTableLog CreateLog(string directory)
		{
			DataStoreSettings settings = new() { RootDir = Path.Combine(_root, directory) };
			return new FilesystemDataStoreTableLog(Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == settings),
				Mock.Of<IOptionsMonitor<GCSettings>>(options => options.CurrentValue == GcSettings), Store,
				NullLogger<FilesystemDataStoreTableLog>.Instance, new KeyspaceId("reconcile"), TableType.Blob, "c4");
		}

		public void Dispose() => Directory.Delete(_root, recursive: true);
	}

	private sealed class TestObjectStore : IDataStoreObjectStore
	{
		public ConcurrentDictionary<string, (byte[] Data, DateTime Modified)> Files { get; } = new();
		public Func<string, CancellationToken, Task>? BeforeGet { get; set; }
		public int Deletes { get; private set; }

		public string AddSegment(DateTime modified)
		{
			string path = $"Objects/Blob/reconcile/c4/{DataStoreSegmentId.NewId()}.bulk";
			Files[path] = (new byte[] { 1, 2, 3 }, modified);
			return path;
		}

		public async Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token)
		{
			if (BeforeGet != null)
			{
				await BeforeGet(remotePath, token);
			}
			if (!Files.TryGetValue(remotePath, out (byte[] Data, DateTime Modified) file))
			{
				return false;
			}
			await File.WriteAllBytesAsync(localFile.FullName, file.Data, token);
			File.SetLastWriteTimeUtc(localFile.FullName, file.Modified);
			return true;
		}

		public async IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await Task.CompletedTask;
			foreach (KeyValuePair<string, (byte[] Data, DateTime Modified)> file in Files.ToArray())
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (file.Key.StartsWith(remotePath, StringComparison.Ordinal))
				{
					yield return new DataStoreFile(Path.GetFileName(file.Key), file.Value.Data.Length, file.Value.Modified);
				}
			}
		}

		public Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			if (Files.TryRemove(remotePath, out _))
			{
				Deletes++;
			}
			return Task.CompletedTask;
		}

		public Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken)
		{
			throw new InvalidOperationException("No uploads are expected from these readers.");
		}

		public async IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await Task.CompletedTask;
			cancellationToken.ThrowIfCancellationRequested();
			yield break;
		}
	}
}
