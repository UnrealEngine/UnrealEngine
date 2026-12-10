// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading.Tasks;
using Jupiter.Implementation;
using Microsoft.AspNetCore.Http;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreRequestPolicyTests
{
	[TestMethod]
	[DataRow(null, false)]
	[DataRow("true", true)]
	[DataRow(" TrUe ", true)]
	[DataRow("false", false)]
	[DataRow(" FALSE ", false)]
	[DataRow("", false)]
	[DataRow("true,false", false)]
	[DataRow("true,true", false)]
	[DataRow("1", false)]
	public void HeaderSelectsDataStoreOnlyWhenTrue(string? value, bool expected)
	{
		DefaultHttpContext context = new DefaultHttpContext();
		if (value != null)
		{
			context.Request.Headers[CommonHeaders.ForceDataStore] = value;
		}
		DataStoreRequestPolicy policy = new DataStoreRequestPolicy(Mock.Of<IHttpContextAccessor>(accessor => accessor.HttpContext == context));
		Assert.AreEqual(expected, policy.UseDataStore);
	}

	[TestMethod]
	public void MissingContextUsesNormalBackend()
	{
		Assert.IsFalse(new DataStoreRequestPolicy(new HttpContextAccessor()).UseDataStore);
	}

	[TestMethod]
	public async Task SingletonPolicyDoesNotLeakBetweenConcurrentRequestsAsync()
	{
		HttpContextAccessor contexts = new HttpContextAccessor();
		DataStoreRequestPolicy policy = new DataStoreRequestPolicy(contexts);
		TaskCompletionSource forcedReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource normalReady = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		await Task.WhenAll(RunAsync(true, forcedReady, normalReady.Task), RunAsync(false, normalReady, forcedReady.Task)).WaitAsync(TimeSpan.FromSeconds(10));
		Assert.IsFalse(policy.UseDataStore);

		async Task RunAsync(bool requested, TaskCompletionSource ready, Task otherReady)
		{
			contexts.HttpContext = new DefaultHttpContext();
			contexts.HttpContext.Request.Headers[CommonHeaders.ForceDataStore] = requested.ToString();
			try
			{
				ready.SetResult();
				await otherReady;
				await Task.Yield();
				Assert.AreEqual(requested, policy.UseDataStore);
			}
			finally
			{
				contexts.HttpContext = null;
			}
		}
	}
}
