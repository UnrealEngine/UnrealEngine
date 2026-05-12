// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia;
using Avalonia.Headless.XUnit;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Sanity tests that prove the UnrealToolbox.Tests pipeline is wired correctly.
	/// One plain xUnit fact (no Avalonia required) and one [AvaloniaFact] that asserts the
	/// headless platform is initialized. If either of these regresses, no UI-level assertion
	/// in the rest of the suite is trustworthy.
	/// </summary>
	public class SmokeTests
	{
		[Fact]
		public void PipelineRunsXUnitTests()
		{
			Assert.True(true);
		}

		[AvaloniaFact]
		public void PipelineHeadlessAvaloniaConfigured()
		{
			Assert.NotNull(Application.Current);
		}
	}
}
