// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

partial interface IUnrealOnboardCoordinator
{
	Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct);
	Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct);
	Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct);
	Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct);
	OnboardInputDraft CreateRetryDraft(Journey journey);
}
