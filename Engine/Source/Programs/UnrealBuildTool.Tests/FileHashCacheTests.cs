// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

[TestClass]
public class FileHashCacheTests
{
	[TestMethod]
	public async Task TestSaveAllWaitsForOutstandingWritesAsync()
	{
		DirectoryReference root = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), Guid.NewGuid().ToString());
		DirectoryReference.CreateDirectory(root);
		try
		{
			FileItem fileItem = FileItem.GetItemByFileReference(FileReference.Combine(root, "Written.txt"));
			FileHashCache cache = new(warnOnNoPartition: false, backupModifiedFiles: false);
			cache.MountAll(root, NullLogger.Instance);

			// The write locks its FileItem, so holding that lock keeps the write outstanding while SaveAllAsync starts. Nothing
			// is awaited while the lock is held, because Monitor locks must be released on the thread that took them.
			Task saveTask;
			Monitor.Enter(fileItem);
			try
			{
				Task writeTask = cache.WriteFileIfChangedAsync(fileItem, "Contents", NullLogger.Instance, allowAsync: true);
				Assert.IsFalse(writeTask.IsCompleted, "The write finished while its FileItem was locked");
				saveTask = cache.SaveAllAsync(NullLogger.Instance);
				Assert.IsFalse(saveTask.IsCompleted, "SaveAllAsync finished while a write was outstanding");
			}
			finally
			{
				Monitor.Exit(fileItem);
			}
			await saveTask.WaitAsync(TimeSpan.FromSeconds(30));

			FileHashCache reloaded = new(warnOnNoPartition: false, backupModifiedFiles: false);
			reloaded.MountAll(root, NullLogger.Instance);
			Assert.IsTrue(reloaded.TryGetHash(fileItem, NullLogger.Instance, out _), "The saved cache is missing the write's entry");
		}
		finally
		{
			DirectoryReference.Delete(root, true);
		}
	}
}
