// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData(unchecked((int)0x80070020))]
		[InlineData(unchecked((int)0x80070021))]
		[InlineData(unchecked((int)0x80070497))]
		public async Task CatalogStateCommitRetriesSafeWindowsErrors(int hresult)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows replacement error codes.");
			DirectoryReference.CreateDirectory(_tempRoot);
			byte[] before = Encoding.UTF8.GetBytes("""{"autoUpdate":false,"items":[]}""");
			byte[] after = Encoding.UTF8.GetBytes("""{"autoUpdate":true,"items":[]}""");
			FileReference.WriteAllBytes(_configFile, before);
			string incoming = _configFile.FullName + ".incoming";
			File.WriteAllBytes(incoming, after);
			int attempts = 0;
			void Commit()
			{
				if (++attempts == 1)
				{
					throw new IOException("Replacement is temporarily blocked.", hresult);
				}
				File.Replace(incoming, _configFile.FullName, null);
			}

			await ToolCatalog.CommitStateFileAsync(Commit, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));

			Assert.True(attempts > 1);
			Assert.Equal(after, FileReference.ReadAllBytes(_configFile));
			Assert.False(File.Exists(incoming));
		}

		[Fact]
		public async Task CatalogStateCommitPreservesFilesAfterPersistentRemoveFailure()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows replacement error codes.");
			DirectoryReference.CreateDirectory(_tempRoot);
			byte[] before = Encoding.UTF8.GetBytes("""{"autoUpdate":false,"items":[]}""");
			byte[] after = Encoding.UTF8.GetBytes("""{"autoUpdate":true,"items":[]}""");
			FileReference.WriteAllBytes(_configFile, before);
			string incoming = _configFile.FullName + ".incoming";
			File.WriteAllBytes(incoming, after);
			IOException failure = new IOException("Unable to remove the file to be replaced.", unchecked((int)0x80070497));
			bool blocked = true;
			int attempts = 0;
			void Commit()
			{
				attempts++;
				if (blocked)
				{
					throw failure;
				}
				File.Replace(incoming, _configFile.FullName, null);
			}

			Assert.Same(failure, await Assert.ThrowsAsync<IOException>(() =>
				ToolCatalog.CommitStateFileAsync(Commit, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))));
			Assert.True(attempts > 1);
			Assert.Equal(before, FileReference.ReadAllBytes(_configFile));
			Assert.Equal(after, File.ReadAllBytes(incoming));

			blocked = false;
			await ToolCatalog.CommitStateFileAsync(Commit, CancellationToken.None);
			Assert.Equal(after, FileReference.ReadAllBytes(_configFile));
			Assert.False(File.Exists(incoming));
		}

		[Theory]
		[InlineData("access")]
		[InlineData("io")]
		[InlineData("move-replacement")]
		[InlineData("move-replacement-2")]
		[InlineData("programming")]
		[InlineData("cancellation")]
		public async Task CatalogStateCommitPropagatesOtherFailures(string failureKind)
		{
			Exception failure = failureKind switch
			{
				"access" => new UnauthorizedAccessException("Access denied."),
				"io" => new IOException("Other I/O failure."),
				"move-replacement" => new IOException("Unable to move replacement.", unchecked((int)0x80070498)),
				"move-replacement-2" => new IOException("Unable to move replacement.", unchecked((int)0x80070499)),
				"programming" => new InvalidOperationException("Invalid state."),
				"cancellation" => new OperationCanceledException(),
				_ => throw new ArgumentException("Unknown failure.", nameof(failureKind)),
			};
			int attempts = 0;
			void Commit()
			{
				attempts++;
				throw failure;
			}

			Assert.Same(failure, await Record.ExceptionAsync(() => ToolCatalog.CommitStateFileAsync(Commit, CancellationToken.None)));
			Assert.Equal(1, attempts);
		}

		[Fact]
		public async Task CatalogStateCommitCancellationStopsPendingRetry()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows replacement error codes.");
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			int attempts = 0;
			void Commit()
			{
				attempts++;
				cancellation.Cancel();
				throw new IOException("Unable to remove the file to be replaced.", unchecked((int)0x80070497));
			}

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() =>
				ToolCatalog.CommitStateFileAsync(Commit, cancellation.Token).WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.Equal(1, attempts);
		}

		[Fact]
		public async Task CatalogStateCommitDoesNotRunAfterCancellation()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			bool committed = false;

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() =>
				ToolCatalog.CommitStateFileAsync(() => committed = true, cancellation.Token));
			Assert.False(committed);
		}

		[Fact]
		public async Task CatalogStateSavePreservesSnapshotsAfterPersistentReaderLease()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file sharing.");
			byte[] before = Encoding.UTF8.GetBytes("""{"autoUpdate":false,"items":[]}""");
			byte[] after = Encoding.UTF8.GetBytes("""{"autoUpdate":true,"items":[]}""");
			byte[] latest = Encoding.UTF8.GetBytes("""{"autoUpdate":true,"items":[{"id":"after-lease","name":"Latest","description":""}]}""");
			await ToolCatalog.WriteStateFileAsync(_configFile, before, NullLogger.Instance, CancellationToken.None);
			FileReference backup = ToolCatalog.GetStateBackupFile(_configFile);

			using (FileStream reader = new FileStream(_configFile.FullName, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				IOException failure = await Assert.ThrowsAsync<IOException>(() =>
					ToolCatalog.WriteStateFileAsync(_configFile, after, NullLogger.Instance, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(unchecked((int)0x80070020), failure.HResult);
				Assert.Equal(before, FileReference.ReadAllBytes(_configFile));
				Assert.Equal(after, FileReference.ReadAllBytes(backup));
				Assert.True(ToolCatalog.HasValidStateBackup(_configFile));
			}

			await ToolCatalog.WriteStateFileAsync(_configFile, latest, NullLogger.Instance, CancellationToken.None);
			Assert.Equal(latest, FileReference.ReadAllBytes(_configFile));
			Assert.Equal(latest, FileReference.ReadAllBytes(backup));
			Assert.True(ToolCatalog.HasValidStateBackup(_configFile));
			Assert.Equal(2, Directory.GetFiles(_tempRoot.FullName).Length);
		}
	}
}
