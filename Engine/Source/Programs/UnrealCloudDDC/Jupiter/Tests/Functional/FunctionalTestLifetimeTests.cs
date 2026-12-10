// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Functional
{
	[TestClass]
	public class FunctionalTestLifetimeTests
	{
		private sealed class Fixture : FunctionalTestBase
		{
			public IHost Own(IHost host) => TrackHost(host);
		}

		[TestMethod]
		public async Task FailedStartupStillStopsAndDisposesTheHostAsync()
		{
			Fixture fixture = new Fixture();
			Mock<IHost> host = new Mock<IHost>();
			host.Setup(h => h.StartAsync(It.IsAny<CancellationToken>())).ThrowsAsync(new InvalidOperationException("Startup failed"));
			host.Setup(h => h.StopAsync(It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => fixture.Own(host.Object).StartAsync());

			await fixture.CleanupHostsAsync();
			await fixture.CleanupHostsAsync();

			host.Verify(h => h.StopAsync(It.IsAny<CancellationToken>()), Times.Once);
			host.Verify(h => h.Dispose(), Times.Once);
		}

		[TestMethod]
		public async Task FailedStopStillDisposesEveryHostAsync()
		{
			Fixture fixture = new Fixture();
			Mock<IHost> first = new Mock<IHost>();
			first.Setup(h => h.StopAsync(It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
			Mock<IHost> second = new Mock<IHost>();
			second.Setup(h => h.StopAsync(It.IsAny<CancellationToken>())).ThrowsAsync(new InvalidOperationException("Stop failed"));
			Mock<IAsyncDisposable> asyncSecond = second.As<IAsyncDisposable>();
			asyncSecond.Setup(h => h.DisposeAsync()).Returns(ValueTask.CompletedTask);
			fixture.Own(first.Object);
			fixture.Own(second.Object);

			await Assert.ThrowsExactlyAsync<AggregateException>(() => fixture.CleanupHostsAsync());
			await fixture.CleanupHostsAsync();

			first.Verify(h => h.StopAsync(It.IsAny<CancellationToken>()), Times.Once);
			first.Verify(h => h.Dispose(), Times.Once);
			asyncSecond.Verify(h => h.DisposeAsync(), Times.Once);
			second.Verify(h => h.Dispose(), Times.Never);
		}
	}
}
