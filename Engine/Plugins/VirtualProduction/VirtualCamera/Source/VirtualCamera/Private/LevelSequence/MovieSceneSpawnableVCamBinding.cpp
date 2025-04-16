// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelSequence/MovieSceneSpawnableVCamBinding.h"

#include "CineCameraActor.h"
#include "Components/InputComponent.h"
#include "Engine/Engine.h"
#include "MovieScene.h"
#include "VCamComponent.h"

#if WITH_EDITOR
#include "ITakeRecorderSourcesModule.h"
#endif

namespace UE::VirtualCamera
{
struct FVCamInfo
{
	const AActor* Actor;
	UVCamComponent* VCamComponent;
	UCineCameraComponent* Camera;

	explicit FVCamInfo(TNotNull<const UObject*> SourceObject)
		: Actor(SourceObject->IsA<AActor>() ? Cast<AActor>(SourceObject) : SourceObject->GetTypedOuter<AActor>())
		, VCamComponent(Actor ? Actor->FindComponentByClass<UVCamComponent>() : nullptr)
		, Camera(VCamComponent ? VCamComponent->GetTargetCamera() : nullptr)
	{}

	bool ShouldRecordAsCineCamera() const { return VCamComponent != nullptr && Camera != nullptr && VCamComponent->GetRecordAsCineCamera(); }
};
}

#if WITH_EDITOR
bool UMovieSceneSpawnableVCamBinding::CanRecordComponent(const UE::TakeRecorderSources::FCanRecordArgs& InArgs)
{
	// If recording as cine camera, prevent the following components
	const UE::VirtualCamera::FVCamInfo VCamInfo(InArgs.ObjectToRecord);
	const bool bIsVCamComponent = VCamInfo.ShouldRecordAsCineCamera() && InArgs.ObjectToRecord == VCamInfo.VCamComponent;
	const bool bIsInputComponent = VCamInfo.ShouldRecordAsCineCamera() && InArgs.ObjectToRecord == VCamInfo.VCamComponent->GetInputComponent();
	return !bIsVCamComponent && !bIsInputComponent;
}
#endif

bool UMovieSceneSpawnableVCamBinding::SupportsBindingCreationFromObject(const UObject* SourceObject) const
{
	if (!SourceObject)
	{
		return false;
	}

	return UE::VirtualCamera::FVCamInfo(SourceObject).ShouldRecordAsCineCamera();
}

UMovieSceneCustomBinding* UMovieSceneSpawnableVCamBinding::CreateNewCustomBinding(UObject* SourceObject, UMovieScene& OwnerMovieScene)
{
	const UE::VirtualCamera::FVCamInfo VCamInfo(SourceObject);
	if (!SourceObject || !VCamInfo.ShouldRecordAsCineCamera()) // We don't expect this to happen as SupportsBindingCreationFromObject rejects this case.
	{
		return nullptr;
	}
	
	const FName TemplateName = MakeUniqueObjectName(&OwnerMovieScene, UObject::StaticClass(), SourceObject ? SourceObject->GetFName() : TEXT("EmptyBinding"));
	const FName InstancedBindingName = MakeUniqueObjectName(&OwnerMovieScene, UObject::StaticClass(), *FString(TemplateName.ToString() + TEXT("_CustomBinding")));

	ACineCameraActor* CineCameraActor = NewObject<ACineCameraActor>(&OwnerMovieScene, TemplateName, SourceObject->GetFlags() & ~RF_Transient | RF_Transactional | RF_Public);
	if (!CineCameraActor)
	{
		return nullptr;
	}
	
	UEngine::FCopyPropertiesForUnrelatedObjectsParams CopyParams;
	CopyParams.bNotifyObjectReplacement = false;
	CopyParams.bPreserveRootComponent = false;
	CopyParams.bPerformDuplication = true;
	UEngine::CopyPropertiesForUnrelatedObjects(SourceObject, CineCameraActor, CopyParams);
	
	CineCameraActor->Tags.Remove(TEXT("SequencerActor"));
	CineCameraActor->Tags.Remove(TEXT("SequencerPreviewActor"));
	CineCameraActor->DetachFromActor(FDetachmentTransformRules(EDetachmentRule::KeepRelative, false));
#if WITH_EDITORONLY_DATA
	CineCameraActor->bIsEditorPreviewActor = false;
#endif
	
	UMovieSceneSpawnableVCamBinding* Binding = NewObject<UMovieSceneSpawnableVCamBinding>(&OwnerMovieScene, GetClass(), InstancedBindingName, RF_Transactional);
	Binding->SetObjectTemplate(CineCameraActor);
	return Binding;
}

#if WITH_EDITOR
FText UMovieSceneSpawnableVCamBinding::GetBindingTypePrettyName() const
{
	return NSLOCTEXT("VirtualCamera", "MovieSceneSpawnableVCamBinding", "Spawnable Virtual Camera");
}
#endif