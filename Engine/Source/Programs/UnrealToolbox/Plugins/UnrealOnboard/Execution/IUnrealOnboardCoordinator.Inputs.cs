// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

partial interface IUnrealOnboardCoordinator
{
	Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct);
	Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct);
	Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct);
	Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct);
	OnboardInputDraft CreateRetryDraft(Journey journey);
}
