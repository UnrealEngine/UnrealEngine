// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Ticker.h"
#include "Engine/EngineTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AnimParityComponent.generated.h"

class UAnimParitySystemAdapter;
class USkeletalMeshComponent;

/**
 * Runs the Baseline on the owner's visible mesh and the Candidate on a hidden shadow mesh, and traces a frame marker
 * naming both meshes each frame. Local to the machine it is added on.
 */
UCLASS(MinimalAPI, Experimental, ClassGroup = Animation, meta = (BlueprintSpawnableComponent))
class UAnimParityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ANIMPARITY_API UAnimParityComponent();

	/** The visible mesh the Baseline runs on. Unset picks the character mesh, or the owner's first skeletal mesh. */
	UPROPERTY(EditAnywhere, Category = "AnimParity", meta = (UseComponentPicker, AllowedClasses = "/Script/Engine.SkeletalMeshComponent"))
	FComponentReference BaselineMesh;

	/** System to run on the owner mesh. Unset measures whatever anim instance already animates it. */
	UPROPERTY(EditAnywhere, Instanced, Category = "AnimParity")
	TObjectPtr<UAnimParitySystemAdapter> Baseline;

	/** System to run on the shadow mesh. */
	UPROPERTY(EditAnywhere, Instanced, Category = "AnimParity")
	TObjectPtr<UAnimParitySystemAdapter> Candidate;

	/** Also compare on a dedicated server, where a shadow AnimBP's event graph runs with authority. */
	UPROPERTY(EditAnywhere, Category = "AnimParity")
	bool bRunOnDedicatedServer = false;

	/** The mesh the Baseline runs on, once the comparison has started. */
	ANIMPARITY_API USkeletalMeshComponent* GetBaselineMesh() const;

	/** The hidden mesh the Candidate runs on, once the comparison has started. */
	ANIMPARITY_API USkeletalMeshComponent* GetShadowMesh() const;

	/** Whether both systems were set up and the comparison is being traced. */
	ANIMPARITY_API bool IsComparing() const;

	/** Whether setup waits for the world tick to end. The comparison starts, or fails, on the next core tick. */
	ANIMPARITY_API bool IsStartPending() const;

	/** Shows the shadow mesh so the Candidate pose can be seen over the Baseline. */
	UFUNCTION(BlueprintCallable, Category = "AnimParity")
	ANIMPARITY_API void SetShadowVisible(bool bVisible);

	//~ Begin UActorComponent interface
	ANIMPARITY_API virtual void BeginPlay() override;
	ANIMPARITY_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	ANIMPARITY_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~ End UActorComponent interface

private:
	void DeferStart(bool bWaitForNextFrame);
	void StartComparison();
	void StopComparison(bool bTearDown);
	USkeletalMeshComponent* ResolveBaselineMesh() const;
	USkeletalMeshComponent* CreateShadowMesh(USkeletalMeshComponent& InOwnerMesh);
	void RegisterShadowMesh(USkeletalMeshComponent& InOwnerMesh);
	UAnimParitySystemAdapter* DetectBaselineAdapter(USkeletalMeshComponent& InOwnerMesh);
	void WarnIfOwnerMeshHasTwoSystems() const;
	void SyncShadowMesh();
	void TraceFrame();

	UPROPERTY(Transient)
	TObjectPtr<USkeletalMeshComponent> ResolvedBaselineMesh;

	UPROPERTY(Transient)
	TObjectPtr<USkeletalMeshComponent> ShadowMesh;

	// Detected from the owner mesh when Baseline is unset.
	UPROPERTY(Transient)
	TObjectPtr<UAnimParitySystemAdapter> ActiveBaseline;

	bool bComparing = false;
	bool bShadowVisible = false;

	FTSTicker::FDelegateHandle PendingStartHandle;

	// Frames to skip before tracing markers, so a system that just started or restarted has evaluated.
	int32 WarmupFramesRemaining = 0;
	TWeakObjectPtr<const UObject> BaselineInstance;
	TWeakObjectPtr<const UObject> CandidateInstance;
};
