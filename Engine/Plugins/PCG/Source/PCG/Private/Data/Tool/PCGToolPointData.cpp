// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/Tool/PCGToolPointData.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Helpers/PCGDynamicTrackingHelpers.h"

#include "Logging/StructuredLog.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

#if WITH_EDITOR
void FPCGInteractiveToolWorkingData_PointArrayData::InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context)
{
	GeneratedPointData = NewObject<UPCGPointArrayData>(Context.OwningPCGComponent.Get());
}

void FPCGInteractiveToolWorkingData_PointArrayData::OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (!OnToolStartPointArray)
	{
		OnToolStartPointArray = Cast<UPCGPointArrayData>(StaticDuplicateObject(GeneratedPointData, GetTransientPackage()));
	}

	Super::OnToolStart(Context);
}

void FPCGInteractiveToolWorkingData_PointArrayData::OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (OnToolStartPointArray != nullptr)
	{
		// We'd expect no relationship between the generated point data on tool cancel, but we'll make sure this is correct here.
		GeneratedPointData = Cast<UPCGPointArrayData>(StaticDuplicateObject(OnToolStartPointArray, Context.OwningPCGComponent.Get()));

		FPropertyChangedEvent EmptyPropertyChangedEvent(nullptr);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(GeneratedPointData, EmptyPropertyChangedEvent);
	}

	Super::OnToolCancel(Context);
}

void FPCGInteractiveToolWorkingData_PointArrayData::OnToolShutdown(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (OnToolStartPointArray)
	{
		OnToolStartPointArray->MarkAsGarbage();
		OnToolStartPointArray = nullptr;
	}

	Super::OnToolShutdown(Context);
}

void FPCGInteractiveToolWorkingData_PointArrayData::OnResetToolDataRequested(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (GeneratedPointData)
	{
		GeneratedPointData->SetNumPoints(0);

		FPropertyChangedEvent EmptyPropertyChangedEvent(nullptr);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(GeneratedPointData, EmptyPropertyChangedEvent);
	}
}
#endif // WITH_EDITOR

void FPCGInteractiveToolWorkingData_PointArrayData::InitializeRuntimeElementData(FPCGContext* Context) const
{
	Super::InitializeRuntimeElementData(Context);

	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	FPCGTaggedData& Output = Outputs.Emplace_GetRef();

	if (GeneratedPointData)
	{
#if WITH_EDITOR
		// Implementation note - we duplicate here to make sure we are not preserving the parent, because it might still change, which would cause issues.
		check(IsInGameThread());
		Output.Data = Cast<UPCGData>(StaticDuplicateObject(GeneratedPointData, GetTransientPackage()));
#else
		Output.Data = GeneratedPointData->DuplicateData(Context);
#endif

#if WITH_EDITOR
		FPCGSelectionKey Key = FPCGSelectionKey::CreateFromObjectPtr(GeneratedPointData);
		FPCGDynamicTrackingHelper::AddSingleDynamicTrackingKey(Context, MoveTemp(Key), false);
#endif
	}
}

bool FPCGInteractiveToolWorkingData_PointArrayData::IsValid() const
{
	return GeneratedPointData != nullptr;
}

UPCGPointArrayData* FPCGInteractiveToolWorkingData_PointArrayData::GetPointArrayData() const
{
	return GeneratedPointData;
}