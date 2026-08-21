// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Avalonia.Platform.Storage;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class DeployLegPickerTests
	{
		[Fact]
		public async Task Folder_picker_failure_is_reported_and_contained()
		{
			InvalidOperationException failure = new InvalidOperationException("Folder picker failed.");
			List<Exception> reported = new List<Exception>();

			string? path = await DeployLegView.PickRootAsync(
				() => Task.FromException<IReadOnlyList<IStorageFolder>>(failure),
				reported.Add);

			Assert.Null(path);
			Assert.Same(failure, Assert.Single(reported));
		}
	}
}
