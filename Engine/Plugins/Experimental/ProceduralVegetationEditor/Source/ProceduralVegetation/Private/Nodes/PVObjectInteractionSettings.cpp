// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nodes/PVObjectInteractionSettings.h"

#include "DataTypes/PVGrowthData.h"
#include "Engine/StaticMesh.h"

#include "Helpers/PVUtilities.h"

#include "Implementations/PVObjectInteraction.h"
#include "PVCommon.h"

FPCGDataTypeIdentifier UPVObjectInteractionSettings::GetInputPinTypeIdentifier() const
{
	return PV::Types::SkeletonFamilyInput();
}

FPCGDataTypeIdentifier UPVObjectInteractionSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};
}

FPCGElementPtr UPVObjectInteractionSettings::CreateElement() const
{
	return MakeShared<FPVObjectInteractionElement>();
}

bool FPVObjectInteractionElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVObjectInteractionElement::ExecuteInternal);

	check(InContext);

	const UPVObjectInteractionSettings* InputSettings = InContext->GetInputSettings<UPVObjectInteractionSettings>();
	check(InputSettings);

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (!Inputs.IsEmpty())
	{
		if (const UPVData* InputData = Cast<UPVData>(Inputs[0].Data))
		{
			// Cloned before the edit because the out object must already exist when the loop debugger latches onto it.
			UPVData* OutManagedArrayCollectionData = InputData->CloneWithCollection(InContext, FManagedArrayCollection(InputData->GetCollection()));
			FManagedArrayCollection& OutCollection = OutManagedArrayCollectionData->GetCollection();

#if WITH_EDITORONLY_DATA
			PVE_LOOP_DEBUG_INIT(InputSettings, LoopDebugStepper, OutManagedArrayCollectionData);
#endif

			for (const auto& Collider : InputSettings->ObjectInteractionSettings.Colliders)
			{
				PVE_OUTER_LOOP_DEBUG_CHECK(break);

				FPVObjectInteraction::ObjectInteraction(OutCollection, Collider);
			}

			InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);

			PVE_LOOP_DEBUG_END();
		}
	}

	return true;
}

#if WITH_EDITOR
FLinearColor UPVObjectInteractionSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::PostGrowthModifiers;
}

FText UPVObjectInteractionSettings::GetCategoryOverride() const
{
	return PV::Categories::PostGrowthModifiers;
}

EPCGChangeType UPVObjectInteractionSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	if (InPropertyName == GET_MEMBER_NAME_CHECKED(FPVColliderParams, Opacity)
	|| InPropertyName == GET_MEMBER_NAME_CHECKED(FPVColliderParams, bTranslucent)
	)
	{
		return EPCGChangeType::Cosmetic;
	}
	
	return Super::GetChangeTypeForProperty(InPropertyName);
}

#endif
