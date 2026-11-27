// Copyright Epic Games, Inc. All Rights Reserved.

using Xunit;

namespace UnrealToolbox.Tests;

/// <summary>
/// Runs the test classes with Avalonia tests one at a time, after the parallel tests. Before each Avalonia test the
/// headless runner resets the process-wide UI dispatcher, and whichever thread uses it next takes it over.
/// </summary>
[CollectionDefinition(Name, DisableParallelization = true)]
public sealed class AvaloniaDispatcherCollection
{
	/// <summary>
	/// The collection's name, for <see cref="CollectionAttribute"/>.
	/// </summary>
	public const string Name = "Avalonia dispatcher";
}
