// Copyright Epic Games, Inc. All Rights Reserved.


#include "Layers/LayeringEditorUtils.h"

#define LOCTEXT_NAMESPACE "LayeringEditorUtils"

namespace UE::UAF::LayeringEditor
{
	bool FUAFLayeringEditorUtils::IsProviderSupportedOnLayer(const Layering::ESupportedLayers SupportedLayers, const bool bIsBaseLayer)
	{
		switch (SupportedLayers)
		{
		case Layering::ESupportedLayers::BaseLayerOnly:
			return bIsBaseLayer;

		case Layering::ESupportedLayers::AllLayersExceptBase:
			return !bIsBaseLayer;

		case Layering::ESupportedLayers::AllLayers:
		default:
			return true;
		}
	}

	FText FUAFLayeringEditorUtils::GetAdditiveCounterpartLabel(const EUAFMakeDynamicAdditivePoseRole LayerRole)
	{
		return LayerRole == EUAFMakeDynamicAdditivePoseRole::Source
			? LOCTEXT("AdditiveCounterpartBaseLabel", "Base Input Pose")
			: LOCTEXT("AdditiveCounterpartSourceLabel", "Source Input Pose");
	}

	FText FUAFLayeringEditorUtils::GetAdditiveCounterpartToolTip(const EUAFMakeDynamicAdditivePoseRole LayerRole)
	{
		return LayerRole == EUAFMakeDynamicAdditivePoseRole::Source
			? LOCTEXT("AdditiveCounterpartBaseToolTip", "The cached pose supplies the Base. This layer is the Source. Additive = This Layer − Base.")
			: LOCTEXT("AdditiveCounterpartSourceToolTip", "The cached pose supplies the Source. This layer is the Base. Additive = Source − This Layer.");
	}
}

#undef LOCTEXT_NAMESPACE
