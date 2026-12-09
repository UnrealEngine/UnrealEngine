// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyAnimInfoModule.h"
#include "RelativeBodyAnimAttributes.h"
#include "RelativeBodyBlendOps.h"
#include "Animation/AttributeTypes.h"

#define LOCTEXT_NAMESPACE "RelativeBodyAnimInfoModule"

void FRelativeBodyAnimInfoModule::StartupModule()
{
	UE::Anim::AttributeTypes::RegisterTypeWithOperator<FRelativeBodyGraphData, FRelativeBodyGraphDataBlend>();
	UE::Anim::AttributeTypes::RegisterTypeWithOperator<FRelativeBodyFrameData, FRelativeBodyFrameDataBlend>();
	UE::Anim::AttributeTypes::RegisterTypeWithOperator<FRelativeBodyAnnotationRef, FRelativeBodyAnnotationRefBlend>();
}

void FRelativeBodyAnimInfoModule::ShutdownModule()
{
	UE::Anim::AttributeTypes::UnregisterType<FRelativeBodyGraphData>();
	UE::Anim::AttributeTypes::UnregisterType<FRelativeBodyFrameData>();
	UE::Anim::AttributeTypes::UnregisterType<FRelativeBodyAnnotationRef>();
}

#undef LOCTEXT_NAMESPACE
    
IMPLEMENT_MODULE(FRelativeBodyAnimInfoModule, RelativeBodyAnimInfo)