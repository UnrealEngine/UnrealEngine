// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedResource.h"
#include "PCGCrc.h"

#include "PCGManagedComponent.generated.h"

#define UE_API PCG_API

class UActorComponent;

UCLASS(MinimalAPI, Abstract)
class UPCGManagedComponentBase : public UPCGManagedResource
{
	GENERATED_BODY()

	friend class UPCGComponent;
public:
	//~Begin UObject interface
	UE_API virtual void PostEditImport() override;
	//~End UObject interface

	//~Begin UPCGManagedResource interface
	UE_API virtual void MarkAsUsed() override;
	UE_API virtual void MarkAsReused() override;
	UE_API virtual bool MoveResource(const FPCGMoveResourceParams& Params) override;
	UE_API virtual bool IsManaging(const UObject* InObject) const override;

#if WITH_EDITOR
	UE_API virtual void ChangeTransientState(EPCGEditorDirtyMode NewEditingMode) override;
#endif

	UE_DEPRECATED_OVERRIDE(5.8, "Implement or use MoveResource instead.")
	UE_API virtual bool MoveResourceToNewActor(AActor* NewActor, const AActor* ExpectedPreviousOwner) override;

protected:
#if WITH_EDITOR
	UE_API virtual bool ApplyHiddenInEditor(bool bInHiddenInEditor) override;
#endif
	//~End UPCGManagedResource interface

public:
#if WITH_EDITOR
	/** Hides the content of the component in a transient way (such as unregistering) */
	UE_API void HideComponents();
	UE_API virtual void HideComponent(int32 ComponentIndex);
	virtual void HideComponent() {};
#endif

	UE_API void ForgetComponents();
	UE_API virtual void ForgetComponent(int32 ComponentIndex);
	virtual void ForgetComponent() {}

	UE_API void ResetComponents();
	UE_API virtual void ResetComponent(int32 ComponentIndex);
	virtual void ResetComponent() { check(0); }
	virtual bool SupportsComponentReset() const { return false; }

protected:
	virtual TArrayView<TSoftObjectPtr<UActorComponent>> GetComponentsArray() PURE_VIRTUAL(UPCGManagedComponentBase::GetComponentsArray, return TArrayView<TSoftObjectPtr<UActorComponent>>{};);
	virtual int32 GetComponentsCount() const PURE_VIRTUAL(UPCGManagedComponentBase::GetComponentsCount, return 0;);
	UE_API void SetupGeneratedComponentFromBP(TSoftObjectPtr<UActorComponent> InGeneratedComponent);
};

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedComponent : public UPCGManagedComponentBase
{
	GENERATED_BODY()

	friend class UPCGComponent;

public:
	//~Begin UPCGManagedResource interface
	UE_API virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	UE_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	//~End UPCGManagedResource interface

	//~Begin UPCGManagedComponentBase interface
#if WITH_EDITOR
	/** Hides the content of the component in a transient way (such as unregistering) */
	UE_API virtual void HideComponent() override;
#endif
	
	virtual void ForgetComponent() override { GeneratedComponent.Reset(); }

protected:
	virtual TArrayView<TSoftObjectPtr<UActorComponent>> GetComponentsArray() override { return TArrayView<TSoftObjectPtr<UActorComponent>>(&GeneratedComponent, 1); }
	virtual int32 GetComponentsCount() const override { return 1; }
	//~End UPCGManagedComponentBase interface

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = GeneratedData, BlueprintSetter = SetGeneratedComponentFromBP)
	TSoftObjectPtr<UActorComponent> GeneratedComponent;

private:
	// When creating components from BP they will be tagged automatically as created from construction script, which makes them transient and isn't compatible with the PCG workflow.
	UFUNCTION(BlueprintSetter, meta = (BlueprintInternalUseOnly = "true"))
	UE_API void SetGeneratedComponentFromBP(TSoftObjectPtr<UActorComponent> InGeneratedComponent);
};

/** This managed resource class is used to tie multiple components in the same resource so that they are cleaned up all at the same time. */
UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedComponentList : public UPCGManagedComponentBase
{
	GENERATED_BODY()
	friend class UPCGComponent;

public:
	//~Begin UPCGManagedResource interface
	UE_API virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	UE_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	//~End UPCGManagedResource interface

	//~Begin UPCGManagedComponentBase interface
#if WITH_EDITOR
	/** Hides the content of the component in a transient way (such as unregistering) */
	UE_API virtual void HideComponent(int32 ComponentIndex) override;
#endif

	UE_API virtual void ForgetComponent(int32 ComponentIndex) override;

protected:
	virtual TArrayView<TSoftObjectPtr<UActorComponent>> GetComponentsArray() override { return GeneratedComponents; }
	virtual int32 GetComponentsCount() const override { return GeneratedComponents.Num(); }
	//~End UPCGManagedComponentBase interface

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = GeneratedData, BlueprintSetter = SetGeneratedComponentsFromBP)
	TArray<TSoftObjectPtr<UActorComponent>> GeneratedComponents;

private:
	// When creating components from BP they will be tagged automatically as created from construction script, which makes them transient and isn't compatible with the PCG workflow.
	UFUNCTION(BlueprintSetter, meta = (BlueprintInternalUseOnly = "true"))
	UE_API void SetGeneratedComponentsFromBP(const TArray<TSoftObjectPtr<UActorComponent>>& InGeneratedComponent);
};

/** Stub default list to hold resources pushed from BP in a single place on the PCG component. */
UCLASS()
class UPCGManagedComponentDefaultList final : public UPCGManagedComponentList
{
	GENERATED_BODY()
	friend class UPCGComponent;
	friend class UPCGComponentBase;

private:
	void AddGeneratedComponentsFromBP(const TArray<TSoftObjectPtr<UActorComponent>>& InGeneratedComponents);
};

/** Reuse identity shared by managed instanced mesh components. */
UCLASS(MinimalAPI, Abstract)
class UPCGManagedInstancedMeshComponent : public UPCGManagedComponent
{
	GENERATED_BODY()

public:
	UE_API virtual void ResetComponent() override;
	UE_API virtual void MarkAsUsed() override;
	UE_API virtual void MarkAsReused() override;

	FPCGCrc GetSettingsCrc() const { return SettingsCrc; }
	void SetSettingsCrc(const FPCGCrc& InSettingsCrc) { SettingsCrc = InSettingsCrc; }

	FPCGCrc GetDataCrc() const { return DataCrc; }
	void SetDataCrc(const FPCGCrc& InDataCrc) { DataCrc = InDataCrc; }

	void SetCrcReuseCount(int32 InCount) { CrcReuseCount = InCount; }
	int32 GetCrcReuseCount() const { return CrcReuseCount; }

	void SetDataCrcReuseCount(int32 InCount) { DataCrcReuseCount = InCount; }
	int32 GetDataCrcReuseCount() const { return DataCrcReuseCount; }

	/** An invalid input CRC allows different inputs to share a component. */
	UE_API bool CanBeUsedWith(const FPCGCrc& InSettingsCrc, const FPCGCrc& InDataCrc) const;

protected:
	UPROPERTY()
	FPCGCrc SettingsCrc;

	UPROPERTY()
	FPCGCrc DataCrc;

	UPROPERTY()
	int32 CrcReuseCount = INDEX_NONE;

	UPROPERTY()
	int32 DataCrcReuseCount = INDEX_NONE;
};

#undef UE_API
