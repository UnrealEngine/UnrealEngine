// Copyright Epic Games, Inc. All Rights Reserved.

#include "ParameterCollection.h"
#include "Materials/MaterialUpdateContext.h"
#include "Materials/ParameterCollectionBufferStore.h"
#include "UObject/UObjectIterator.h"
#include "RenderingAvailable.h"
#include "RenderingThread.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "SceneInterface.h"
#include "ShaderPlatformCachedIniValue.h"
#include "MaterialShared.h"
#include "MaterialCachedData.h"
#include "Materials/Material.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/ParameterCollectionHost.h"
#include "Misc/App.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/PackageAccessTrackingOps.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "RenderGraphBuilder.h"

int32 GDeferUpdateRenderStates = 1;
FAutoConsoleVariableRef CVarDeferUpdateRenderStates(
	TEXT("r.DeferUpdateRenderStates"),
	GDeferUpdateRenderStates,
	TEXT("Whether to defer updating the render states of material parameter collections when a parameter is changed until a rendering command needs them up to date.  Deferring updates is more efficient because multiple SetVectorParameterValue and SetScalarParameterValue calls in a frame will only result in one update."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialParameterCollectionMaxCollectionsPerMaterial(
	TEXT("r.MPC.MaxCollectionsPerMaterial"),
	DefaultMaxNumParameterCollectionsPerMaterial,
	TEXT("Maximum number of parameter collections a material may reference."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe
);

int32 GetMaxNumParameterCollectionsPerMaterial(EShaderPlatform ShaderPlatform)
{
	static FShaderPlatformCachedIniValue<int32> MaxCollectionsPerMaterial(CVarMaterialParameterCollectionMaxCollectionsPerMaterial.AsVariable());
	return FMath::Max(MaxCollectionsPerMaterial.Get(ShaderPlatform), 0);
}

// The store used when rendering a collection with no FScene (holds each collection's default resource buffer).
FMaterialParameterCollectionBufferStore GDefaultParameterCollectionBufferStore;

void FMaterialParameterCollectionBufferStore::FreeEntry(FEntry&& Entry)
{
	check(IsInRenderingThread());

	FRHICommandListImmediate::Get().EnqueueLambda(
		[UniformBuffer = MoveTemp(Entry.UniformBuffer), Layout = MoveTemp(Entry.Layout)](FRHICommandListImmediate&) mutable
		{
			UniformBuffer.SafeRelease();
			Layout.SafeRelease();
		});
}

FRHIUniformBuffer* FMaterialParameterCollectionBufferStore::UpdateBuffer(const FGuid& Id, const TArray<FVector4f>& Data, bool bCreating, const FName& CollectionName)
{
	check(IsInRenderingThread());

	if (Id == FGuid() || Data.Num() == 0)
	{
		return nullptr;
	}

	FWriteScopeLock Lock(EntriesLock);

	const uint32 NewSize = Data.GetTypeSize() * Data.Num();
	FEntry& Entry = Entries.FindOrAdd(Id);
	Entry.CollectionName = CollectionName;

	const bool bValid = IsValidRef(Entry.UniformBuffer) && Entry.Layout.IsValid() && Entry.Layout->ConstantBufferSize == NewSize;

	if (!bValid)
	{
		// First resource for this StateId, or a layout change.  Create the shared uniform buffer.
		FRHIUniformBufferLayoutInitializer UniformBufferLayoutInitializer(TEXT("MaterialParameterCollection"));
		UniformBufferLayoutInitializer.ConstantBufferSize = NewSize;
		UniformBufferLayoutInitializer.ComputeHash();

		Entry.Layout = RHICreateUniformBufferLayout(UniformBufferLayoutInitializer);
		Entry.UniformBuffer = RHICreateUniformBuffer(Data.GetData(), Entry.Layout, UniformBuffer_MultiFrame);
	}
	else if (!bCreating)
	{
		// Value change update in place so the buffer identity is preserved and cached raw bindings stay valid.
		FRHICommandListImmediate::Get().UpdateUniformBuffer(Entry.UniformBuffer, Data.GetData());
	}
	// else: a second collection with the same StateId has been created, and the uniform buffer already exists.
	// This "do nothing" case only occurs for redundant loads of the collection from additional packages that
	// reference it, and are assumed to be invariant.  Editor changes that affect the layout recreate the render
	// resource with a new Guid, and so don't reach this code path.

	return Entry.UniformBuffer;
}

FRHIUniformBuffer* FMaterialParameterCollectionBufferStore::FindBuffer(const FGuid& Id) const
{
	check(IsInParallelRenderingThread());
	FReadScopeLock Lock(EntriesLock);
	const FEntry* Entry = Entries.Find(Id);
	return Entry ? Entry->UniformBuffer.GetReference() : nullptr;
}

void FMaterialParameterCollectionBufferStore::AddRef(const FGuid& Id)
{
	check(IsInRenderingThread());
	FWriteScopeLock Lock(EntriesLock);
	Entries.FindOrAdd(Id).RefCount++;
}

void FMaterialParameterCollectionBufferStore::Release(const FGuid& Id)
{
	check(IsInRenderingThread());
	FWriteScopeLock Lock(EntriesLock);

	FEntry* Entry = Entries.Find(Id);
	if (!Entry)
	{
		return;
	}

	if (--Entry->RefCount <= 0)
	{
		FreeEntry(MoveTemp(*Entry));
		Entries.Remove(Id);
	}
}

void FMaterialParameterCollectionBufferStore::RetainOnly(const TSet<FGuid>& KeepIds)
{
	check(IsInRenderingThread());
	FWriteScopeLock Lock(EntriesLock);

	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		if (!KeepIds.Contains(It.Key()))
		{
			FreeEntry(MoveTemp(It.Value()));
			It.RemoveCurrent();
		}
	}
}

int32 FMaterialParameterCollectionBufferStore::Num() const
{
	FReadScopeLock Lock(EntriesLock);
	return Entries.Num();
}

FString FMaterialParameterCollectionBufferStore::GetRegisteredCollectionsDebugString() const
{
	FReadScopeLock Lock(EntriesLock);
	FString Result;
	for (const TPair<FGuid, FEntry>& Pair : Entries)
	{
		Result += FString::Printf(TEXT("\n  %s: %s (UB=0x%p, Refs=%d)"),
			*Pair.Key.ToString(),
			*Pair.Value.CollectionName.ToString(),
			Pair.Value.UniformBuffer.GetReference(),
			Pair.Value.RefCount);
	}
	return Result;
}

#if WITH_EDITOR
FRHIUniformBuffer* GetFallbackParameterCollectionBuffer()
{
	check(IsInParallelRenderingThread());

	// One shared, persistent, zero-filled buffer sized to the maximum allowed collection storage, so that binding it
	// in place of a missing collection buffer keeps any shader's indexed reads in bounds (see header). Both the buffer
	// and its layout are kept alive for the process (the buffer holds a raw pointer to the layout).
	static FCriticalSection FallbackLock;
	static FUniformBufferRHIRef FallbackBuffer;
	static FUniformBufferLayoutRHIRef FallbackLayout;

	FScopeLock Lock(&FallbackLock);
	if (!IsValidRef(FallbackBuffer))
	{
		const uint32 Size = (uint32)UMaterialParameterCollection::GetMaxVectorStorage() * sizeof(FVector4f);

		FRHIUniformBufferLayoutInitializer LayoutInitializer(TEXT("MaterialParameterCollectionFallback"));
		LayoutInitializer.ConstantBufferSize = Size;
		LayoutInitializer.ComputeHash();
		FallbackLayout = RHICreateUniformBufferLayout(LayoutInitializer);

		TArray<uint8> ZeroData;
		ZeroData.SetNumZeroed(Size);
		FallbackBuffer = RHICreateUniformBuffer(ZeroData.GetData(), FallbackLayout, UniformBuffer_MultiFrame);
	}

	return FallbackBuffer;
}
#endif

namespace UE::Materials
{

// Gives UMaterialParameterCollection (RenderAssets) its scene-less render resource, and the worlds and materials that use it.
static struct FEngineParameterCollectionHost final : IParameterCollectionHost
{
	FEngineParameterCollectionHost()
	{
		SetParameterCollectionHost(this);
	}

	virtual FMaterialParameterCollectionInstanceResource* CreateDefaultResource() override
	{
		return new FMaterialParameterCollectionInstanceResource();
	}

	virtual void UpdateDefaultResource(FMaterialParameterCollectionInstanceResource& Resource, const FGuid& StateId, const TArray<FVector4f>& Data, FName OwnerName, bool bCreating) override
	{
		// Nullptr passed for Scene, indicating this is the global default resource.
		Resource.GameThread_UpdateContents(nullptr, StateId, Data, OwnerName, bCreating);
	}

	virtual void DestroyDefaultResource(FMaterialParameterCollectionInstanceResource& Resource) override
	{
		Resource.GameThread_Destroy();
	}

	virtual void AddCollectionToWorlds(UMaterialParameterCollection& Collection) override
	{
		// Only adds this collection's instance to the loaded worlds; iterating them is not an input of the package being loaded.
		UE_TRACK_REFERENCING_OPNAME_SCOPED(PackageAccessTrackingOps::NAME_ResetContext);
		for (TObjectIterator<UWorld> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			UWorld* CurrentWorld = *It;
			ULevel* Level = CurrentWorld->PersistentLevel;
			const bool bIsWorldPartitionRuntimeCell = Level && Level->IsWorldPartitionRuntimeCell();
			if (!bIsWorldPartitionRuntimeCell)
			{
				CurrentWorld->AddParameterCollectionInstance(&Collection, true);
			}
		}
	}

#if WITH_EDITOR
	virtual void UpdateUsersOfEditedCollection(UMaterialParameterCollection& Collection, bool bLayoutChanged, TFunctionRef<void()> UpdateDefaultResources) override
	{
		if (!bLayoutChanged)
		{
			// The uniform buffers keep their layout, just update their contents
			for (TObjectIterator<UWorld> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
			{
				UWorld* CurrentWorld = *It;
				CurrentWorld->UpdateParameterCollectionInstances(true, false);
			}

			UpdateDefaultResources();
			return;
		}

		// Create a material update context so we can safely update materials using this parameter collection.
		FMaterialUpdateContext UpdateContext;

		// Go through all materials in memory and recompile them if they use this material parameter collection
		for (TObjectIterator<UMaterial> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			UMaterial* CurrentMaterial = *It;

			bool bRecompile = false;

			// Preview materials often use expressions for rendering that are not in their Expressions array,
			// And therefore their MaterialParameterCollectionInfos are not up to date.
			if (CurrentMaterial->bIsPreviewMaterial || CurrentMaterial->bIsFunctionPreviewMaterial)
			{
				bRecompile = true;
			}
			else
			{
				for (int32 CollectionInfoIndex = 0; CollectionInfoIndex < CurrentMaterial->GetCachedExpressionData().ParameterCollectionInfos.Num(); ++CollectionInfoIndex)
				{
					// If this collection is referenced by a material, or is a base of a collection referenced by a material, the material must be recompiled.
					UMaterialParameterCollection* UsedCollection = Cast<UMaterialParameterCollection>(CurrentMaterial->GetCachedExpressionData().ParameterCollectionInfos[CollectionInfoIndex].ParameterCollection);
					while (UsedCollection != &Collection && UsedCollection)
					{
						UsedCollection = UsedCollection->GetBaseParameterCollection();
					}

					if (UsedCollection)
					{
						bRecompile = true;
						break;
					}
				}
			}

			if (bRecompile)
			{
				UpdateContext.AddMaterial(CurrentMaterial);

				// Propagate the change to this material
				CurrentMaterial->PreEditChange(nullptr);
				CurrentMaterial->PostEditChange();
				CurrentMaterial->MarkPackageDirty();
			}
		}

		// Recreate all uniform buffers based on this collection
		for (TObjectIterator<UWorld> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			UWorld* CurrentWorld = *It;
			CurrentWorld->UpdateParameterCollectionInstances(true, true);
		}

		UpdateDefaultResources();
	}
#endif // WITH_EDITOR
} GEngineParameterCollectionHost;

} // namespace UE::Materials

UMaterialParameterCollectionInstance::UMaterialParameterCollectionInstance(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Resource = nullptr;
	bNeedsRenderStateUpdate = false;
}

void UMaterialParameterCollectionInstance::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject) && FApp::CanEverRender())
	{
		Resource = new FMaterialParameterCollectionInstanceResource();
	}
}

#if WITH_EDITOR
UE::RenderCore::FOnRenderingAvailableRegistration UMaterialParameterCollectionInstance::RenderingAvailableRegistration(ERenderingAvailablePhase::Resources, &UMaterialParameterCollectionInstance::HandleRenderingAvailable);

// Values are pushed again only if the world has a scene: its push came before the instance had a resource. A world without
// one pushes them when it creates it, and pushing now would send them to the collection's default store.
void UMaterialParameterCollectionInstance::HandleRenderingAvailable()
{
	UE::RenderCore::RedoForAllObjects<UMaterialParameterCollectionInstance>([](UMaterialParameterCollectionInstance& Instance)
	{
		// One the world replaced is left to GC: pushing its values would overwrite the current instance's for the same collection.
		if (Instance.Resource || !Instance.World.IsValid() || Instance.World->GetParameterCollectionInstance(Instance.GetCollection()) != &Instance)
		{
			return;
		}
		Instance.Resource = new FMaterialParameterCollectionInstanceResource();
		if (Instance.World->Scene)
		{
			Instance.UpdateRenderState(/*bCreating*/ true);
		}
	});
}
#endif // WITH_EDITOR

void UMaterialParameterCollectionInstance::SetCollection(UMaterialParameterCollection* InCollection, UWorld* InWorld)
{
	Collection = InCollection;
	World = InWorld;
}

bool UMaterialParameterCollectionInstance::SetScalarParameterValue(FName ParameterName, float ParameterValue)
{
	if (!World.IsValid())
	{
		return false;
	}

	check(Collection.IsValid());

	if (Collection->GetScalarParameterByName(ParameterName))
	{
		float* ExistingValue = ScalarParameterValues.Find(ParameterName);
		bool bUpdateUniformBuffer = false;

		if (ExistingValue && *ExistingValue != ParameterValue)
		{
			// Update the existing instance override if the new value is different
			bUpdateUniformBuffer = true;
			*ExistingValue = ParameterValue;
		}
		else if (!ExistingValue)
		{
			// Add a new instance override
			bUpdateUniformBuffer = true;
			ScalarParameterValues.Add(ParameterName, ParameterValue);
		}

		if (bUpdateUniformBuffer)
		{
			UpdateRenderState(false);
			ScalarParameterUpdatedDelegate.Broadcast(ScalarParameterUpdate(ParameterName, ParameterValue));
		}

		return true;
	}

	return false;
}

bool UMaterialParameterCollectionInstance::SetVectorParameterValue(FName ParameterName, const FLinearColor& ParameterValue)
{
	if (!World.IsValid())
	{
		return false;
	}

	check(Collection.IsValid());

	if (Collection->GetVectorParameterByName(ParameterName))
	{
		FLinearColor* ExistingValue = VectorParameterValues.Find(ParameterName);
		bool bUpdateUniformBuffer = false;

		if (ExistingValue && *ExistingValue != ParameterValue)
		{
			// Update the existing instance override if the new value is different
			bUpdateUniformBuffer = true;
			*ExistingValue = ParameterValue;
		}
		else if (!ExistingValue)
		{
			// Add a new instance override
			bUpdateUniformBuffer = true;
			VectorParameterValues.Add(ParameterName, ParameterValue);
		}

		if (bUpdateUniformBuffer)
		{
			UpdateRenderState(false);
			VectorParameterUpdatedDelegate.Broadcast(VectorParameterUpdate(ParameterName, ParameterValue));
		}

		return true;
	}

	return false;
}

bool UMaterialParameterCollectionInstance::GetScalarParameterValue(FName ParameterName, float& OutParameterValue) const
{
	if (const FCollectionScalarParameter* Parameter = Collection->GetScalarParameterByName(ParameterName))
	{
		return GetScalarParameterValue(*Parameter, OutParameterValue);
	}

	return false;
}

bool UMaterialParameterCollectionInstance::GetVectorParameterValue(FName ParameterName, FLinearColor& OutParameterValue) const
{
	if (const FCollectionVectorParameter* Parameter = Collection->GetVectorParameterByName(ParameterName))
	{
		return GetVectorParameterValue(*Parameter, OutParameterValue);
	}

	return false;
}

bool UMaterialParameterCollectionInstance::GetScalarParameterValue(const FCollectionScalarParameter& Parameter, float& OutParameterValue) const
{
	const float* InstanceValue = ScalarParameterValues.Find(Parameter.ParameterName);
	OutParameterValue = InstanceValue != nullptr ? *InstanceValue : Parameter.DefaultValue;
	return true;
}

bool UMaterialParameterCollectionInstance::GetVectorParameterValue(const FCollectionVectorParameter& Parameter, FLinearColor& OutParameterValue) const
{
	const FLinearColor* InstanceValue = VectorParameterValues.Find(Parameter.ParameterName);
	OutParameterValue = InstanceValue != nullptr ? *InstanceValue : Parameter.DefaultValue;
	return true;
}

void UMaterialParameterCollectionInstance::UpdateRenderState(bool bCreating)
{
	// Don't need material parameters on the server
	if (!World.IsValid() || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	bNeedsRenderStateUpdate = true;
	World->SetMaterialParameterCollectionInstanceNeedsUpdate();

	if (!GDeferUpdateRenderStates || bCreating)
	{
		DeferredUpdateRenderState(bCreating);
	}
}

void UMaterialParameterCollectionInstance::DeferredUpdateRenderState(bool bCreating)
{
	if (bNeedsRenderStateUpdate && World.IsValid() && Resource)
	{
		// Propagate the new values to the rendering thread.  The collection's name is preferred for debug display, as the
		// instance name is runtime generated per World, and thus not human readable.
		TArray<FVector4f> ParameterData;
		GetParameterData(ParameterData);
		Resource->GameThread_UpdateContents(World->Scene, Collection.IsValid() ? Collection->StateId : FGuid(), ParameterData, Collection.IsValid() ? Collection->GetFName() : GetFName(), bCreating);
	}

	bNeedsRenderStateUpdate = false;
}

void UMaterialParameterCollectionInstance::ForceReturnToDefaultValues()
{
	ScalarParameterValues.Empty();
	VectorParameterValues.Empty();
	UpdateRenderState(false);
}

void UMaterialParameterCollectionInstance::GetParameterData(TArray<FVector4f>& ParameterData) const
{
	if (const UMaterialParameterCollection* BaseCollection = Collection.Get())
	{
		BaseCollection->GetParameterData(ParameterData, &ScalarParameterValues, &VectorParameterValues);
	}
}

void UMaterialParameterCollectionInstance::FinishDestroy()
{
	if (Resource)
	{
		Resource->GameThread_Destroy();
		Resource = nullptr;
		bNeedsRenderStateUpdate = false;
	}

	Super::FinishDestroy();
}

void FMaterialParameterCollectionInstanceResource::GameThread_UpdateContents(FSceneInterface* Scene, const FGuid& InGuid, const TArray<FVector4f>& Data, const FName& InOwnerName, bool bCreating)
{
	if (UNLIKELY(!FApp::CanEverRender()))
	{
		return;
	}

	// Capturing Scene by raw pointer is safe: updates are only issued while the owning world/scene is
	// live, so this command is enqueued before the scene's own release command (render commands are FIFO).
	FMaterialParameterCollectionInstanceResource* Resource = this;
	ENQUEUE_RENDER_COMMAND(UpdateCollectionCommand)(
		[Scene, InGuid, Data, InOwnerName, Resource, bCreating](FRHICommandListImmediate& RHICmdList)
		{
			if (bCreating)
			{
				// Async RDG tasks can call FMaterialShader::SetParameters which touch material parameter collections.
				// TODO:  The uniform buffer store now has a lock, making it technically thread safe, do we still need this wait?
				//        Erring on the side of leaving it in for now, as it's relatively harmless.
				FRDGBuilder::WaitForAsyncExecuteTask();
			}
			Resource->UpdateContents(Scene, InGuid, Data, InOwnerName, bCreating);
		}
	);
}

void FMaterialParameterCollectionInstanceResource::GameThread_UpdateContents(const FGuid& InId, const TArray<FVector4f>& Data, const FName& InOwnerName, bool bCreating)
{
	// Deprecated code path -- passes nullptr for Scene, which means it will only show defaults, and ignore world specific overrides.
	GameThread_UpdateContents(nullptr, InId, Data, InOwnerName, bCreating);
}

void FMaterialParameterCollectionInstanceResource::GameThread_Destroy()
{
	FMaterialParameterCollectionInstanceResource* Resource = this;
	ENQUEUE_RENDER_COMMAND(DestroyCollectionCommand)(
		[Resource](FRHICommandListImmediate& RHICmdList)
		{
			// Async RDG tasks can call FMaterialShader::SetParameters which touch material parameter collections.
			FRDGBuilder::WaitForAsyncExecuteTask();

			// Drop this resource's reference to the global default store, if it held one (AttachedSharedId is
			// only set for scene-less resources).  Per-scene stores are managed by FScene::UpdateParameterCollections.
			if (Resource->AttachedSharedId.IsValid())
			{
				GDefaultParameterCollectionBufferStore.Release(Resource->AttachedSharedId);
				Resource->AttachedSharedId = FGuid();
			}

			// Delete the resource instance on the RHI thread (avoids flushing the RHI thread).
			RHICmdList.EnqueueLambda([Resource](FRHICommandListImmediate&)
			{
				delete Resource;
			});
		}
	);
}

FMaterialParameterCollectionInstanceResource::FMaterialParameterCollectionInstanceResource() = default;

FMaterialParameterCollectionInstanceResource::~FMaterialParameterCollectionInstanceResource()
{
	// Buffers are owned by the stores now, not by the resource, so there is nothing to release here.
	// A scene-less resource must have already dropped its default-store reference in GameThread_Destroy.
	check(!AttachedSharedId.IsValid());
}

void FMaterialParameterCollectionInstanceResource::UpdateContents(FSceneInterface* Scene, const FGuid& InId, const TArray<FVector4f>& Data, const FName& InOwnerName, bool bCreating)
{
	check(IsInRenderingThread());

	Id = InId;
	OwnerName = InOwnerName;

	// Instances write into their FScene's per-world store (so per-world values stay independent);
	// scene-less resources (a collection's DefaultResource) write into the global default store.
	FMaterialParameterCollectionBufferStore* Store = Scene ? Scene->GetParameterCollectionBufferStore() : &GDefaultParameterCollectionBufferStore;
	const bool bUsingDefaultStore = (Store == &GDefaultParameterCollectionBufferStore);

	// Drop any global-default-store reference we held for a stale StateId, or if we're no longer using
	// the default store.  Per-scene stores are reconcile managed in FScene::UpdateParameterCollections,
	// so we never ref-count / detach those.
	if (AttachedSharedId.IsValid() && (!bUsingDefaultStore || AttachedSharedId != InId))
	{
		GDefaultParameterCollectionBufferStore.Release(AttachedSharedId);
		AttachedSharedId = FGuid();
	}

	if (Store && InId != FGuid() && Data.Num() > 0)
	{
		Store->UpdateBuffer(InId, Data, bCreating, OwnerName);

		// The global default store is reference counted.  Add a reference on first attach.
		if (bUsingDefaultStore && AttachedSharedId != InId)
		{
			Store->AddRef(InId);
			AttachedSharedId = InId;
		}
	}
}
