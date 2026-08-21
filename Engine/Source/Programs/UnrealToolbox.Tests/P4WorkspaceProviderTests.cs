// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class P4WorkspaceProviderTests
	{
		[Fact]
		public async Task Precancelled_request_does_not_require_ambient_Perforce()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			P4WorkspaceProvider provider = new P4WorkspaceProvider(NullLogger<P4WorkspaceProvider>.Instance);

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => provider.GetWorkspacesAsync(cancellation.Token));
		}
	}
}
