// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/MeshDeformerInstance.h"
#include "Animation/MeshDeformerProducer.h"

#if WITH_EDITORONLY_DATA
#include "Animation/MeshDeformerGeometryReadback.h"
#endif // WTIH_EDITORONLY_DATA

#include "OptimusDeformerDynamicInstanceManager.generated.h"

class UControlRig;
class UOptimusDeformerInstance;
class UOptimusDeformer;

UENUM()
enum class EOptimusDeformerExecutionPhase : uint8
{
	AfterDefaultDeformer = 0,
	OverrideDefaultDeformer = 1,
	BeforeDefaultDeformer = 2,
};

/** 
 * Enables composition of multiple deformer instances dynamically
 */
UCLASS()
class OPTIMUSCORE_API UOptimusDeformerDynamicInstanceManager : public UMeshDeformerInstance
{
	GENERATED_BODY()

public:
	/** Called to allocate any persistent render resources */
	void AllocateResources() override;;

	/** Called when persistent render resources should be released */
	void ReleaseResources() override;

	/** Enqueue the mesh deformer workload on a scene. */
	void EnqueueWork(FEnqueueWorkDesc const& InDesc) override;

	/** Return the buffers that this deformer can potentially write to */
	EMeshDeformerOutputBuffer GetOutputBuffers() const override;

#if WITH_EDITORONLY_DATA
	/** Readback the deformed geometry as mesh description */
	bool RequestReadbackDeformerGeometry(TUniquePtr<FMeshDeformerGeometryReadbackRequest> InRequest) override;
#endif // WITH_EDITORONLY_DATA
	
	/** InstanceManager is an intermediate instance, call this function to get the instance for the deformer that created this instance manager */
	UMeshDeformerInstance* GetInstanceForSourceDeformer() override;

	/** Begin destroying the managaer */
	void BeginDestroy() override;

	/** Remove associated deformer instances when the object is removed */
	void OnObjectBeginDestroy(IMeshDeformerProducer* InObject);

	/** Add a producer defomer to the manager (from game thread) */
	void AddProducerDeformer(IMeshDeformerProducer* InProducer, FGuid InInstanceGuid, UOptimusDeformer* InDeformer);

	/** Get the object deformer given a guid */
	UOptimusDeformerInstance* GetDeformerInstance(FGuid InInstanceGuid);
	
	/** Enqueue an object deformer instance to be executed later (from anim/physics... threads )*/
	void EnqueueProducerDeformer(FGuid InInstanceGuid, EOptimusDeformerExecutionPhase InExecutionPhase, int32 InExecutionGroup);

	UPROPERTY()
	TObjectPtr<UOptimusDeformerInstance> DefaultInstance;

	UE_DEPRECATED(5.6, "This property is going to be deleted and replaced by the private member GuidToInstanceMap")
	UPROPERTY()
	TMap<FGuid, TObjectPtr<UOptimusDeformerInstance>> GuidToRigDeformerInstanceMap;

private:

	/** Guid to deformer instance map*/
	UPROPERTY()
	TMap<FGuid, TObjectPtr<UOptimusDeformerInstance>> GuidToInstanceMap;
	
	/** Object ptr to deformer guids map */
	TMap<TWeakObjectPtr<UObject>, TArray<FGuid>> ProducerToGuidsMap;

	/** Freshly created deformer instances should be initialized before dispatch */
	TArray<FGuid> GuidsPendingInit;

	/** Instances per execution group per execution phase */
	TMap<EOptimusDeformerExecutionPhase, TMap<int32, TArray<FGuid>>> ExecutionQueueMap;

	/** Enqueue critical section to be thread safe */
	FCriticalSection EnqueueCriticalSection;

#if WITH_EDITORONLY_DATA
	/** Readback requests for the current frame */
	TArray<TUniquePtr<FMeshDeformerGeometryReadbackRequest>> GeometryReadbackRequests;
#endif // WITH_EDITORONLY_DATA
};





