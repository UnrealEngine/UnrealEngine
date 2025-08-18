// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraDataChannel_GameplayBurst.h"
#include "NiagaraCommon.h"
#include "NiagaraDataChannelCommon.h"
#include "NiagaraComponent.h"

#include "BlueprintGameplayTagLibrary.h"
#include "GameFramework/Character.h"
#include "Misc/LargeWorldRenderPosition.h"

namespace NDCGameplayBurst_Local
{
	//Returns the grid cell for the given location and cell size.
	inline FInt64Vector3 GetCellCoords(FVector Location, double InvCellSize)
	{
		return FInt64Vector3(
			(int64)FMath::FloorToInt(Location.X * InvCellSize),
			(int64)FMath::FloorToInt(Location.Y * InvCellSize),
			(int64)FMath::FloorToInt(Location.Z * InvCellSize));
	}
};
 
//////////////////////////////////////////////////////////////////////////

UNiagaraDataChannelHandler* UNiagaraDataChannel_GameplayBurst::CreateHandler(UWorld* OwningWorld)const
{
	UNiagaraDataChannelHandler* NewHandler = NewObject<UNiagaraDataChannelHandler_GameplayBurst>(OwningWorld);
	NewHandler->Init(this);
	return NewHandler;
}

//////////////////////////////////////////////////////////////////////////

void FNDCMapEntry_GameplayBurst::Init(FNDCAccessContextInst& AccessContext, UNiagaraDataChannelHandler_MapBase* InOwner, const FNDCMapKey& Key)
{
	const UNiagaraDataChannelHandler_GameplayBurst* TypedOwner = CastChecked<UNiagaraDataChannelHandler_GameplayBurst>(InOwner);
	FNDCAccessContext_GameplayBurst& TypedContext = AccessContext.GetChecked<FNDCAccessContext_GameplayBurst>();

	Super::Init(AccessContext, InOwner, Key);

	UObject* SysToSpawn = TypedOwner->GetSystemToSpawn(AccessContext);

	int32 BoundsPadding = TypedContext.bOverrideBoundsPadding ? TypedContext.SystemBoundsPadding : TypedOwner->DefaultSystemBoundsPadding;
	bool bIsAttached = TypedContext.bAttachedToOwningComponent;
	if (bIsAttached)
	{
		AttachComponent = TypedContext.GetOwner();

		USceneComponent* Comp = TypedContext.GetOwner();
		check(Comp);

		FVector Location = Comp->GetComponentLocation();

		check(Data.IsValid());
		Data->SetLwcTile(FLargeWorldRenderScalar::GetTileFor(Location));

		if (SysToSpawn)
		{
			FBoxSphereBounds Bounds = Comp->CalcBounds(Comp->GetComponentToWorld());
			FVector Extents = Bounds.BoxExtent + BoundsPadding;
			if (UNiagaraComponent* NewComp = SpawnSystem(AccessContext.GetChecked<FNDCAccessContext_MapBase>(), SysToSpawn, Comp, Location, Extents, true))
			{
				//Add the attached state tag so we can be sure of how to handle FindData calls from it in future without having to re-gen attachment settings.
				NewComp->ComponentTags.Add(UNiagaraDataChannelHandler_GameplayBurst::AttachedComponentTag);
			}
		}
	}
	else
	{
		FVector Location = TypedContext.GetLocation();

		check(Data.IsValid());
		Data->SetLwcTile(FLargeWorldRenderScalar::GetTileFor(Location));

		if (SysToSpawn)
		{
			int32 CellSize = TypedContext.bOverrideCellSize ? TypedContext.CellSizeOverride : TypedOwner->DefaultCellSize;
			FVector CellExtents = FVector(CellSize * 0.5);
			FInt64Vector3 CellCoord = NDCGameplayBurst_Local::GetCellCoords(Location, 1.0 / CellSize);
			FVector CellCentre = FVector(CellCoord * CellSize) + CellExtents;
			CellExtents += FVector(BoundsPadding);
			
			SpawnSystem(AccessContext.GetChecked<FNDCAccessContext_MapBase>(), SysToSpawn, nullptr, CellCentre, CellExtents, true);
		}
	}
}

void FNDCMapEntry_GameplayBurst::Reset(const FNDCMapKey& Key)
{
	if (!AttachComponent.IsExplicitlyNull())
	{
		const UNiagaraDataChannelHandler_GameplayBurst* TypedOwner = CastChecked<UNiagaraDataChannelHandler_GameplayBurst>(Owner);
		for (TObjectPtr<UNiagaraComponent>& Comp : SpawnedComponents)
		{
			Comp->ComponentTags.Remove(UNiagaraDataChannelHandler_GameplayBurst::AttachedComponentTag);
		}
	}

	AttachComponent.Reset();

	Super::Reset(Key);
}

bool FNDCMapEntry_GameplayBurst::BeginFrame(float DeltaTime, FNiagaraWorldManager* OwningWorld, const FNDCMapKey& Key)
{
	//We also want to have our entry clean up if we're attached and the attach component is no longer valid.
	bool bAttachmentCompValid = AttachComponent.IsExplicitlyNull() || AttachComponent.IsValid();

	return Super::BeginFrame(DeltaTime, OwningWorld, Key) && bAttachmentCompValid;
}

//////////////////////////////////////////////////////////////////////////
//UNiagaraDataChannelHandler_GameplayBurst
//
// NDC handler specifically geared towards game play Burst FX.

UNiagaraDataChannelHandler_GameplayBurst::UNiagaraDataChannelHandler_GameplayBurst(FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UNiagaraDataChannelHandler_GameplayBurst::Init(const UNiagaraDataChannel* InChannel)
{
	Super::Init(InChannel);
	const UNiagaraDataChannel_GameplayBurst* NDCTyped = CastChecked<UNiagaraDataChannel_GameplayBurst>(InChannel);

	//Cache various data we want to calculate once or modify at runtime.
	DefaultCellSize = NDCTyped->GetGridCellSize();
	DefaultSystemBoundsPadding = NDCTyped->GetSystemBoundsPadding();
	AttachmentSettings = NDCTyped->GetAttachmentSettings();
}

bool FNDCGameplayBurstAttachmentSettings::UseAttachedPathForComponent(const USceneComponent* Component, bool bForce)const
{
	if (!Component)
	{
		return false;
	}

	//For attached NiagaraComponents we deal with their attach parent.
	if (const UNiagaraComponent* NiagaraComp = Cast<const UNiagaraComponent>(Component))
	{
		if (NiagaraComp->GetAttachParent())
		{
			Component = NiagaraComp->GetAttachParent();
		}
	}

	if (bForce)
	{
		return true;
	}

	//Is this component a specified type to use attached path?
	if (ComponentTypes.Contains(Component->GetClass()))
	{
		return true;
	}

	AActor* AttachParent = Component->GetAttachParentActor();
	if (AttachParent == nullptr)
	{
		AttachParent = Component->GetOwner();
	}

	if (AttachParent && GameplayTags.Num() > 0)
	{
		//Does the actor have any gameplay tags that would trigger the attached path?
		if (UBlueprintGameplayTagLibrary::HasAnyMatchingGameplayTags(AttachParent, GameplayTags))
		{
			return true;
		}
	}

	//Check the owners speed to check to auto attach to moving components/actors.
	if (SpeedThreshold >= 0.0f)
	{
		const UPrimitiveComponent* PrimComp = Cast<const UPrimitiveComponent>(Component);
		//If the searching component is not a Niagara component then we can bail out immediately for static objects without ever searching our PerComponentData map.
		if (MovementBaseUtility::IsDynamicBase(PrimComp))
		{
			FVector BaseVel = MovementBaseUtility::GetMovementBaseVelocity(PrimComp, NAME_None);
			if (BaseVel.SquaredLength() >= (SpeedThreshold * SpeedThreshold))
			{
				return true;
			}
		}

		// In the case of the niagara system during a read, we must check the attach parent
		if (AttachParent)
		{
			// Check the attached parent for movement.
			if (const UPrimitiveComponent* PrimitiveComponentBase = Cast<const UPrimitiveComponent>(AttachParent->GetRootComponent()))
			{
				FVector BaseVel = MovementBaseUtility::GetMovementBaseVelocity(PrimitiveComponentBase, NAME_None);
				if (BaseVel.SquaredLength() >= (SpeedThreshold * SpeedThreshold))
				{
					return true;
				}
			}
		}
	}

	return false;
}

const FName UNiagaraDataChannelHandler_GameplayBurst::AttachedComponentTag = FName(TEXT("NDCGameplayBurst_AttachedFX"));

void UNiagaraDataChannelHandler_GameplayBurst::GenerateKey(FNDCAccessContextInst& AccessContext, FNDCMapKeyWriter& KeyWriter)const
{
	FNDCAccessContext_GameplayBurst& TypedContext = AccessContext.GetChecked<FNDCAccessContext_GameplayBurst>();

	//First check whether we should use the attached path and route data to a per-component bucket or add to the regular world grid cell buckets.
	USceneComponent* Comp = TypedContext.GetOwner();

	bool bUseAttachedPath = false;

	if (Comp)
	{
		//If we are a spawned attached component need to use the attach parent.
		if (Comp->ComponentHasTag(AttachedComponentTag))
		{
			check(Comp->IsA<UNiagaraComponent>());
			bUseAttachedPath = true;
			Comp = Comp->GetAttachParent();
		}
		else
		{
			bUseAttachedPath = AttachmentSettings.UseAttachedPathForComponent(Comp, TypedContext.bForceAttachToOwningComponent);
		}
	}

	//Inform any interested calling code that we are using the attached path so dest data and all spawned FX are specific to the given owner component.
	TypedContext.bAttachedToOwningComponent = bUseAttachedPath;

	if (bUseAttachedPath)
	{
		//First key entry is an indicator for the main path being taken.
		//Should aid readability/debugging and avoid the very low chance of key conflicts between paths.
		uint8 KeyPrefix = 0;
		KeyWriter << KeyPrefix;

		//In the attached path we use the component ptr as key.
		uint32 ObjID = Comp->GetUniqueID();
		KeyWriter << ObjID;
	}
	else
	{
		uint8 KeyPrefix = 1;
		KeyWriter << KeyPrefix;

		//We're not attached so write our world grid cell to the key.
		FVector Location = TypedContext.GetLocation();
		int32 CellSize = TypedContext.bOverrideCellSize ? TypedContext.CellSizeOverride : DefaultCellSize;
		FInt64Vector3 CellCoord = NDCGameplayBurst_Local::GetCellCoords(Location, 1.0 / CellSize);
		KeyWriter << CellCoord;

		KeyWriter << TypedContext.GameplayTag.GetTagName();

		if(TypedContext.bOverrideCellSize)
		{
			KeyWriter << TypedContext.CellSizeOverride;
		}
	}

	Super::GenerateKey(AccessContext, KeyWriter);
}
