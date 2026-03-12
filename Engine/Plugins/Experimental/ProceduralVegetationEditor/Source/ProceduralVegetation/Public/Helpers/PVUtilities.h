// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "DataTypes/PVData.h"

#include "Facades/PVRenderingFacade.h"

#include "PVUtilities.generated.h"

class UInstancedStaticMeshComponent;
class UMeshComponent;
class FFoliageFacade;
class AActor;
struct FAssetData;
struct FPVExportParams;

namespace PV::Utilities
{
	bool PROCEDURALVEGETATION_API DebugModeEnabled();

	DECLARE_DELEGATE_OneParam(FFoliageComponentCreatedCallback, UMeshComponent*);

	void PROCEDURALVEGETATION_API AddFoliageInstancesToActor(const Facades::FFoliageFacade& InFoliageFacade, AActor* InActor,
	                                                         TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);
	void PROCEDURALVEGETATION_API AddFoliageInstances(const Facades::FFoliageFacade& InFoliageFacade, const UObject* InParent,
	                                                  FFoliageComponentCreatedCallback InCallback,
	                                                  TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap);

	bool PROCEDURALVEGETATION_API ValidateAssetPathAndName(const FString& MeshName, const FString& Path, UClass* InClass, FString& OutError);

	bool IsFileNameValid(FName FileName, FText& Reason);
	bool PROCEDURALVEGETATION_API DoesConflictingPackageExist(const FString& PackageName, UClass* InClass);
	bool PackageExists(const FString& LongPackageName, UClass* AssetClass);
	int32 PROCEDURALVEGETATION_API GetMeshTriangles(const FString InMeshPath);
	FLinearColor PROCEDURALVEGETATION_API GetRandomHueColor(float Alpha);

	bool PROCEDURALVEGETATION_API IsValidGrowthData(const FManagedArrayCollection& Collection);

	template <typename T>
	TArray<T> LerpArrayElements(const TArray<T>& InArray1, const TArray<T>& InArray2, const float Alpha);

	int32 AddInterpolatedPointToCollection(FManagedArrayCollection& OutCollection, const int32 CurrentPointIndex, const int32 NextPointIndex,
	                                  const float Alpha, const int32 BudNumber, float NjordPixelIdx=-1.0f);
}

USTRUCT()
struct FLoopDebugStepper
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Loop Debug", meta=(InlineEditConditionToggle))
	bool bDebug = false;

	UPROPERTY(EditAnywhere, Category="Loop Debug")
	mutable bool bDebugFocus = false;

	UPROPERTY(EditAnywhere, Category="Loop Debug", meta=(EditCondition="bDebug"))
	uint32 MaxSteps = 1;

	void IncrementStep()
	{
		if (MaxSteps != UINT32_MAX) MaxSteps++;
	}

	void DecrementStep()
	{
		if (MaxSteps > 1) MaxSteps--;
	}
};

struct FLoopDebuggerState
{
	uint32 NumSteps = 0;
	const FLoopDebugStepper* LoopDebugStepper = nullptr;
	UPVData* Data = nullptr;

	bool bComplete = false;

	bool IsLastLoopIteration() const
	{
		check(LoopDebugStepper);
		return NumSteps >= LoopDebugStepper->MaxSteps;
	}

	bool IterationsCompleted() const
	{
		check(LoopDebugStepper);
		return NumSteps == LoopDebugStepper->MaxSteps;
	}
	
#if WITH_EDITORONLY_DATA
	FPVDebugSettings GetDebugSettings() const
	{
		check(Data);
		return CopyTemp(Data->GetDebugSettings());
	}

	void SetDebugSettings(FPVDebugSettings&& InSettings) const
	{
		check(Data);
		Data->SetDebugSettings(MoveTemp(InSettings));
	}
#endif
	
};


#if WITH_EDITORONLY_DATA

inline TUniquePtr<FLoopDebuggerState> GlobalLoopDebuggerState;

#define PVE_LOOP_DEBUG_INIT(InputSettings, LoopDebugStepperName, PVData)													\
	if (InputSettings->bDebug && InputSettings->LoopDebugStepperName.bDebug)												\
	{																														\
		GlobalLoopDebuggerState = MakeUnique<FLoopDebuggerState>(0, &InputSettings->LoopDebugStepperName, PVData);			\
	}

#define PVE_LOOP_DEBUG_PARAMS_START()																						\
	if (																													\
		GlobalLoopDebuggerState &&																							\
		GlobalLoopDebuggerState->IsLastLoopIteration() &&																	\
		!GlobalLoopDebuggerState->bComplete																					\
	)																														\
	{																														\
		FPVDebugSettings __DebugSettings = GlobalLoopDebuggerState->GetDebugSettings();										\
		__DebugSettings.bAutoFocusLoopDebug = GlobalLoopDebuggerState->LoopDebugStepper->bDebugFocus;

#define PVE_LOOP_DEBUG_POINT_PARAM(InParamName, InPivot)																	\
		__DebugSettings.LoopDebugVisualizationSettings.Emplace(																\
			EPVDebugValueVisualizationMode::Point,																			\
			FText::FromString(TEXT(InParamName)),																			\
			FLoopDebugData(FVector(InPivot), NullOpt, NullOpt)																\
		);

#define PVE_LOOP_DEBUG_DIRECTION_PARAM(InParamName, InPivot, InDirection)													\
		__DebugSettings.LoopDebugVisualizationSettings.Emplace(																\
			EPVDebugValueVisualizationMode::Direction,																		\
			FText::FromString(TEXT(InParamName)),																			\
			FLoopDebugData(FVector(InPivot), FVector(InDirection), NullOpt)													\
		);

#define PVE_LOOP_DEBUG_VECTOR_PARAM(InParamName, InPivot, InVector)															\
		__DebugSettings.LoopDebugVisualizationSettings.Emplace(																\
			EPVDebugValueVisualizationMode::Vector,																			\
			FText::FromString(TEXT(InParamName)),																			\
			FLoopDebugData(FVector(InPivot), FVector(InVector), NullOpt)													\
		);

#define PVE_LOOP_DEBUG_TEXT_PARAM(InParamName, InPivot, InText)																\
		__DebugSettings.LoopDebugVisualizationSettings.Emplace(																\
			EPVDebugValueVisualizationMode::Text,																			\
			FText::FromString(TEXT(InParamName)),																			\
			FLoopDebugData(FVector(InPivot), NullOpt, InText)																\
		);

#define PVE_LOOP_DEBUG_PARAMS_END()																							\
		if (GlobalLoopDebuggerState)																						\
			GlobalLoopDebuggerState->SetDebugSettings(MoveTemp(__DebugSettings));											\
	}
#define PVE_OUTER_LOOP_DEBUG_CHECK(ExitMethod)																				\
	if (																													\
		GlobalLoopDebuggerState &&																							\
		GlobalLoopDebuggerState->bComplete																					\
	)																														\
	{																														\
		ExitMethod;																											\
	}

#define PVE_LOOP_DEBUG_CHECK(ExitMethod)																					\
	if (																													\
		GlobalLoopDebuggerState &&																							\
		GlobalLoopDebuggerState->IsLastLoopIteration()																		\
	)																														\
	{																														\
		GlobalLoopDebuggerState->NumSteps++;																				\
		GlobalLoopDebuggerState->bComplete = true;																			\
		ExitMethod;																											\
	}

#define PVE_LOOP_DEBUG_STEP(ExitMethod)																						\
	if (GlobalLoopDebuggerState)																							\
	{																														\
		PVE_LOOP_DEBUG_CHECK(ExitMethod)																					\
		GlobalLoopDebuggerState->NumSteps++;																				\
	}

#define PVE_LOOP_DEBUG_END()																								\
	GlobalLoopDebuggerState.Reset();																						\

#else

#define PVE_LOOP_DEBUG_INIT(InputSettings, LoopDebugStepperName, PVData)

#define PVE_LOOP_DEBUG_PARAMS_START()
#define PVE_LOOP_DEBUG_POINT_PARAM(InParamName, InPivot)
#define PVE_LOOP_DEBUG_DIRECTION_PARAM(InParamName, InPivot, InDirection)
#define PVE_LOOP_DEBUG_VECTOR_PARAM(InParamName, InPivot, InVector)
#define PVE_LOOP_DEBUG_TEXT_PARAM(InParamName, InPivot, InText)
#define PVE_LOOP_DEBUG_PARAMS_END()

#define PVE_OUTER_LOOP_DEBUG_CHECK(ExitMethod)
#define PVE_LOOP_DEBUG_CHECK(ExitMethod)
#define PVE_LOOP_DEBUG_STEP(ExitMethod)

#define PVE_LOOP_DEBUG_END()

#endif
