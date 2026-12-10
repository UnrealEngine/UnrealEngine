// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewportHoverEffects.h"

#include "Components/PrimitiveComponent.h"
#include "GameFramework/Actor.h"
#include "Model.h"
#include "UObject/GCObject.h"

TSet<FViewportHoverTarget> FViewportHoverEffects::HoveredObjects;

void FViewportHoverEffects::AddHoverEffect( const FViewportHoverTarget& InHoverTarget )
{
	AActor* ActorUnderCursor = InHoverTarget.HoveredActor;
	UModel* ModelUnderCursor = InHoverTarget.HoveredModel;

	if( ActorUnderCursor != nullptr )
	{
		for (UActorComponent* Component : ActorUnderCursor->GetComponents())
		{
			UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component);
			if (PrimitiveComponent && PrimitiveComponent->IsRegistered())
			{
				PrimitiveComponent->PushHoveredToProxy( true );
			}
		}
	}
	else if (ModelUnderCursor != nullptr)
	{
		check( InHoverTarget.ModelSurfaceIndex != INDEX_NONE );
		check( InHoverTarget.ModelSurfaceIndex < (uint32)ModelUnderCursor->Surfs.Num() );
		FBspSurf& Surf = ModelUnderCursor->Surfs[ InHoverTarget.ModelSurfaceIndex ];
		Surf.PolyFlags |= PF_Hovered;
	}
}

void FViewportHoverEffects::RemoveHoverEffect( const FViewportHoverTarget& InHoverTarget )
{
	AActor* CurHoveredActor = InHoverTarget.HoveredActor;
	if( CurHoveredActor != nullptr )
	{
		for (UActorComponent* Component : CurHoveredActor->GetComponents())
		{
			UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component);
			if (PrimitiveComponent && PrimitiveComponent->IsRegistered())
			{
				check(PrimitiveComponent->IsRegistered());
				PrimitiveComponent->PushHoveredToProxy( false );
			}
		}
	}

	UModel* CurHoveredModel = InHoverTarget.HoveredModel;
	if( CurHoveredModel != nullptr )
	{
		if( InHoverTarget.ModelSurfaceIndex != INDEX_NONE &&
			InHoverTarget.ModelSurfaceIndex < (uint32)CurHoveredModel->Surfs.Num() )
		{
			FBspSurf& Surf = CurHoveredModel->Surfs[ InHoverTarget.ModelSurfaceIndex ];
			Surf.PolyFlags &= ~PF_Hovered;
		}
	}
}

void FViewportHoverEffects::ClearHoverFromObjects()
{
	// Clear hover feedback for any actor's that were previously drawing a hover cue
	if( HoveredObjects.Num() > 0 )
	{
		for( TSet<FViewportHoverTarget>::TIterator It( HoveredObjects ); It; ++It )
		{
			FViewportHoverTarget& CurHoverTarget = *It;
			RemoveHoverEffect( CurHoverTarget );
		}

		HoveredObjects.Empty();
	}
}

namespace
{
#if 0
	/** Roots the UObjects referenced by the shared hover set (previously done by FLevelEditorViewportClient::AddReferencedObjects) */
	class FViewportHoverEffectsReferencer : public FGCObject
	{
	public:
		virtual void AddReferencedObjects( FReferenceCollector& Collector ) override
		{
			for( TSet<FViewportHoverTarget>::TIterator It( FViewportHoverEffects::HoveredObjects ); It; ++It )
			{
				FViewportHoverTarget& CurHoverTarget = *It;
				Collector.AddReferencedObject( CurHoverTarget.HoveredActor );
				Collector.AddReferencedObject( CurHoverTarget.HoveredModel );
			}
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("FViewportHoverEffects");
		}
	};

	FViewportHoverEffectsReferencer GViewportHoverEffectsReferencer;
#endif
}
