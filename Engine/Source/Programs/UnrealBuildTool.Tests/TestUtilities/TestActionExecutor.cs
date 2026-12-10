// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool.Tests.TestUtilities;

/// <summary>
/// Executor that runs no actions and counts how many times its resources are released.
/// </summary>
internal sealed class TestActionExecutor : ActionExecutor
{
	/// <summary>
	/// Creates the executor.
	/// </summary>
	public TestActionExecutor()
		: base(new TestLogger())
	{
	}

	/// <inheritdoc/>
	public override string Name => "Test";

	/// <summary>
	/// Number of times DisposeAsyncCore has run.
	/// </summary>
	public int DisposeCount { get; private set; }

	/// <inheritdoc/>
	public override Task<bool> ExecuteActionsAsync(IEnumerable<LinkedAction> actionsToExecute, ILogger logger) => Task.FromResult(true);

	/// <inheritdoc/>
	public override TelemetryExecutorEvent? GetTelemetryEvent() => null;

	/// <inheritdoc/>
	protected override ValueTask DisposeAsyncCore()
	{
		DisposeCount++;
		return base.DisposeAsyncCore();
	}
}
