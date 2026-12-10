// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Editable form state. Shared preparation validates accepted deploy input.</summary>
interface ILegEditor : INotifyPropertyChanged
{
	bool IsValid { get; }
	bool IsInputProperty(string? propertyName) => true;
	Task<bool> ValidateAsync(CancellationToken ct) => Task.FromResult(IsValid);
	void SeedContext(IFlightPlanContext context);
	bool TryRestoreInputs(IReadOnlyFlightPlanContext context) => false;
}

/// <summary>A declaration and the form section that collects its input.</summary>
record FlightPlanLeg(DeclaredLeg Declaration, ILegEditor Instance);
