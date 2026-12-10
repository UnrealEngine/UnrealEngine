// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/AmbientLightingVolumeComponent.h"
#include "Engine/AmbientLightingVolume.h"
#include "Components/ArrowComponent.h"
#include "Components/BillboardComponent.h"
#include "MeshElementCollector.h"
#include "SceneInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "RenderingThread.h"
#include "StateStream/StateStreamSceneProxyUtils.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AmbientLightingVolumeComponent)

DEFINE_LOG_CATEGORY_STATIC(LogAmbientLightingVolume, Log, All);

static void MarkAllAmbientLightingVolumeComponentsDirty()
{
	for (TObjectIterator<UAmbientLightingVolumeComponent> It; It; ++It)
	{
		(*It)->MarkRenderStateDirty();
	}
}

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeAllowSceneCapture(
	TEXT("r.AmbientLightingVolume.AllowSceneCapture"),
	1,
	TEXT("Controls whether ALV scene captures are rendered in the scene. When zero, all ALV scene captures will be automatically disabled."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* /*Variable*/)
	{
			MarkAllAmbientLightingVolumeComponentsDirty();
	})
);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeAllowSkylightTint(
	TEXT("r.AmbientLightingVolume.AllowSkylightTint"),
	1,
	TEXT("Controls whether ambient lighting volume skylight tint is rendered in the scene. When zero, all tint is automatically disabled."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* /*Variable*/)
	{
			MarkAllAmbientLightingVolumeComponentsDirty();
	})
);

static void RefreshAllAmbientLightingVolumeCaptures()
{
	for (TObjectIterator<UAmbientLightingVolumeComponent> It; It; ++It)
	{
		UAmbientLightingVolumeComponent* Component = *It;

		if (Component->CaptureSource == EAmbientLightingVolumeCaptureSource::RuntimeCapture && !Component->HasAnyFlags(RF_ClassDefaultObject))
		{
			Component->RefreshCapture();
		}
	}
}

static FAutoConsoleCommand RefreshAllAmbientLightingVolumeCapturesCmd(
	TEXT("r.ReflectionCapture.Runtime.RefreshAll"),
	TEXT("Requests a re-render of every runtime reflection capture.  Useful with r.ReflectionCapture.Runtime.Mode 1 or 2, where captures otherwise render only once unless edited."),
	FConsoleCommandDelegate::CreateStatic(&RefreshAllAmbientLightingVolumeCaptures)
);

UAmbientLightingVolumeComponent::UAmbientLightingVolumeComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Mobility = EComponentMobility::Movable;

	SetRelativeScale3D(FVector(500.0f, 500.0f, 500.0f));
}

UAmbientLightingVolumeComponent::~UAmbientLightingVolumeComponent()
{
}

void UAmbientLightingVolumeComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
	Super::CreateRenderState_Concurrent(Context);

	bool bHidden = false;
#if WITH_EDITORONLY_DATA
	bHidden = GetOwner() ? GetOwner()->bHiddenEdLevel : false;
#endif // WITH_EDITORONLY_DATA
	if (!ShouldComponentAddToScene())
	{
		bHidden = true;
	}

	if (GetVisibleFlag() && !bHidden 
		&& ShouldComponentAddToScene() && ShouldRender() 
		&& IsRegistered() && (GetOuter() == NULL || !GetOuter()->HasAnyFlags(RF_ClassDefaultObject)) 
		&& (bUseSkyLightingTint || CaptureSource != EAmbientLightingVolumeCaptureSource::None))
	{
		UE::StateStream::FStateStreamProducer* GameProducer = UE::StateStream::GetGameProducer(GetWorld());
		if (!GameProducer)
		{
			return;
		}

		using namespace UE::StateStream::AmbientLightingVolume;
		const uint64 Serial = UE::StateStream::MakeEntitySerial();
		GameProducer->CreateEntityData(StateStreamHandle, FEntity{ .Serial = Serial }, UE::StateStream::GetClassTypeId(GetClass()), UE::StateStream::GetEntityMobility(Mobility));
		if (!StateStreamHandle.IsHandleValid())
		{
			return;
		}

		CaptureRecord.Settings = FAmbientLightingVolumeBuildSettings::FromComponent(*this);
		CaptureRecord.SourceCubemap = CaptureRecord.Settings.bCopiesSourceCubemap ? Cubemap.Get() : nullptr;
		CaptureRecord.ViewFeedback = new FAmbientLightingVolumeViewFeedback();
		CaptureRecord.Id = { Serial };

		// Every component is written with the entity, so all are valid when the renderer builds the proxy.
		StateStreamHandle.SetComponentData(FBuildComponent{ CaptureRecord.Settings, CaptureRecord.ViewFeedback });
		StateStreamHandle.SetComponentData(FTransformComponent{ GetComponentTransform() });
		StateStreamHandle.SetComponentData(FDataComponent{ FAmbientLightingVolumeRenderData::FromComponent(*this) });
		GetWorld()->Scene->RegisterAmbientLightingVolumeCapture(*this);
	}
}

void UAmbientLightingVolumeComponent::PostLoad()
{
	Super::PostLoad();

	// bUseRuntimeReflectionCapture was replaced by the CaptureSource enum
	if (bUseRuntimeReflectionCapture_DEPRECATED)
	{
		bUseRuntimeReflectionCapture_DEPRECATED = false;
		CaptureSource = EAmbientLightingVolumeCaptureSource::RuntimeCapture;
	}
}

void UAmbientLightingVolumeComponent::SendRenderTransform_Concurrent()
{
	Super::SendRenderTransform_Concurrent();
	SendRenderTransformCommand();
}

void UAmbientLightingVolumeComponent::DestroyRenderState_Concurrent()
{
	Super::DestroyRenderState_Concurrent();

	if (StateStreamHandle.IsHandleValid())
	{
		// Before the release: the capture budget drops the volume and frees its capture state by id.
		GetWorld()->Scene->UnregisterAmbientLightingVolumeCapture(*this);
		StateStreamHandle.ReleaseEntityData();
		CaptureRecord = {};
	}
}

void UAmbientLightingVolumeComponent::SendRenderTransformCommand()
{
	if (StateStreamHandle.IsHandleValid())
	{
		StateStreamHandle.SetComponentData(UE::StateStream::AmbientLightingVolume::FTransformComponent{ GetComponentTransform() });

#if WITH_EDITOR
		// Moving the volume changes what its runtime capture should see, and the proxy transform update alone won't re-render it.
		RequestEditorRecapture();
#endif // WITH_EDITOR
	}
}

void UAmbientLightingVolumeComponent::SendRenderDataCommand()
{
	if (StateStreamHandle.IsHandleValid())
	{
		StateStreamHandle.SetComponentData(UE::StateStream::AmbientLightingVolume::FDataComponent{ FAmbientLightingVolumeRenderData::FromComponent(*this) });

#if WITH_EDITOR
		// Tint is applied while the capture's cube faces are rendered, so it feeds back into the captured content, as do
		// the shape and transition parameters that decide where this volume applies.
		RequestEditorRecapture();
#endif // WITH_EDITOR
	}
}

void UAmbientLightingVolumeComponent::ApplySkyLightingTintEnabledChange()
{
	const bool bHasEntity = StateStreamHandle.IsHandleValid();
	const bool bNeedsEntity = bUseSkyLightingTint || CaptureSource != EAmbientLightingVolumeCaptureSource::None;
	const bool bNeededEntity = !bUseSkyLightingTint || CaptureSource != EAmbientLightingVolumeCaptureSource::None;
	// Needed before and still missing: no producer or no consumer, so a recreate would fail again.
	if (bHasEntity != bNeedsEntity && (bHasEntity || !bNeededEntity))
	{
		MarkRenderStateDirty();
	}
	else
	{
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetDiffuseTint(FLinearColor NewValue)
{
	NewValue = FAmbientLightingVolumeRenderData::SanitizeTint(NewValue);

	if (AreDynamicDataChangesAllowed() && DiffuseTint != NewValue)
	{
		DiffuseTint = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetSpecularTint(FLinearColor NewValue)
{
	NewValue = FAmbientLightingVolumeRenderData::SanitizeTint(NewValue);

	if (AreDynamicDataChangesAllowed() && SpecularTint != NewValue)
	{
		SpecularTint = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetUseSkyLightingTint(bool bNewValue)
{
	if (AreDynamicDataChangesAllowed() && bUseSkyLightingTint != bNewValue)
	{
		bUseSkyLightingTint = bNewValue;
		ApplySkyLightingTintEnabledChange();
	}
}

void UAmbientLightingVolumeComponent::SetVolumeSortPriority(int32 NewValue)
{
	NewValue = FAmbientLightingVolumeRenderData::SanitizeVolumeSortPriority(NewValue);

	if (AreDynamicDataChangesAllowed() && VolumeSortPriority != NewValue)
	{
		VolumeSortPriority = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetSoftTransitionDistance(float NewValue)
{
	NewValue = FAmbientLightingVolumeRenderData::SanitizeSoftTransitionDistance(NewValue);

	if (AreDynamicDataChangesAllowed() && SoftTransitionDistance != NewValue)
	{
		SoftTransitionDistance = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetCullDistance(float NewValue)
{
	NewValue = FAmbientLightingVolumeRenderData::SanitizeCullDistance(NewValue);

	if (AreDynamicDataChangesAllowed() && CullDistance != NewValue)
	{
		CullDistance = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetCullDistanceFadeRange(float NewValue)
{
	NewValue = FAmbientLightingVolumeRenderData::SanitizeCullDistance(NewValue);

	if (AreDynamicDataChangesAllowed() && CullDistanceFadeRange != NewValue)
	{
		CullDistanceFadeRange = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetVolumeShape(UAmbientLightingVolumeComponentShape NewValue)
{
	// Blueprint can produce an out-of-range shape through a byte-to-enum cast. Reject it rather than storing it.
	if (!FAmbientLightingVolumeRenderData::IsValidVolumeShape(NewValue))
	{
		UE_LOGF(LogAmbientLightingVolume, Warning, "SetVolumeShape called on '%ls' with an out of range shape (%d); ignoring.", *GetPathName(), int32(NewValue));
		return;
	}

	if (AreDynamicDataChangesAllowed() && VolumeShape != NewValue)
	{
		VolumeShape = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::SetBlendMode(UAmbientLightingVolumeComponentBlendMode NewValue)
{
	// Blueprint can produce an out-of-range blend mode through a byte-to-enum cast. Reject it rather than storing it.
	if (!FAmbientLightingVolumeRenderData::IsValidVolumeBlendMode(NewValue))
	{
		UE_LOGF(LogAmbientLightingVolume, Warning, "SetBlendMode called on '%ls' with an out of range blend mode (%d); ignoring.", *GetPathName(), int32(NewValue));
		return;
	}

	if (AreDynamicDataChangesAllowed() && BlendMode != NewValue)
	{
		BlendMode = NewValue;
		SendRenderDataCommand();
	}
}

void UAmbientLightingVolumeComponent::RefreshCapture(bool bFastRender, bool bSmoothBlend)
{
	if (CaptureSource == EAmbientLightingVolumeCaptureSource::None)
	{
		UE_LOGF(LogAmbientLightingVolume, Warning, "RefreshCapture called on '%ls' which does not have a scene capture (CaptureSource=None). Refresh is a no-op.", *GetPathName());
		return;
	}

	if (CaptureSource == EAmbientLightingVolumeCaptureSource::SpecifiedCubemap)
	{
		UE_LOGF(LogAmbientLightingVolume, Warning, "RefreshCapture called on '%ls' which uses a specified cubemap. Its content is fixed, so refresh is a no-op.", *GetPathName());
		return;
	}

	if (bSmoothBlend)
	{
		static const auto CVarSmoothBlendSlots = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.ReflectionCapture.Runtime.SmoothBlendSlots"));
		if (!CVarSmoothBlendSlots || CVarSmoothBlendSlots->GetValueOnGameThread() == 0)
		{
			UE_LOGF(LogAmbientLightingVolume, Warning, "RefreshCapture(bSmoothBlend=true) on '%ls' will pop instead of cross-fading because r.ReflectionCapture.Runtime.SmoothBlendSlots is 0. Set it >0 (max %d) to enable smooth refresh blends.", *GetPathName(), 4);
		}
	}

	bRefreshRequested = true;
	bFastRenderRequested = bFastRender;
	bSmoothBlendRequested = bSmoothBlend;
}

float UAmbientLightingVolumeComponent::ComputeCurrentRuntimeCaptureFade(double Now, float Duration) const
{
	if (RuntimeFade.StartValue == RuntimeFade.TargetValue)
	{
		return RuntimeFade.TargetValue;
	}
	if (Duration <= 0.0f)
	{
		return RuntimeFade.TargetValue;
	}
	const float Elapsed = static_cast<float>(Now - RuntimeFade.StartTime);
	const float Delta = Elapsed / Duration;
	const float Direction = (RuntimeFade.TargetValue >= RuntimeFade.StartValue) ? 1.0f : -1.0f;
	const float Value = RuntimeFade.StartValue + Direction * Delta;
	return FMath::Clamp(Value,
		FMath::Min(RuntimeFade.StartValue, RuntimeFade.TargetValue),
		FMath::Max(RuntimeFade.StartValue, RuntimeFade.TargetValue));
}

void UAmbientLightingVolumeComponent::RuntimeCaptureFadeIn(double Now, float FromValue, TArray<FRuntimeFadeEntry>& FadeEntries)
{
	RuntimeFade.StartValue = FromValue;
	RuntimeFade.TargetValue = 1.0f;
	RuntimeFade.StartTime = Now;
	FadeEntries.Add({ RuntimeFade, CaptureRecord.Id });
}

void UAmbientLightingVolumeComponent::RuntimeCaptureFadeOut(double Now, float FromValue, TArray<FRuntimeFadeEntry>& FadeEntries)
{
	RuntimeFade.StartValue = FromValue;
	RuntimeFade.TargetValue = 0.0f;
	RuntimeFade.StartTime = Now;
	FadeEntries.Add({ RuntimeFade, CaptureRecord.Id });
}

void UAmbientLightingVolumeComponent::RuntimeCaptureFadeSet(float Value, TArray<FRuntimeFadeEntry>& FadeEntries)
{
	RuntimeFade.StartValue = Value;
	RuntimeFade.TargetValue = Value;
	RuntimeFade.StartTime = 0.0;
	FadeEntries.Add({ RuntimeFade, CaptureRecord.Id });
}


#if WITH_EDITOR

void UAmbientLightingVolumeComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	FProperty* Property = PropertyChangedEvent.Property;
	const FName PropertyName = Property ? Property->GetFName() : NAME_None;

	if (PropertyName == TEXT("RelativeLocation") ||
		PropertyName == TEXT("RelativeRotation") ||
		PropertyName == TEXT("RelativeScale3D"))
	{
		SendRenderTransformCommand();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, DiffuseTint) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, SpecularTint) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, SoftTransitionDistance) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, CullDistance) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, CullDistanceFadeRange) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, VolumeSortPriority) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, VolumeShape) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, BlendMode))
	{
		DiffuseTint = FAmbientLightingVolumeRenderData::SanitizeTint(DiffuseTint);
		SpecularTint = FAmbientLightingVolumeRenderData::SanitizeTint(SpecularTint);
		SoftTransitionDistance = FAmbientLightingVolumeRenderData::SanitizeSoftTransitionDistance(SoftTransitionDistance);
		CullDistance = FAmbientLightingVolumeRenderData::SanitizeCullDistance(CullDistance);
		CullDistanceFadeRange = FAmbientLightingVolumeRenderData::SanitizeCullDistance(CullDistanceFadeRange);
		VolumeSortPriority = FAmbientLightingVolumeRenderData::SanitizeVolumeSortPriority(VolumeSortPriority);

		// Pushed to the live proxy rather than recreating the render state, which would cost a full recapture.
		SendRenderDataCommand();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, bUseSkyLightingTint))
	{
		ApplySkyLightingTintEnabledChange();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, RuntimeSkylightScale) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, MaxViewDistance) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, bFiniteFarPlane) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, PostProcessMaterial))
	{
		// Read off the component on the game thread when the runtime capture is dispatched, never mirrored onto the proxy, so
		// nothing needs to be sent - we only need the volume to capture again.
		RequestEditorRecapture();
	}
	else
	{
		MarkRenderStateDirty();
	}
}

void UAmbientLightingVolumeComponent::RequestEditorRecapture()
{
	if (CaptureSource != EAmbientLightingVolumeCaptureSource::RuntimeCapture)
	{
		return;
	}

	// Game worlds, PIE included, drive their own refreshes through RefreshCapture(), so only editor worlds recapture on edit.
	const UWorld* World = GetWorld();
	if (World && !World->IsGameWorld())
	{
		// Plain refresh: a fast render would hitch the editor with all six faces in one frame, and a cross-fade would only
		// smear the old content over an edit the user is watching for.
		RefreshCapture();
	}
}

#endif // WITH_EDITOR

#if WITH_EDITOR
#include "ObjectEditorUtils.h"
#endif

AAmbientLightingVolume::AAmbientLightingVolume(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UAmbientLightingVolumeComponent>(TEXT("NewAmbientLightingVolumeComponent")))
{
	AmbientLightingVolume = CreateDefaultSubobject<UAmbientLightingVolumeComponent>(TEXT("AmbientLightingVolumeComponent"));
	RootComponent = AmbientLightingVolume;

#if WITH_EDITORONLY_DATA

	if (!IsRunningCommandlet())
	{
		// Structure to hold one-time initialization
		struct FConstructorStatics
		{
			ConstructorHelpers::FObjectFinderOptional<UTexture2D> AmbientLightingVolumeTextureObject;
			FName ID_AmbientLightingVolume;
			FText NAME_AmbientLightingVolume;
			FConstructorStatics()
				: AmbientLightingVolumeTextureObject(TEXT("/Engine/EditorResources/S_SkyAtmosphere"))
				, ID_AmbientLightingVolume(TEXT("Lighting"))
				, NAME_AmbientLightingVolume(NSLOCTEXT("SpriteCategory", "Lighting", "Lighting"))
			{
			}
		};
		static FConstructorStatics ConstructorStatics;

		if (GetSpriteComponent())
		{
			GetSpriteComponent()->Sprite = ConstructorStatics.AmbientLightingVolumeTextureObject.Get();
			GetSpriteComponent()->SetRelativeScale3D(FVector(1.0f, 1.0f, 1.0f));
			GetSpriteComponent()->SpriteInfo.Category = ConstructorStatics.ID_AmbientLightingVolume;
			GetSpriteComponent()->SpriteInfo.DisplayName = ConstructorStatics.NAME_AmbientLightingVolume;
			GetSpriteComponent()->SetupAttachment(AmbientLightingVolume);
		}
	}
#endif // WITH_EDITORONLY_DATA

	PrimaryActorTick.bCanEverTick = false;

	SetHidden(false);
}
