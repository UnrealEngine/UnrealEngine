// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeCustomizationHelpers.h"

#include "Camera/CameraComponent.h"
#include "CompositeActor.h"
#include "DetailLayoutBuilder.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CompositeCustomizationHelpers"

namespace CompositeCustomizationHelpers
{

void CustomizeCameraActorProperty(IDetailLayoutBuilder& DetailLayout, TSharedPtr<IPropertyHandle> CameraActorHandle)
{
	if (!CameraActorHandle.IsValid() || !CameraActorHandle->IsValidHandle())
	{
		return;
	}

	auto GetCurrentActor = [CameraActorHandle]() -> AActor*
	{
		UObject* Object = nullptr;
		if (CameraActorHandle->GetValue(Object) == FPropertyAccess::Success)
		{
			return Cast<AActor>(Object);
		}
		return nullptr;
	};

	auto CameraFilter = FOnShouldFilterActor::CreateLambda([](const AActor* InActor)
	{
		// In FSceneOutlinerFilter, returning true means the item passes the filter (is shown).
		return InActor && InActor->GetComponentByClass<UCameraComponent>();
	});

	TSharedPtr<SComboButton> PickerCombo;

	DetailLayout.EditDefaultProperty(CameraActorHandle)->CustomWidget()
		.NameContent()
		[
			CameraActorHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(250.f)
		[
			SAssignNew(PickerCombo, SComboButton)
			.ContentPadding(FMargin(4.0f, 2.0f))
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text_Lambda([GetCurrentActor, CameraActorHandle]()
				{
					if (AActor* Actor = GetCurrentActor())
					{
						return FText::FromString(Actor->GetActorLabel());
					}
					// Show a hint when a spawnable binding exists but the actor isn't spawned yet.
					TArray<UObject*> OuterObjects;
					CameraActorHandle->GetOuterObjects(OuterObjects);
					for (UObject* Outer : OuterObjects)
					{
						if (ACompositeActor* CompositeActor = Cast<ACompositeActor>(Outer))
						{
							if (CompositeActor->HasSpawnableBinding())
							{
								return LOCTEXT("SpawnableRef", "[Pending Spawnable]");
							}
						}
					}
					return LOCTEXT("None", "None");
				})
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		];

	PickerCombo->SetOnGetMenuContent(FOnGetContent::CreateLambda(
		[CameraActorHandle, GetCurrentActor, CameraFilter, WeakPickerCombo = PickerCombo.ToWeakPtr()]() -> TSharedRef<SWidget>
		{
			return PropertyCustomizationHelpers::MakeActorPickerWithMenu(
				GetCurrentActor(),
				/*AllowClear=*/ true,
				/*AllowPickingLevelInstanceContent=*/ false,
				CameraFilter,
				FOnActorSelected::CreateLambda([CameraActorHandle](AActor* InActor)
				{
					if (CameraActorHandle.IsValid() && CameraActorHandle->IsValidHandle())
					{
						CameraActorHandle->SetValue(FAssetData(InActor));

						FScopedTransaction Transaction(LOCTEXT("SetSpawnableBinding", "Set Spawnable Camera Binding"));

						TArray<UObject*> OuterObjects;
						CameraActorHandle->GetOuterObjects(OuterObjects);
						for (UObject* Outer : OuterObjects)
						{
							if (ACompositeActor* CompositeActor = Cast<ACompositeActor>(Outer))
							{
								CompositeActor->Modify();
								CompositeActor->DetectAndStoreSpawnableBinding(InActor);
							}
						}
					}
				}),
				FSimpleDelegate::CreateLambda([WeakPickerCombo]()
				{
					if (TSharedPtr<SComboButton> Combo = WeakPickerCombo.Pin())
					{
						Combo->SetIsOpen(false);
					}
				}),
				FSimpleDelegate(), // OnUseSelected
				/*bDisplayUseSelected=*/ false,
				/*bShowTransient=*/ true
			);
		}
	));
}

} // namespace CompositeCustomizationHelpers

#undef LOCTEXT_NAMESPACE
