// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Assets/AssetTypes.h"
#include "Colors/VerseColor.h"
#include "Component.h"
#include "IForwardsSelectionToTypedElement.h"
#include "GameFramework/Actor.h"
#include "LocalizableMessage.h"
#include "Localization/VerseMessage.h"
#include "Logging/LogMacros.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UpdateConnector.h"

#include "SceneGraph.float_range.gen.h"
#include "SceneGraph.text_display_component.gen.h"

#include "TextDisplayComponent.generated.h"

#define UE_API COMPONENT_API

COMPONENT_API DECLARE_LOG_CATEGORY_EXTERN(LogTextDisplayComponent, Log, All);

class ATextDisplayProxyActor;
class UTextRenderComponent;

namespace verse
{
	class entity;
	class transform_component;

	struct float_range
	{
		FLOAT_RANGE_BODY()

		double Minimum;
		double Maximum;
	};

	class text_display_component : public component
	{
		TEXT_DISPLAY_COMPONENT_DEF();

	public:
		// component interface
		COMPONENT_API virtual void OnInitializedInternal() override;
		COMPONENT_API virtual void OnAddedToSceneInternal() override;
		COMPONENT_API virtual void OnRemovingFromSceneInternal() override;

		void Enable();
		void Disable();
		void SetEnabled(bool IsEnabled);
		TOptional<EVerseTrue> IsEnabled();

		void SetMessage(TNonNullPtr<verse::message> InMessage);

#if WITH_EDITOR
		COMPONENT_API virtual void SetHiddenInEditor(bool bHidden) override;
		COMPONENT_API virtual void SetRenderAsSelected(bool bSelected) override;
#endif // WITH_EDITOR

	protected:
		COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	private:
		COMPONENT_API virtual void UpdateTransform(float DeltaTime);

		void UpdateTick(float DeltaTime);

		void CreateImplementation();

		void OnRep_Enabled();
		void OnRep_Message();
		void OnRep_Font();
		void OnRep_Color();
		void OnRep_VisibleDistance();
		void OnRep_FadeInTime();
		void OnRep_FadeOutTime();

		TWeakObjectPtr<transform_component> TransformComponent;
		TObjectPtr<ATextDisplayProxyActor> TextDisplayProxy;

		FUpdateConnector UpdateTransformConnector;

#if WITH_EDITOR
		TObjectPtr<AActor> SelectedCorrespondingActor;
#endif // WITH_EDITOR

		TPtr<bool> Enabled;
		// TODO: Use a message instead of a string once messages can be exposed to the editor. (FORT-733643)
		TPtr<TNonNullPtr<verse::message>> Message{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TPtr<TNonNullPtr<verse::font>> Font{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TPtr<verse::color> Color;
		TPtr<float_range> VisibleDistance;
		TPtr<double> FadeInTime;
		TPtr<double> FadeOutTime;
	};
} // verse

UCLASS(MinimalAPI, Transient)
class ATextDisplayProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:
	UE_API ATextDisplayProxyActor();

	static UE_API FName TextComponentName;
	
#if WITH_EDITOR
	UE_API virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	UE_API virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;
#endif // WITH_EDITOR
	
#if WITH_EDITORONLY_DATA
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA

	UE_API void Initialize(TNotNull<const verse::text_display_component*> Creator, bool Enabled);
	UE_API void UpdateTick(float DeltaTime);
	UE_API virtual void Destroyed() override;

	UE_API void UpdateTransform(const FTransform& InTransform);

	UE_API void SetEnabled(bool Enabled);
	UE_API void SetLocalizableMessage(FLocalizableMessage&& InLocalizableMessage);
	UE_API void SetFont(TObjectPtr<UFont> InputFont);
	UE_API void SetColor(const FColor& Color);
	UE_API void SetVisibleDistance(const verse::float_range& VisibleDistance);
	UE_API void SetFadeInTime(float FadeInTime);
	UE_API void SetFadeOutTime(float FadeOutTime);

private:
	void SetTickEnabled(bool TickEnabled);
	bool GetCameraPosition(FVector& CameraPosition) const;
	bool IsInsideVisibleDistance() const;
	void UpdateTextRenderVisibility();

	FUpdateConnector UpdateTickConnector;

	UPROPERTY(Category = AudioActor, VisibleAnywhere, BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UTextRenderComponent> TextRenderComponent;

	FLocalizableMessage LocalizableMessage;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> TextMaterialInstanceDynamic;

	UPROPERTY(Transient)
	TObjectPtr<UFont> Font;

	FColor Color = FColor::White;

	float VisibleDistanceMinimumSquared = 0;
	float VisibleDistanceMaximumSquared = 0;
	float FadeInTime = 0.f;
	float FadeOutTime = 0.f;

	bool bEnabled = false;
	bool bTickEnabled = false;
	float Opacity = 0;
	float DesiredOpacity = 0.f;
};

#undef UE_API
