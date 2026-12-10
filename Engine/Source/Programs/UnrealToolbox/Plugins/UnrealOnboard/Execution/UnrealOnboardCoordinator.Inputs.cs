// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

sealed partial class UnrealOnboardCoordinator
{
	readonly OnboardInputPreparation? _inputPreparation;

	OnboardInputPreparation Inputs => _inputPreparation
		?? throw new InvalidOperationException("Onboard input preparation is not registered.");

	/// <summary>Resolves a package once. The returned draft retains that exact package for preparation.</summary>
	public Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct)
		=> RunOwnedAsync(async token =>
		{
			TravelPackage package = await ResolveAsync(identifier, token).ConfigureAwait(false);
			return await Inputs.DescribeAsync(new OnboardInputDraft(package), token).ConfigureAwait(false);
		}, ct);

	public Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct)
	{
		OnboardInputDraft copy = draft.Copy();
		return RunOwnedAsync(token => Inputs.DescribeAsync(copy, token), ct);
	}

	public Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct)
	{
		OnboardInputDraft copy = draft.Copy();
		return RunOwnedAsync(token => Inputs.PrepareAsync(this, copy, token), ct);
	}

	/// <summary>Transfers a prepared operation to this runtime once, atomically with stopping.</summary>
	public Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct)
	{
		lock (_gate)
		{
			ct.ThrowIfCancellationRequested();
			if (_stopping)
			{
				throw new InvalidOperationException("Onboard is stopping and cannot accept another journey.");
			}
			if (!ReferenceEquals(prepared.Owner, this))
			{
				throw new InvalidOperationException("The prepared operation belongs to a different Onboard runtime.");
			}
			if (prepared.Consumed)
			{
				throw new InvalidOperationException("The prepared operation has already been accepted.");
			}
			prepared.Context.ProtectInputs();
			TravelPackage package = prepared.Draft.Package;
			Journey journey = new Journey(Guid.NewGuid().ToString("N"), package.Label ?? package.Identifier,
				package, prepared.Context, prepared.Legs, _logger);
			prepared.Consumed = true;
			Enqueue(journey);
			return journey;
		}
	}

	public OnboardInputDraft CreateRetryDraft(Journey journey) => OnboardInputPreparation.CreateRetryDraft(journey);
}
