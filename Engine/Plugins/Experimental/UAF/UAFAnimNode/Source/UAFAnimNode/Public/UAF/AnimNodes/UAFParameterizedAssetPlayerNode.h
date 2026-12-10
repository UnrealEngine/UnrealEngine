// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAF/AnimNodes/UAFAssetPlayerNode.h"

#include "UAFParameterizedAssetPlayerNode.generated.h"

#define UE_API UAFANIMNODE_API

class UUAFRigVMAsset;

namespace UE::UAF
{
	/**
	 * An Asset Player wrapped in an Asset Parameter Override, as one node.
	 * Plays the object that Asset resolves to, such as an Anim Tree bound to a variable or a Chooser that selects one,
	 * and supplies values for the Parameter variables of the asset that is played.
	 * An entry applies only when the played asset has a Parameter variable of the same name and type.
	 */
	USTRUCT(DisplayName = "Parameterized Asset Player")
	struct FUAFParameterizedAssetPlayerNodeDesc : public FUAFAssetPlayerNodeDesc
#if CPP
, public IAnimNodeDescHasParameterBindings
#endif
	{
		GENERATED_BODY()

#if WITH_EDITORONLY_DATA
		/**
		 * The asset whose Parameter variables the parameters mirror.
		 * The assets that Asset resolves to should declare the same parameters.
		 * Editor only, so a cooked build doesn't load it.
		 */
		UPROPERTY(EditAnywhere, Category = Properties)
		TObjectPtr<UUAFRigVMAsset> Signature;
#endif

		/** Values for the Parameter variables of Signature, applied to the played asset. */
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FUAFAssetParameterBindings Parameters;

		// FUAFAnimNodeDesc impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack) override;

#if WITH_EDITORONLY_DATA
		/** Warns when there is no Signature, because the node then supplies no parameters. */
		UE_API virtual void Validate(IUAFAnimNodeDescValidationSink& Sink) const override;
#endif

		// IAnimNodeDescHasParameterBindings impl
		[[nodiscard]] virtual const FUAFAssetParameterBindings& GetParameterBindings() const override
		{
			return Parameters;
		}

#if WITH_EDITOR
		UE_API virtual const UUAFRigVMAsset* GetParameterBindingsAsset() const override;
		UE_API virtual bool RefreshParameterBindings(TArray<FName>* OutDroppedBindings = nullptr) override;
#endif
	};
}

#undef UE_API
