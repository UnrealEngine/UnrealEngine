// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Rendering/NaniteInterface.h"
#include "Animation/AnimBank.h"
#include "InstanceDataSceneProxy.h"
#include "AnimBankMeshComponent.generated.h"

class FPrimitiveSceneProxy;
class USkinnedMeshComponent;
class UMaterialInterface;
class UTexture;
class UAnimBank;
struct FAnimBankRecordHandle;

USTRUCT()
struct FAnimBankMeshInstanceData
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, Category=Instances)
	FMatrix Transform;

	UPROPERTY(EditAnywhere, Category = Animation)
	uint32 BankIndex;

	uint32 Padding[3]; // Need to respect 16 byte alignment for serialization

	FAnimBankMeshInstanceData()
	: Transform(FMatrix::Identity)
	, BankIndex(0)
	{
		Padding[0] = 0;
		Padding[1] = 0;
		Padding[2] = 0;
	}

	FAnimBankMeshInstanceData(const FMatrix& InTransform, uint32 InBankIndex)
	: Transform(InTransform)
	, BankIndex(InBankIndex)
	{
		Padding[0] = 0;
		Padding[1] = 0;
		Padding[2] = 0;
	}

	friend FArchive& operator<<(FArchive& Ar, FAnimBankMeshInstanceData& InstanceData)
	{
		// @warning BulkSerialize: FAnimBankMeshInstanceData is serialized as memory dump
		// See TArray::BulkSerialize for detailed description of implied limitations.
		Ar << InstanceData.Transform;
		Ar << InstanceData.BankIndex;
		Ar << InstanceData.Padding[0];
		Ar << InstanceData.Padding[1];
		Ar << InstanceData.Padding[2];
		return Ar;
	}
};

UCLASS(ClassGroup=Rendering, hidecategories=(Object,Activation,Collision,"Components|Activation",Physics), editinlinenew, meta=(BlueprintSpawnableComponent))
class ENGINE_API UAnimBankMeshComponent : public USkinnedMeshComponent
{
	GENERATED_BODY()

public:
	/** Array of instances, bulk serialized. */
	UPROPERTY(EditAnywhere, SkipSerialization, DisplayName="Instances", Category=Instances, meta=(MakeEditWidget=true, EditFixedOrder))
	TArray<FAnimBankMeshInstanceData> InstanceData;

	/** Defines the number of floats that will be available per instance for custom data */
	UPROPERTY(EditAnywhere, Category=Instances, AdvancedDisplay)
	int32 NumCustomDataFloats;

	/** Array of custom data for instances. This will contains NumCustomDataFloats*InstanceCount entries. The entries are represented sequantially, in instance order. Can be read in a material and manipulated through Blueprints.
	*	Example: If NumCustomDataFloats is 1, then each entry will belong to an instance. Custom data 0 will belong to Instance 0. Custom data 1 will belong to Instance 1 etc.
	*	Example: If NumCustomDataFloats is 2, then each pair of sequential entries belong to an instance. Custom data 0 and 1 will belong to Instance 0. Custom data 2 and 3 will belong to Instance 2 etc.
	*/
	UPROPERTY(EditAnywhere, EditFixedSize, SkipSerialization, DisplayName="Custom Data", Category=Instances, AdvancedDisplay, meta=(EditFixedOrder))
	TArray<float> InstanceCustomData;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation, meta = (ShowOnlyInnerProperties))
	TArray<struct FAnimBankItem> AnimBankItems;

	/** Screen space footprint (in primary view) cutoff which dictates the far distance the instance will play back animation. 
	 *  Using 0.0 (the default) falls back to a global threshold, a negative value disables the cutoff.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float AnimationMinScreenSize = 0.0f;

	/** If true, this component will avoid serializing its per instance data / those properties will also not be editable */
	UPROPERTY()
	uint8 bInheritPerInstanceData : 1;

public:
	UAnimBankMeshComponent(FVTableHelper& Helper);
	virtual ~UAnimBankMeshComponent();

	virtual void Serialize(FArchive& Ar) override;

	virtual void PostLoad() override;

	virtual void BeginDestroy() override;

	virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void OnRegister() override;

	virtual const Nanite::FResources* GetNaniteResources() const;

	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual void DestroyRenderState_Concurrent() override;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif

	//~ Begin UActorComponent Interface
	virtual TStructOnScope<FActorComponentInstanceData> GetComponentInstanceData() const override;
	//~ End UActorComponent Interface

	/** Handle changes that must happen before the proxy is recreated. */
	void PreApplyComponentInstanceData(struct FAnimBankMeshComponentInstanceData* ComponentInstanceData);

	/** Applies the cached component instance data to a newly blueprint constructed component. */
	virtual void ApplyComponentInstanceData(struct FAnimBankMeshComponentInstanceData* ComponentInstanceData);

	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

	virtual void RefreshBoneTransforms(FActorComponentTickFunction* TickFunction = nullptr) override;

	/** Add an instance to this component. Transform is given in local space of this component unless bWorldSpace is set. */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual int32 AddInstance(const FTransform& InstanceTransform, int32 BankIndex, bool bWorldSpace = false);

	/** Add multiple instances to this component. Transform is given in local space of this component unless bWorldSpace is set. */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual TArray<int32> AddInstances(const TArray<FTransform>& InstanceTransforms, bool bShouldReturnIndices, bool bWorldSpace = false, bool bUpdateNavigation = true);

	/** Update custom data for specific instance */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual bool SetCustomDataValue(int32 InstanceIndex, int32 CustomDataIndex, float CustomDataValue, bool bMarkRenderStateDirty = false);

	/** Update number of custom data entries per instance. This applies to all instances and will reallocate the full custom data buffer and reset all values to 0 */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual void SetNumCustomDataFloats(int32 InNumCustomDataFloats);

	/** Per Instance Custom Data */
	virtual bool SetCustomData(int32 InstanceIndex, TArrayView<const float> CustomDataFloats, bool bMarkRenderStateDirty = false);

	/** Preallocated memory to include the new added instances count, to prevent reallloc during the add operation. */
	virtual void PreAllocateInstancesMemory(int32 AddedInstanceCount);

	/** Get the transform for the instance specified. Instance is returned in local space of this component unless bWorldSpace is set.  Returns True on success. */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	bool GetInstanceTransform(int32 InstanceIndex, FTransform& OutInstanceTransform, bool bWorldSpace = false) const;

	/** Remove the instance specified. Returns True on success. */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual bool RemoveInstance(int32 InstanceIndex);

	/** Remove the instances specified. Returns True on success. */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual bool RemoveInstances(const TArray<int32>& InstancesToRemove);

	/** Remove the instances specified. Returns True on success.
	* @param InstancesToRemove array of the instance indices to remove ( can be sorted @see bInstanceArrayAlreadySortedInReverseOrder )
	* @param bInstanceArrayAlreadySortedInReverseOrder true is the array is already sorted in reverse order
	*/
	virtual bool RemoveInstances(const TArray<int32>& InstancesToRemove, bool bInstanceArrayAlreadySortedInReverseOrder);

	/** Clear all instances being rendered by this component. */
	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual void ClearInstances();

	UFUNCTION(BlueprintCallable, Category = "Components|AnimBankMesh")
	virtual int32 AddAnimBankItem(const FAnimBankItem& BankItem);

	bool IsEnabled() const;
	int32 GetInstanceCount() const;

#if WITH_EDITOR
	/** One bit per instance if the instance is selected. */
	TBitArray<> SelectedInstances;

	/** Indicates that the user has purposely chosen to show the instance list in the details panel, despite the performance warning. */
	bool bForceShowAllInstancesDetails = false;

	/** The reason why a deletion operation is currently happening. */
	enum class EInstanceDeletionReason : uint8
	{
		NotDeleting, /** There is currently no deletion in progress. */
		EntryAlreadyRemoved, /** The instance has been deleted externally. Data synchronization in progress. */
		EntryRemoval, /** The instance is being removed. */
		Clearing /** All instances are being removed. */
	};

	/** This will be set to the appropriate state when one or more instances are in the process of being
	 *  deleted. This is primarily used for functions that round trip to this class, such as callbacks
	 *  for deselecting instances. */
	EInstanceDeletionReason DeletionState = EInstanceDeletionReason::NotDeleting;
#endif

protected:
	bool bIsInstanceDataApplyCompleted = true;

	void CreateHitProxyData(TArray<TRefCountPtr<HHitProxy>>& HitProxies);

	/** Internal version of AddInstance */
	int32 AddInstanceInternal(int32 InstanceIndex, FAnimBankMeshInstanceData* InNewInstanceData, const FTransform& InstanceTransform, int32 BankIndex, bool bWorldSpace);

	/** Internal implementation of AddInstances */
	TArray<int32> AddInstancesInternal(TConstArrayView<FTransform> InstanceTransforms, bool bShouldReturnIndices, bool bWorldSpace, bool bUpdateNavigation = true);

	/** Internal version of RemoveInstance */
	bool RemoveInstanceInternal(int32 InstanceIndex, bool InstanceAlreadyRemoved, bool bForceRemoveAtSwap = false, bool bUpdateNavigation = true);

private:
	void ApplyInheritedPerInstanceData(const UAnimBankMeshComponent* InArchetype);
	bool ShouldInheritPerInstanceData(const UAnimBankMeshComponent* InArchetype) const;
	bool ShouldInheritPerInstanceData() const;

	/** Sets up new instance data to sensible defaults, creates physics counterparts if possible. */
	void SetupNewInstanceData(FAnimBankMeshInstanceData& InOutNewInstanceData, int32 InInstanceIndex, const FTransform& InInstanceTransform, int32 BankIndex);

private:
	void SetSkinnedAssetCallback();
};

/** Helper class used to preserve state across blueprint re-instancing */
USTRUCT()
struct FAnimBankMeshComponentInstanceData : public FSceneComponentInstanceData
{
	GENERATED_BODY()

public:
	FAnimBankMeshComponentInstanceData() = default;
	
	FAnimBankMeshComponentInstanceData(const UAnimBankMeshComponent* InComponent)
	: FSceneComponentInstanceData(InComponent)
	, SkinnedAsset(InComponent->GetSkinnedAsset())
	{
	}

	virtual ~FAnimBankMeshComponentInstanceData() = default;

	virtual bool ContainsData() const override
	{
		return true;
	}

	virtual void ApplyToComponent(UActorComponent* Component, const ECacheApplyPhase CacheApplyPhase) override
	{
		// The Super::ApplyToComponent will cause the scene proxy to be recreated, so we must do what we can to make sure the state is ok before that.
		CastChecked<UAnimBankMeshComponent>(Component)->PreApplyComponentInstanceData(this);
		Super::ApplyToComponent(Component, CacheApplyPhase);
		CastChecked<UAnimBankMeshComponent>(Component)->ApplyComponentInstanceData(this);
	}

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Super::AddReferencedObjects(Collector);
		Collector.AddReferencedObject(SkinnedAsset);
	}

public:
	UPROPERTY()
	TObjectPtr<USkinnedAsset> SkinnedAsset = nullptr;

	UPROPERTY()
	TArray<FAnimBankMeshInstanceData> InstanceData;

	TBitArray<> SelectedInstances;

	UPROPERTY()
	bool bHasPerInstanceHitProxies = false;
};

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_2
#include "CoreMinimal.h"
#endif
