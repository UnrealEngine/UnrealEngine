// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodes/UAFParameterizedAssetPlayerNode.h"

#include "AnimNextRigVMAsset.h"
#include "UAF/AnimNodes/UAFAssetParameterOverrideNode.h"

#if WITH_EDITORONLY_DATA
#include "UAF/AnimNodes/IUAFAnimNodeDescValidationSink.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFParameterizedAssetPlayerNode)

#define LOCTEXT_NAMESPACE "UAFParameterizedAssetPlayerNode"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFParameterizedAssetPlayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		// The Asset Player builds inside the scope of the override node, so the asset it plays takes the parameters.
		// The qualified call builds the Asset Player of this desc, not another node of this type.
		return MakeAnimNode<FUAFAssetParameterOverrideNode>(Context, Parameters, [this](FUAFAnimGraphUpdateContext& InContext)
		{
			return FUAFAssetPlayerNodeDesc::CreateInstance(InContext);
		});
	}

	void* FUAFParameterizedAssetPlayerNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
	{
		if (Id == IAnimNodeDescHasParameterBindings::InterfaceId)
		{
			return static_cast<IAnimNodeDescHasParameterBindings*>(this);
		}

		return FUAFAssetPlayerNodeDesc::GetInterface(Id, VisitorStack);
	}

#if WITH_EDITORONLY_DATA
	void FUAFParameterizedAssetPlayerNodeDesc::Validate(IUAFAnimNodeDescValidationSink& Sink) const
	{
		FUAFAssetPlayerNodeDesc::Validate(Sink);

		if (Signature == nullptr)
		{
			Sink.AddWarning(LOCTEXT("NoSignature", "@@ has no Signature, so it supplies no parameters."));
		}
	}
#endif

#if WITH_EDITOR
	const UUAFRigVMAsset* FUAFParameterizedAssetPlayerNodeDesc::GetParameterBindingsAsset() const
	{
		return Signature;
	}

	bool FUAFParameterizedAssetPlayerNodeDesc::RefreshParameterBindings(TArray<FName>* OutDroppedBindings)
	{
		return Parameters.Refresh(Signature, OutDroppedBindings);
	}
#endif
}

#undef LOCTEXT_NAMESPACE
