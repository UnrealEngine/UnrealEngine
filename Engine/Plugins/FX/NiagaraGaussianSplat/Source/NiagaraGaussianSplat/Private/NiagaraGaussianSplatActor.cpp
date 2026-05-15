// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatActor.h"

#include "NiagaraComponent.h"
#include "GaussianSplatComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraGaussianSplatActor)

ANiagaraGaussianSplatActor::ANiagaraGaussianSplatActor()
{
	USceneComponent* SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	RootComponent = SceneRoot;

	NiagaraComponent = CreateDefaultSubobject<UNiagaraComponent>(TEXT("NiagaraComponent0"));
	NiagaraComponent->SetupAttachment(RootComponent);

	NiagaraGaussianSplatComponent = CreateDefaultSubobject<UGaussianSplatComponent>(TEXT("NiagaraGaussianSplatComponent"));
	NiagaraGaussianSplatComponent->SetupAttachment(RootComponent);

	if (!IsTemplate())
	{
		UpdateComponentVisibilitySinkHandle = IConsoleManager::Get().RegisterConsoleVariableSink_Handle(
			FConsoleCommandDelegate::CreateUObject(this, &ANiagaraGaussianSplatActor::UpdateComponentVisibility));
		UpdateComponentVisibility();
	}

//#if WITH_EDITORONLY_DATA
//	SpriteComponent = CreateEditorOnlyDefaultSubobject<UBillboardComponent>(TEXT("Sprite"));
//	ArrowComponent = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("ArrowComponent0"));
//
//	if (!IsRunningCommandlet())
//	{
//		// Structure to hold one-time initialization
//		struct FConstructorStatics
//		{
//			ConstructorHelpers::FObjectFinderOptional<UTexture2D> SpriteTextureObject;
//			FName ID_Effects;
//			FText NAME_Effects;
//			FConstructorStatics()
//				: SpriteTextureObject(TEXT("/Niagara/Icons/S_ParticleSystem"))
//				, ID_Effects(TEXT("Effects"))
//				, NAME_Effects(NSLOCTEXT("SpriteCategory", "Effects", "Effects"))
//			{
//			}
//		};
//		static FConstructorStatics ConstructorStatics;
//
//		if (SpriteComponent)
//		{
//			SpriteComponent->Sprite = ConstructorStatics.SpriteTextureObject.Get();
//			SpriteComponent->SetRelativeScale3D_Direct(FVector(0.5f, 0.5f, 0.5f));
//			SpriteComponent->bHiddenInGame = true;
//			SpriteComponent->bIsScreenSizeScaled = true;
//			SpriteComponent->SpriteInfo.Category = ConstructorStatics.ID_Effects;
//			SpriteComponent->SpriteInfo.DisplayName = ConstructorStatics.NAME_Effects;
//			SpriteComponent->SetupAttachment(NiagaraComponent);
//			SpriteComponent->bReceivesDecals = false;
//		}
//
//		if (ArrowComponent)
//		{
//			ArrowComponent->ArrowColor = FColor(0, 255, 128);
//
//			ArrowComponent->ArrowSize = 1.5f;
//			ArrowComponent->bTreatAsASprite = true;
//			ArrowComponent->bIsScreenSizeScaled = true;
//			ArrowComponent->SpriteInfo.Category = ConstructorStatics.ID_Effects;
//			ArrowComponent->SpriteInfo.DisplayName = ConstructorStatics.NAME_Effects;
//			ArrowComponent->SetupAttachment(NiagaraComponent);
//			ArrowComponent->SetUsingAbsoluteScale(true);
//#if WITH_EDITOR
//			ArrowComponent->SetIgnoreBoundsForEditorFocus(true);
//#endif
//		}
//#endif // WITH_EDITORONLY_DATA
//	}
}

ANiagaraGaussianSplatActor::~ANiagaraGaussianSplatActor()
{
	IConsoleManager::Get().UnregisterConsoleVariableSink_Handle(UpdateComponentVisibilitySinkHandle);
}

#if WITH_EDITOR
bool ANiagaraGaussianSplatActor::GetReferencedContentObjects(TArray<UObject*>& Objects) const
{
	Super::GetReferencedContentObjects(Objects);

	if (!GaussianSplat::IsEnabled() && NiagaraComponent)
	{
		if (UNiagaraSystem* System = NiagaraComponent->GetAsset())
		{
			Objects.Add(System);
		}
	}

	return true;

}
#endif

void ANiagaraGaussianSplatActor::UpdateComponentVisibility()
{
	const bool bEnabled = GaussianSplat::IsEnabled();
	NiagaraGaussianSplatComponent->SetVisibility(bEnabled);
	NiagaraComponent->SetAutoActivate(!bEnabled);

	if (bEnabled)
	{
		NiagaraComponent->DeactivateImmediate();
	}
	else
	{
		NiagaraComponent->Activate(true);
	}
	NiagaraComponent->SetVisibility(!bEnabled);
}
