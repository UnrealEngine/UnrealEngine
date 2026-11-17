// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGCrc.h"
#include "Elements/PCGSplineMeshParams.h"

#include "Engine/SplineMeshComponentDescriptor.h"
#include "ISMPartition/ISMComponentDescriptor.h"
#include "Animation/AnimBank.h"

#if WITH_EDITOR
#include "WorldPartition/WorldPartitionHandle.h"
#endif

#include "PCGManagedResource.generated.h"

#define UE_API PCG_API

class UActorComponent;
class UInstancedSkinnedMeshComponent;
class UInstancedStaticMeshComponent;
class USplineMeshComponent;
struct FPCGDataCollection;
struct FPCGTaggedData;

struct FPCGMoveResourceParams
{
	/** Class of the object that needs to be created as part of moving the resources. */
	UClass* TemplateTargetClass = nullptr;
	/** Target object to move resources to. Can be null, in which case we'll create one from the TemplateTargetClass. */
	UObject* Target = nullptr;
	/** Additional validation object owner. */
	const UObject* ExpectedPreviousOwner = nullptr;
	/** Conjunction of tags required to move a resource to the target. */
	TArray<FName> RequiredTags;
	/** Disjunction of tags that would disqualify moving a resource to the target. */
	TArray<FName> ExcludedTags;
	/** If there is generated data on the source objects, it will be moved using the same requirements, into the target collection. */
	FPCGDataCollection* TargetDataCollection = nullptr;
	/** Controls whether the created target should be 'attached' to the original object. */
	bool bAttachToParent = false;
	/** Name Override, can be left empty. */
	FName DefaultName = NAME_None;

	template<typename ObjectType>
	TSubclassOf<ObjectType> GetTemplateClass() const
	{
		if (TemplateTargetClass && TemplateTargetClass->IsChildOf(ObjectType::StaticClass()))
		{
			return TSubclassOf<ObjectType>(TemplateTargetClass);
		}
		else
		{
			return nullptr;
		}
	}

	template<typename ObjectType>
	ObjectType* GetTarget() const
	{
		return Cast<ObjectType>(Target);
	}

	template<typename ObjectType>
	const ObjectType* GetExpectedPreviousOwner() const
	{
		return Cast<ObjectType>(ExpectedPreviousOwner);
	}

	bool Accepts(const UObject* InObject) const;
	bool Accepts(const FPCGTaggedData& InData) const;
};

/** 
* This class is used to hold resources and their mechanism to delete them on demand.
* In order to allow for some reuse (e.g. components), the Release call supports a "soft"
* release by marking them unused in order to be potentially re-used down the line.
* At the end of the generate, a call to ReleaseIfUnused will serve to finally cleanup
* what is not needed anymore.
*/
UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedResource : public UObject
{
	GENERATED_BODY()
public:
	/** Called when after a PCG component is applied to (such as after a RerunConstructionScript) */
	UE_API virtual void PostApplyToComponent();

	/** Releases/Mark Unused the resource depending on the bHardRelease flag. Returns true if resource can be removed from the PCG component */
	UE_API virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete);
	/** Releases resource if empty or unused. Returns true if the resource can be removed from the PCG component */
	UE_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete);

	/** Returns whether a resource can be used - generally true except for resources marked as transient (from loading) */
	UE_API virtual bool CanBeUsed() const;

	/** Whether resource is transient and should be released on tear down. */
	virtual bool ReleaseOnTeardown() const { return false; }

	/** Marks the resources as being kept and changed through generation */
	UE_API virtual void MarkAsUsed();
	/** Marks the resource as being reused as-is during the generation */
	virtual void MarkAsReused() { bIsMarkedUnused = false; }
	bool IsMarkedUnused() const { return bIsMarkedUnused; }

	/** Moves a part or the full resource contents to another target as dictated by the params. Returns true if it has succeeded. */
	UE_API virtual bool MoveResource(const FPCGMoveResourceParams& Params);

	static UE_API bool DebugForcePurgeAllResourcesOnGenerate();

	const FPCGCrc& GetCrc() const { return Crc; }
	void SetCrc(const FPCGCrc& InCrc) { Crc = InCrc; }

	/** Returns true if this resource manages this object. */
	virtual bool IsManaging(const UObject* InObject) const { return false; }

#if WITH_EDITOR
	UE_API virtual void ChangeTransientState(EPCGEditorDirtyMode NewEditingMode);
	virtual void MarkTransientOnLoad() { bMarkedTransientOnLoad = true; }

	bool IsMarkedTransientOnLoad() const { return bMarkedTransientOnLoad; }

	bool IsPreview() const { return bIsPreview; }
	void SetIsPreview(bool bInIsPreview) { bIsPreview = bInIsPreview; }

	/** Hides the content of this resource in the editor view. Returns false if some of the content cannot be hidden yet (e.g. no render state), and it should be called again later. */
	UE_API bool SetHiddenInEditor(bool bInHiddenInEditor);
	bool IsHiddenInEditor() const { return bHiddenInEditor; }
#endif // WITH_EDITOR

protected:
#if WITH_EDITOR
	/** Applies the PCG editor visibility to the content. Returns false if some of the content cannot be hidden yet. */
	virtual bool ApplyHiddenInEditor(bool bInHiddenInEditor) { return true; }
#endif // WITH_EDITOR

	UPROPERTY(VisibleAnywhere, Category = GeneratedData)
	FPCGCrc Crc;

	UPROPERTY(Transient, VisibleAnywhere, Category = GeneratedData)
	bool bIsMarkedUnused = false;

#if WITH_EDITORONLY_DATA
	// Resources on a Load-as-preview component are marked as 'transient on load'; these resources must not be affected in any
	//  permanent way in order to make sure they are not serialized in a different state if their outer is saved.
	// These resources will generally have a different Release path, and will be managed differently from the PCG component as well.
	// Note that this flag will be reset if there is a transient state change originating from the component, which might trigger resource deletion, flags change, etc.
	UPROPERTY(VisibleAnywhere, Category = GeneratedData, meta = (NoResetToDefault))
	bool bMarkedTransientOnLoad = false;

	UPROPERTY(Transient)
	bool bIsPreview = false;

	UPROPERTY(Transient, NonTransactional)
	bool bHiddenInEditor = false;
#endif

	// Deprecated calls section
public:
	/** Move the given resource to a new actor. Return true if it has succeeded */
	UE_DEPRECATED(5.8, "Implement or use MoveResource instead.")
	virtual bool MoveResourceToNewActor(AActor* NewActor) { return false; };

	UE_DEPRECATED(5.8, "Implement or use MoveResource instead.")
	UE_API virtual bool MoveResourceToNewActor(AActor* NewActor, const AActor* ExpectedPreviousOwner);
};

struct FPCGManagedActorLoadingScope
{
	FPCGManagedActorLoadingScope();
	FPCGManagedActorLoadingScope(bool bInShouldLoadActors);
	virtual ~FPCGManagedActorLoadingScope() = default;

	void AddResources(IPCGGraphExecutionSource* InExecutionSource, const TArray<UPCGManagedResource*>& InManagedResources);

#if WITH_EDITOR
	TSet<FWorldPartitionReference> LoadedActors;
	bool bShouldLoadActors;
#endif
};

#undef UE_API
