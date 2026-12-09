// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceVDExtension.h"

#include "Actors/ChaosVDDataContainerBaseActor.h"
#include "CadenceVDFrameInfoComponent.h"
#include "CadenceVDFrameInfoProcessor.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "GameFramework/Actor.h"
#include "IDetailCustomization.h"
#include "IDetailPropertyRow.h"
#include "IDetailsView.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "Trace/ChaosVDTraceProvider.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define LOCTEXT_NAMESPACE "CadenceVDExtension"

namespace UE::Cadence::VDEditor::Private
{
	/**
	 * The details of a CVD solver data container (the actor CVD shows a solver's frame data on), plus the shown frame's FCadenceVDFrameInfo
	 * when the container's track has one. Solver data components are not properties of their container, so without this the details panel
	 * of a selected container would not show them. The row is added for every container with the component and is visible only while a shown
	 * frame carries an info, so it follows playback without a re-select; a category whose only row is collapsed is hidden with it.
	 */
	class FSolverDataContainerCustomization final : public IDetailCustomization
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance()
		{
			return MakeShared<FSolverDataContainerCustomization>();
		}

		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
		{
			TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
			DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);

			TArray<UObject*> FrameInfoComponents;
			TArray<TWeakObjectPtr<const UCadenceVDFrameInfoComponent>> WeakFrameInfoComponents;
			for (const TWeakObjectPtr<UObject>& CustomizedObject : CustomizedObjects)
			{
				const AActor* Container = Cast<AActor>(CustomizedObject.Get());
				if (UCadenceVDFrameInfoComponent* Component = Container ? Container->FindComponentByClass<UCadenceVDFrameInfoComponent>() : nullptr)
				{
					FrameInfoComponents.Add(Component);
					WeakFrameInfoComponents.Add(Component);
				}
			}
			if (FrameInfoComponents.IsEmpty())
			{
				return;
			}

			IDetailCategoryBuilder& Category = DetailBuilder.EditCategory("Cadence", LOCTEXT("CadenceCategory", "Cadence"), ECategoryPriority::Important);
			if (IDetailPropertyRow* FrameInfoRow = Category.AddExternalObjectProperty(FrameInfoComponents, GET_MEMBER_NAME_CHECKED(UCadenceVDFrameInfoComponent, FrameInfo)))
			{
				FrameInfoRow->ShouldAutoExpand(true);
				FrameInfoRow->Visibility(TAttribute<EVisibility>::CreateLambda([WeakFrameInfoComponents]()
				{
					for (const TWeakObjectPtr<const UCadenceVDFrameInfoComponent>& WeakComponent : WeakFrameInfoComponents)
					{
						const UCadenceVDFrameInfoComponent* Component = WeakComponent.Get();
						if (Component != nullptr && Component->HasFrameInfo())
						{
							return EVisibility::Visible;
						}
					}
					return EVisibility::Collapsed;
				}));
			}
		}
	};
}

FCadenceVDExtension::FCadenceVDExtension()
{
	ExtensionName = FName("FCadenceVDExtension");
	DataComponentsClasses.Add(UCadenceVDFrameInfoComponent::StaticClass());
}

void FCadenceVDExtension::RegisterDataProcessorsInstancesForProvider(const TSharedRef<FChaosVDTraceProvider>& InTraceProvider)
{
	FChaosVDExtension::RegisterDataProcessorsInstancesForProvider(InTraceProvider);

	const TSharedPtr<FCadenceVDFrameInfoProcessor> FrameInfoProcessor = MakeShared<FCadenceVDFrameInfoProcessor>();
	FrameInfoProcessor->SetTraceProvider(InTraceProvider);
	InTraceProvider->RegisterDataProcessor(FrameInfoProcessor);
}

TConstArrayView<TSubclassOf<UActorComponent>> FCadenceVDExtension::GetSolverDataComponentsClasses()
{
	return DataComponentsClasses;
}

void FCadenceVDExtension::SetCustomPropertyLayouts(IDetailsView* DetailsView, TSharedRef<SChaosVDMainTab> InCVDToolKit)
{
	if (DetailsView != nullptr)
	{
		DetailsView->RegisterInstancedCustomPropertyLayout(AChaosVDDataContainerBaseActor::StaticClass(),
			FOnGetDetailCustomizationInstance::CreateStatic(&UE::Cadence::VDEditor::Private::FSolverDataContainerCustomization::MakeInstance));

		CustomizedDetailsViews.RemoveAll([](const TWeakPtr<IDetailsView>& View) { return !View.IsValid(); });
		CustomizedDetailsViews.AddUnique(StaticCastWeakPtr<IDetailsView>(DetailsView->AsWeak()));
	}
}

void FCadenceVDExtension::UnregisterCustomPropertyLayouts()
{
	for (const TWeakPtr<IDetailsView>& WeakDetailsView : CustomizedDetailsViews)
	{
		if (const TSharedPtr<IDetailsView> DetailsView = WeakDetailsView.Pin())
		{
			DetailsView->UnregisterInstancedCustomPropertyLayout(AChaosVDDataContainerBaseActor::StaticClass());
		}
	}
	CustomizedDetailsViews.Reset();
}

#undef LOCTEXT_NAMESPACE
