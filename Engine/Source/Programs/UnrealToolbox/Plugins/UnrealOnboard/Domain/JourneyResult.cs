// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>A terminal session result, available only after execution cleanup and final write attempts.</summary>
record JourneyResult(
	string JourneyId,
	JourneyState State,
	DateTimeOffset? EndedAt,
	IReadOnlyList<OnboardRequirement> Requirements,
	JourneyPersistenceStatus Persistence,
	IReadOnlyList<JourneyPersistenceFailure> PersistenceFailures);

enum JourneyPersistenceStatus { NotAttempted, Succeeded, Failed }

/// <summary>A failed persistence surface. Raw exception data and secrets are not part of the result.</summary>
record JourneyPersistenceFailure(string FileName, string Operation);
