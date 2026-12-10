// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGManagedResource.h"

#include "PCGManagedActors.generated.h"

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedActors : public UPCGManagedResource
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	PCG_API virtual void PostEditImport() override;
	PCG_API virtual void PostLoad() override;
	//~End UObject interface

	//~Begin UPCGManagedResource interface
	PCG_API virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	PCG_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	PCG_API virtual bool MoveResource(const FPCGMoveResourceParams& Params) override;
	PCG_API virtual void MarkAsUsed() override;
	PCG_API virtual void MarkAsReused() override;

	PCG_API virtual bool IsManaging(const UObject* InObject) const override;

#if WITH_EDITOR
	PCG_API virtual void ChangeTransientState(EPCGEditorDirtyMode NewEditingMode) override;
#endif

protected:
#if WITH_EDITOR
	PCG_API virtual bool ApplyHiddenInEditor(bool bInHiddenInEditor) override;
#endif
	//~End UPCGManagedResource interface

public:

	const TArray<TSoftObjectPtr<AActor>>& GetConstGeneratedActors() const { return GeneratedActorsArray; }
	TArray<TSoftObjectPtr<AActor>>& GetMutableGeneratedActors() { return GeneratedActorsArray; }

	/** Controls whether the resource will be removed at the beginning of the generation instead of being kept until the end, in the eventuality it is reused. 
	* In practice, this means that the actors will be deleted as part of the initial cleanup in the generation instead of being removed at the end.
	* In some instances, this might be required if some components on the actors interact negatively with the PCG processing in the graph.
	*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = GeneratedData)
	bool bSupportsReset = true;

	UE_DEPRECATED(5.6, "Generated Actors is now an array, you must use the Getter/Setter, as this set won't be used anymore.")
	UPROPERTY(meta = (DeprecatedProperty))
	TSet<TSoftObjectPtr<AActor>> GeneratedActors;
	
private:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = GeneratedData, meta = (AllowPrivateAccess = "true", DisplayName = "GeneratedActors"))
	TArray<TSoftObjectPtr<AActor>> GeneratedActorsArray;
};
