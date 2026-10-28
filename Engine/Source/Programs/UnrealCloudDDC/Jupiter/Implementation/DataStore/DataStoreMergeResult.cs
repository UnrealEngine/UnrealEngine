// Copyright Epic Games, Inc. All Rights Reserved.

namespace Jupiter.DataStore;

/// <summary>The selected record and whether its logical state changed; merging performs no storage writes.</summary>
/// <param name="Record">Selected record, retaining the selected input's payload or metadata projection.</param>
/// <param name="WriteRequired">Whether a normal data-log write is required to preserve the merged state.</param>
public readonly record struct DataStoreMergeResult<T>(T Record, bool WriteRequired);
