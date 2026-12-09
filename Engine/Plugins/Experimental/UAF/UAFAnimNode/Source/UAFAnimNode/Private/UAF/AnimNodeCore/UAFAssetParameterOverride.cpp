// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFAssetParameterOverride.h"

#include "Containers/Array.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

namespace UE::UAF
{
	void FAssetParameterSource::Initialize(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterBindings* InOwnBindings, FUAFAssetInstance& InTarget)
	{
		// A rebuild can follow an Initialize that had bindings, and their bound entries must stop applying.
		Reset();

		const FAssetParameterOverrideScope* OverrideScope = Context.FindScoped<FAssetParameterOverrideScope>();
		TArray<int32> OverriddenVariableIndices;
		if (OverrideScope != nullptr && !OverrideScope->IsBarrier())
		{
			Override = OverrideScope;
			OverrideInstance.Initialize(*Override->Bindings, InTarget, Override->SourceVariablesOwner, {}, &OverriddenVariableIndices);
		}

		// An own entry that also wrote an overridden variable would replace the override whenever its binding updates.
		if (InOwnBindings != nullptr)
		{
			OwnInstance.Initialize(*InOwnBindings, InTarget, Context.GetVariablesOwner(), OverriddenVariableIndices);
		}
	}

	void FAssetParameterSource::Reset()
	{
		Override = nullptr;
		OwnInstance = FAssetParameterBindingsInstance();
		OverrideInstance = FAssetParameterBindingsInstance();
	}

	void FAssetParameterSource::Update(FUAFAnimGraphUpdateContext& Context, FUAFAssetInstance& InTarget) const
	{
		OwnInstance.Update(InTarget, Context.GetVariablesOwner());

		if (Override != nullptr)
		{
			OverrideInstance.Update(InTarget, Override->SourceVariablesOwner);
		}
	}
}
