// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextDisplayComponent.h"

#include "AutoRTFM.h"
#include "Components/TextRenderComponent.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "TimerManager.h"
#include "TransformEntityComponent.h"
#include "UnrealClient.h"
#include "UObject/ConstructorHelpers.h"
#include "SceneGraph.float_range.gen.ipp"
#include "SceneGraph.text_display_component.gen.ipp"
#include "IVerseModule.h"
#include "ILocalizableMessageModule.h"
#include "Localization/VerseLocalizationProcessor.h"
#include "Internationalization/Internationalization.h"
#include "LocalizableMessageProcessor.h"
#include "LocalizationContext.h"
#if WITH_EDITOR
#include "Editor.h"
#include "EditorViewportClient.h"
#include "UnrealEdGlobals.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextDisplayComponent)

DEFINE_LOG_CATEGORY(LogTextDisplayComponent)

const TCHAR* const TextMaterialPath = TEXT("/EntityFramework/Materials/TextMaterial");
const FName TextMaterialOpacityParameterName = TEXT("Opacity");

namespace verse
{
	TEXT_DISPLAY_COMPONENT_IMPL()

	void text_display_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
		checkf(TransformComponent.IsValid(), TEXT("Expecting a valid transform component"));
	}

	void text_display_component::OnAddedToSceneInternal()
	{
		component::OnAddedToSceneInternal();

		CreateImplementation();
	}

	void text_display_component::OnRemovingFromSceneInternal()
	{
		if (TextDisplayProxy)
		{
			// Removal can run closed inside a Verse transaction, and destroying an actor notifies editor listeners that cannot run there.
			// The destroy then waits for the commit, and runs right away from open code.
			TWeakObjectPtr<ATextDisplayProxyActor> WeakProxy = TextDisplayProxy.Get();
			UE_AUTORTFM_ONCOMMIT(WeakProxy)
			{
				if (ATextDisplayProxyActor* Proxy = WeakProxy.Get())
				{
					Proxy->Destroy();
				}
			};
			TextDisplayProxy = nullptr;
		}

		if (TransformComponent.IsValid())
		{
			TransformComponent.Reset();
			FExecutionManager::Get().Unregister(UpdateTransformConnector);
		}

#if WITH_EDITOR
		if (SelectedCorrespondingActor && SelectedCorrespondingActor->IsUnreachable())
		{
			SelectedCorrespondingActor = nullptr;
		}
#endif	// WITH_EDITOR

		component::OnRemovingFromSceneInternal();
	}

	void text_display_component::Enable()
	{
		SetEnabled(true);
	}

	void text_display_component::Disable()
	{
		SetEnabled(false);
	}

	void text_display_component::SetEnabled(bool IsEnabled)
	{
		Enabled.Set(IsEnabled, this);

		if (TextDisplayProxy)
		{
			TextDisplayProxy->SetEnabled(IsEnabled);
		}
	}

	TOptional<EVerseTrue> text_display_component::IsEnabled()
	{
		return Enabled.Get() 
			? TOptional<EVerseTrue>{EVerseTrue::Value} 
			: TOptional<EVerseTrue>{};
	}

	void text_display_component::SetMessage(TNonNullPtr<verse::message> InMessage)
	{
		IVerseModule& VerseModule = IVerseModule::Get();
		verse::FLocalizationProcessor& Processor = VerseModule.GetLocalizationProcessor();

		Message = InMessage;

		if (TextDisplayProxy && InMessage.IsInitialized())
		{
			TextDisplayProxy->SetLocalizableMessage(Processor.ToLocalizableMessage(InMessage, TextDisplayProxy));
		}
		//else
		//{
		//	UE_LOGF_FUNC(LogTextDisplayComponent, Warning, "%ls%ls",
		//		TextDisplayProxy? TEXT("") : TEXT("TextDisplayProxy is nullptr "),
		//		InMessage.IsInitialized()? TEXT("") : TEXT("InMessage is not initialized")
		//	);
		//}
	}

#if WITH_EDITOR
	void text_display_component::SetHiddenInEditor(bool bHidden)
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->SetIsTemporarilyHiddenInEditor(bHidden);
		}
	}
	
	void text_display_component::SetRenderAsSelected(bool bSelected)
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->bRenderSelected = bSelected;
			TextDisplayProxy->PushSelectionToProxies();
			TextDisplayProxy->MarkComponentsRenderStateDirty();
		}
	}
#endif //WITH_EDITOR

	void text_display_component::OnRep_Enabled()
	{
		SetEnabled(Enabled.Get());
	}

	void text_display_component::OnRep_Message()
	{
		IVerseModule& VerseModule = IVerseModule::Get();
		verse::FLocalizationProcessor& Processor = VerseModule.GetLocalizationProcessor();

		if (TextDisplayProxy)
		{
			TextDisplayProxy->SetLocalizableMessage(Processor.ToLocalizableMessage(Message.Get(), TextDisplayProxy));
		}
		//else
		//{
		//	UE_LOGF_FUNC(LogTextDisplayComponent, Warning, "%ls",
		//		TextDisplayProxy? TEXT("") : TEXT("TextDisplayProxy is nullptr ")
		//	);
		//}
	}

	void text_display_component::OnRep_Color()
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->SetColor(verse::Colors::ToFColor(Color.Get()));
		}
	}

	void text_display_component::OnRep_VisibleDistance()
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->SetVisibleDistance(VisibleDistance.Get());
		}
	}
	
	void text_display_component::OnRep_FadeInTime()
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->SetFadeInTime(FadeInTime.Get());
		}
	}
	
	void text_display_component::OnRep_FadeOutTime()
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->SetFadeOutTime(FadeOutTime.Get());
		}
	}

	void text_display_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		text_display_component* TextComponent = (text_display_component*)InThis;
		check(TextComponent);

		Collector.AddReferencedObject(TextComponent->TextDisplayProxy, TextComponent);
#if WITH_EDITOR
		Collector.AddReferencedObject(TextComponent->SelectedCorrespondingActor, TextComponent);
#endif //WITH_EDITOR
	}

	void text_display_component::CreateImplementation()
	{
		// If this is being called on a dedicated server, do nothing.
		const UWorld* const World = GetWorld();
		const bool IsDedicatedServer = World && World->GetNetMode() == NM_DedicatedServer;
		if (IsDedicatedServer)
		{
			return;
		}

		// If the text display proxy does not already exist, create it.
		if (!TextDisplayProxy)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient; // Make sure this actor is not part of the undo redo (default value is RF_Transitional)
#if WITH_EDITOR
			SpawnParameters.bHideFromSceneOutliner = true;
#endif // WITH_EDITOR

			const FTransform Transform = TransformComponent->GetGlobalFTransform();
			TextDisplayProxy = Cast<ATextDisplayProxyActor>(GetWorldChecked()->SpawnActor(ATextDisplayProxyActor::StaticClass(), &Transform, SpawnParameters));
			check(TextDisplayProxy);

			// Call SetText here. It will correctly call the localization functions to pass the right value to the proxy.
			SetMessage(Message.Get());

			TextDisplayProxy->SetColor(verse::Colors::ToFColor(Color.Get()));

			TextDisplayProxy->SetVisibleDistance(VisibleDistance.Get());
			TextDisplayProxy->SetFadeInTime(FadeInTime.Get());
			TextDisplayProxy->SetFadeOutTime(FadeOutTime.Get());

			TextDisplayProxy->Initialize(this, Enabled.Get());

#if WITH_EDITOR
			TextDisplayProxy->SelectionEntity = Entity;
#endif // WITH_EDITOR

			if (TransformComponent.IsValid())
			{
				// Consumes the finalized entity transform right after the TransformComputation graph
				FUpdateDependencies Deps;
				Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
				UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(World).RegisterObject(this, &text_display_component::UpdateTransform, Deps);
			}
		}
	}

	void text_display_component::UpdateTransform(float DeltaTime)
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->UpdateTransform(TransformComponent->GetGlobalFTransform());
		}
	}

	void text_display_component::UpdateTick(float DeltaTime)
	{
		if (TextDisplayProxy)
		{
			TextDisplayProxy->UpdateTick(DeltaTime);
		}
	}
}

FName ATextDisplayProxyActor::TextComponentName(TEXT("TextComponent"));

ATextDisplayProxyActor::ATextDisplayProxyActor()
	: AActor()
{
	TextRenderComponent = CreateDefaultSubobject<UTextRenderComponent>(TEXT("TextRenderComponent"));
	RootComponent = TextRenderComponent;

	if (TextRenderComponent)
	{
		ConstructorHelpers::FObjectFinder<UMaterialInterface> TextMaterialRef(TextMaterialPath);
		if (TextMaterialRef.Succeeded())
		{
			TextMaterialInstanceDynamic = UMaterialInstanceDynamic::Create(TextMaterialRef.Object, TextRenderComponent);
		}

		// TODO: Expose these parameters as per https://jira.it.epicgames.com/browse/FORT-710632.
		TextRenderComponent->SetHorizontalAlignment(EHTA_Center);
		TextRenderComponent->SetVerticalAlignment(EVRTA_TextCenter);

		if (TextMaterialInstanceDynamic)
		{
			TextRenderComponent->SetMaterial(0, TextMaterialInstanceDynamic);
		}

	}
}

#if WITH_EDITOR

bool ATextDisplayProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle ATextDisplayProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}

#endif // WITH_EDITOR

void ATextDisplayProxyActor::Initialize(TNotNull<const verse::text_display_component*> Creator, bool Enabled)
{
	SetEnabled(Enabled);

	const bool IsInsideVisibleRange = IsInsideVisibleDistance();
	const bool IsVisible = bEnabled && IsInsideVisibleRange;
	Opacity = IsVisible ? 1.0f : 0.0f;
	DesiredOpacity = Opacity;
	UpdateTextRenderVisibility();
}

void ATextDisplayProxyActor::UpdateTick(float DeltaTime)
{
	if (!TextRenderComponent)
	{
		return;
	}

	const bool ReadyToStartNextFade = Opacity == 0.f || Opacity == 1.f;
	if (ReadyToStartNextFade)
	{
		const bool IsInsideVisibleRange = IsInsideVisibleDistance();
		DesiredOpacity = (bEnabled && IsInsideVisibleRange) ? 1.0f : 0.0f;
	}

	if (DesiredOpacity != Opacity)
	{
		const float DesiredDeltaOpacity = DesiredOpacity - Opacity;
		const float MaximumAbsoluteDeltaOpacity = DesiredDeltaOpacity > 0
			? (FadeInTime > 0.f ? DeltaTime / FadeInTime : 1.f)
			: (FadeOutTime > 0.f ? DeltaTime / FadeOutTime : 1.f);
		const float DeltaOpacity = FMath::Min(FMath::Abs(DesiredDeltaOpacity), MaximumAbsoluteDeltaOpacity) * FMath::Sign(DesiredDeltaOpacity);
		Opacity += DeltaOpacity;

		// Disable ticking until the component is enabled again.
		if (Opacity == 0.f && !bEnabled)
		{
			SetTickEnabled(false);
		}

		if (TextRenderComponent && TextMaterialInstanceDynamic)
		{
			TextMaterialInstanceDynamic->SetScalarParameterValue(TextMaterialOpacityParameterName, Opacity);
			UpdateTextRenderVisibility();
		}
	}
}

void ATextDisplayProxyActor::Destroyed()
{
	// Disconnect from the execution manager. This must currently be done manually.
	SetTickEnabled(false);
}

void ATextDisplayProxyActor::UpdateTransform(const FTransform& InTransform)
{
	if (TextRenderComponent)
	{
		SetActorTransform(InTransform);
	}
}

void ATextDisplayProxyActor::SetEnabled(bool Enabled)
{
	if (Enabled == bEnabled)
	{
		return;
	}

	bEnabled = Enabled;

	if (bEnabled)
	{
		// We need to tick in case we enter or exit the visible range.
		SetTickEnabled(true);
	}
	else if (Opacity == 0.f)
	{
		// The component is disabled and is not currently visible, so disable ticking.
		SetTickEnabled(false);
	}
}

void ATextDisplayProxyActor::SetLocalizableMessage(FLocalizableMessage&& InLocalizableMessage)
{
	if (LocalizableMessage != InLocalizableMessage)
	{
		LocalizableMessage = MoveTemp(InLocalizableMessage);
		if (TextRenderComponent)
		{
			FLocalizationContext LocContext(this);
			ILocalizableMessageModule& LocalizableMessageModule = ILocalizableMessageModule::Get();
			FLocalizableMessageProcessor& Processor = LocalizableMessageModule.GetLocalizableMessageProcessor();
			TextRenderComponent->SetText(Processor.Localize(LocalizableMessage, LocContext));
			UpdateTextRenderVisibility();
		}
	}
}

void ATextDisplayProxyActor::SetColor(const FColor& InputColor)
{
	if (Color == InputColor)
	{
		return;
	}

	Color = InputColor;

	if (TextRenderComponent)
	{
		TextRenderComponent->SetTextRenderColor(Color);
	}
}

void ATextDisplayProxyActor::SetVisibleDistance(const verse::float_range& VisibleDistance)
{
	VisibleDistanceMinimumSquared = VisibleDistance.Minimum * VisibleDistance.Minimum;
	VisibleDistanceMaximumSquared = VisibleDistance.Maximum * VisibleDistance.Maximum;
}

void ATextDisplayProxyActor::SetFadeInTime(float InputFadeInTime)
{
	FadeInTime = InputFadeInTime;
}

void ATextDisplayProxyActor::SetFadeOutTime(float InputFadeOutTime)
{
	FadeOutTime = InputFadeOutTime;
}

void ATextDisplayProxyActor::SetTickEnabled(bool TickEnabled)
{
	if (TickEnabled == bTickEnabled)
	{
		return;
	}
	bTickEnabled = TickEnabled;

	if (TickEnabled)
	{
		FUpdateDependencies Dependencies;
		UpdateTickConnector = FExecutionManager::Get().RegisterObject(this, &ATextDisplayProxyActor::UpdateTick, Dependencies);
	}
	else
	{
		FExecutionManager::Get().Unregister(UpdateTickConnector);
	}
}

bool ATextDisplayProxyActor::GetCameraPosition(FVector& CameraPosition) const
{
	const UWorld* const World = GetWorld();
	if (!World)
	{
		return false;
	}

	const APlayerController* const PlayerController = World->GetFirstPlayerController();
	if (!PlayerController)
	{
		return false;
	}

	const APlayerCameraManager* const PlayerCameraManager = PlayerController->PlayerCameraManager;
	if (!PlayerCameraManager)
	{
		return false;
	}

	// Measure the distance between the active camera and the actor's transform
	CameraPosition = PlayerCameraManager->GetCameraLocation();
	return true;
}

bool ATextDisplayProxyActor::IsInsideVisibleDistance() const
{
	// TODO: In the future, we'd like to allow text to distance fade in the editor as well. However, there is no easy way 
	// to get an editor tick in a verse component, and the position of the editor camera is only available in editor modules.
	//
	// Always consider distance valid in the editor.
	const UWorld* const World = GetWorld();
	const bool IsInEditor = World && World->WorldType == EWorldType::Editor;
	if (IsInEditor)
	{
		return true;
	}

	// Attempt to get the camera position.
	FVector CameraPosition;
	const bool GotCameraPosition = GetCameraPosition(CameraPosition);
	if (!GotCameraPosition)
	{
		return false;
	}

	// Measure the distance between the active camera and the actor's transform.
	const FVector Location = GetActorLocation();
	const float DistanceSquared = FVector::DistSquared(CameraPosition, Location);
	const bool CurrentlyInsideVisibleRange = VisibleDistanceMinimumSquared < DistanceSquared && DistanceSquared < VisibleDistanceMaximumSquared;
	return CurrentlyInsideVisibleRange;
}

void ATextDisplayProxyActor::UpdateTextRenderVisibility()
{
	if (TextRenderComponent)
	{
		const bool Visible = Opacity > 0 && !TextRenderComponent->Text.IsEmptyOrWhitespace();
		TextRenderComponent->SetRenderInMainPass(Visible);
	}
}
