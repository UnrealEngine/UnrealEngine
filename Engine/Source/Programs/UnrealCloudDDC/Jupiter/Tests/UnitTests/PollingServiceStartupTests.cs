// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class PollingServiceStartupTests
{
	[TestMethod]
	public async Task TokenlessStartupOverrideStillRunsAsync()
	{
		await using LegacyService service = new();
		await service.StartAsync(default);
		Assert.IsTrue(service.Started);
	}

	[TestMethod]
	public async Task CancellationAwareOverrideReceivesCallerTokenAsync()
	{
		await using CancellableService service = new();
		using CancellationTokenSource cancellation = new();
		Task startup = service.StartAsync(cancellation.Token);
		Assert.AreEqual(cancellation.Token, service.Token);
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => startup.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsFalse(service.Started, "The cancellation-aware override replaces the tokenless hook.");
	}

	private class LegacyService : PollingService<object>
	{
		public bool Started { get; private set; }
		public LegacyService() : base("test", TimeSpan.FromHours(1), new object(), NullLogger.Instance)
		{
		}
		protected override bool ShouldStartPolling() => false;
		protected override Task OnStartingAsync(object state)
		{
			Started = true;
			return Task.CompletedTask;
		}
		public override Task<bool> OnPollAsync(object state, CancellationToken cancellationToken) => Task.FromResult(false);
	}

	private sealed class CancellableService : LegacyService
	{
		public CancellationToken Token { get; private set; }
		protected override Task OnStartingAsync(object state, CancellationToken cancellationToken)
		{
			Token = cancellationToken;
			return Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken).WaitAsync(TimeSpan.FromSeconds(10), CancellationToken.None);
		}
	}
}
