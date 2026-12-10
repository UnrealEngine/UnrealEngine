// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace Jupiter.DataStore;

/// <summary>The selected record and whether its logical state changed; merging performs no storage writes.</summary>
/// <param name="Record">Selected record, retaining the selected input's payload or metadata projection.</param>
/// <param name="WriteRequired">Whether a normal data-log write is required to preserve the merged state.</param>
public readonly record struct DataStoreMergeResult<T>(T Record, bool WriteRequired);
