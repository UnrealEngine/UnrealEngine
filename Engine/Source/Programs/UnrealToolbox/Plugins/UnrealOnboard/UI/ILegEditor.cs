// Copyright Epic Games, Inc. All Rights Reserved.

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
