// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class RequestDisposalCollectionTests
{
	[TestMethod]
	public async Task DisposalContinuesAfterFailuresAndDoesNotRepeatAsync()
	{
		RequestDisposalCollection resources = new RequestDisposalCollection();
		List<int> disposed = new List<int>();
		for (int i = 0; i < 4; i++)
		{
			int index = i;
			Mock<IAsyncDisposable> resource = new Mock<IAsyncDisposable>();
			resource.Setup(value => value.DisposeAsync()).Returns(async () =>
			{
				await Task.Yield();
				disposed.Add(index);
				if (index % 2 == 1)
				{
					throw new IOException("Download cleanup failed");
				}
			});
			await resources.AddAsync(resource.Object);
		}

		AggregateException exception = await Assert.ThrowsExactlyAsync<AggregateException>(async () => await resources.DisposeAsync());
		Assert.HasCount(2, exception.InnerExceptions);
		CollectionAssert.AreEqual(new[] { 3, 2, 1, 0 }, disposed);
		await resources.DisposeAsync();
		Assert.HasCount(4, disposed);
	}

	[TestMethod]
	public async Task ResourcesArrivingDuringOrAfterCleanupAreDisposedAsync()
	{
		RequestDisposalCollection resources = new RequestDisposalCollection();
		TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IAsyncDisposable> slowResource = new Mock<IAsyncDisposable>();
		slowResource.Setup(value => value.DisposeAsync()).Returns(async () =>
		{
			started.SetResult();
			await release.Task;
		});
		await resources.AddAsync(slowResource.Object);
		Task cleanup = resources.DisposeAsync().AsTask();
		try
		{
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Mock<IAsyncDisposable> during = new Mock<IAsyncDisposable>();
			during.Setup(value => value.DisposeAsync()).Returns(ValueTask.CompletedTask);
			await resources.AddAsync(during.Object);
			during.Verify(value => value.DisposeAsync(), Times.Once);
		}
		finally
		{
			release.SetResult();
		}
		await cleanup;

		Mock<IAsyncDisposable> after = new Mock<IAsyncDisposable>();
		after.Setup(value => value.DisposeAsync()).Returns(ValueTask.CompletedTask);
		await resources.AddAsync(after.Object);
		after.Verify(value => value.DisposeAsync(), Times.Once);
		slowResource.Verify(value => value.DisposeAsync(), Times.Once);
	}
}
