// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "BlueprintEditorSCSEditorUICustomization.h"

#include "Containers/Map.h"
#include "SubobjectData.h"
#include "SubobjectDataHandle.h"

TSharedPtr<FFBlueprintEditorSCSEditorUICustomization> FFBlueprintEditorSCSEditorUICustomization::Instance;

TSharedPtr<FFBlueprintEditorSCSEditorUICustomization> FFBlueprintEditorSCSEditorUICustomization::GetInstance()
{
	if (!Instance)
	{
		Instance = MakeShareable(new FFBlueprintEditorSCSEditorUICustomization());
	}

	return Instance;
}

bool FFBlueprintEditorSCSEditorUICustomization::HideComponentsTree(TArrayView<UObject*> Context) const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if (Customization->HideComponentsTree(Context))
		{
			return true;
		}
	}

	return ISCSEditorUICustomization::HideComponentsTree(Context);
}

bool FFBlueprintEditorSCSEditorUICustomization::HideComponentsFilterBox(TArrayView<UObject*> Context) const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if (Customization->HideComponentsFilterBox(Context))
		{
			return true;
		}
	}

	return ISCSEditorUICustomization::HideComponentsFilterBox(Context);
}

bool FFBlueprintEditorSCSEditorUICustomization::HideAddComponentButton(TArrayView<UObject*> Context) const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if (Customization->HideAddComponentButton(Context))
		{
			return true;
		}
	}

	return ISCSEditorUICustomization::HideAddComponentButton(Context);
}

bool FFBlueprintEditorSCSEditorUICustomization::HideBlueprintButtons(TArrayView<UObject*> Context) const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if (Customization->HideBlueprintButtons(Context))
		{
			return true;
		}
	}

	return ISCSEditorUICustomization::HideBlueprintButtons(Context);
}

const FSlateBrush* FFBlueprintEditorSCSEditorUICustomization::GetIconBrush(const FSubobjectData& SubobjectData) const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if (const FSlateBrush* IconBrush = Customization->GetIconBrush(SubobjectData))
		{
			return IconBrush;
		}
	}

	return ISCSEditorUICustomization::GetIconBrush(SubobjectData);
}

TSharedPtr<SWidget> FFBlueprintEditorSCSEditorUICustomization::GetControlsWidget(TSharedRef<SSubobjectEditor>& SubobjectEditor, const FSubobjectData& SubobjectData) const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if (TSharedPtr<SWidget> ControlsWidget = Customization->GetControlsWidget(SubobjectEditor, SubobjectData))
		{
			return ControlsWidget;
		}
	}

	return ISCSEditorUICustomization::GetControlsWidget(SubobjectEditor, SubobjectData);
}

EChildActorComponentTreeViewVisualizationMode FFBlueprintEditorSCSEditorUICustomization::GetChildActorVisualizationMode() const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		EChildActorComponentTreeViewVisualizationMode VisualizationMode = Customization->GetChildActorVisualizationMode();
		if (VisualizationMode != EChildActorComponentTreeViewVisualizationMode::UseDefault)
		{
			return VisualizationMode;
		}
	}

	return ISCSEditorUICustomization::GetChildActorVisualizationMode();
}

TSubclassOf<UActorComponent> FFBlueprintEditorSCSEditorUICustomization::GetComponentTypeFilter(TArrayView<UObject*> Context) const
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if(TSubclassOf<UActorComponent> SubClass = Customization->GetComponentTypeFilter(Context))
		{
			return SubClass;
		}
	}

	return ISCSEditorUICustomization::GetComponentTypeFilter(Context);
}

void FFBlueprintEditorSCSEditorUICustomization::AddCustomization(TSharedPtr<ISCSEditorUICustomization> Customization)
{
	Customizations.AddUnique(Customization);
}

void FFBlueprintEditorSCSEditorUICustomization::RemoveCustomization(TSharedPtr<ISCSEditorUICustomization> Customization)
{
	Customizations.Remove(Customization);
}

bool FFBlueprintEditorSCSEditorUICustomization::SortSubobjectData(TArray<FSubobjectDataHandle>& SubobjectData)
{
	for (const TSharedPtr<ISCSEditorUICustomization>& Customization : Customizations)
	{
		if (Customization->SortSubobjectData(SubobjectData))
		{
			return true;
		}
	}

	return ISCSEditorUICustomization::SortSubobjectData(SubobjectData);
}

FFBlueprintEditorSCSEditorUICustomization::FFBlueprintEditorSCSEditorUICustomization()
{
	Customizations.Add(FFBlueprintEditorDefaultSortUICustomization::GetInstance());
}

TSharedPtr<FFBlueprintEditorDefaultSortUICustomization> FFBlueprintEditorDefaultSortUICustomization::Instance;

TSharedPtr<FFBlueprintEditorDefaultSortUICustomization> FFBlueprintEditorDefaultSortUICustomization::GetInstance()
{
	if (!Instance)
	{
		Instance = MakeShareable(new FFBlueprintEditorDefaultSortUICustomization());
	}

	return Instance;
}

bool FFBlueprintEditorDefaultSortUICustomization::SortSubobjectData(TArray<FSubobjectDataHandle>& SubobjectData)
{
	if (SubobjectData.Num() < 2)
	{
		return true;
	}

	// Compare depths so every parent precedes its children, regardless of display name.
	TMap<const FSubobjectData*, int32> Depths;
	Depths.Reserve(SubobjectData.Num());
	TArray<const FSubobjectData*, TInlineAllocator<16>> Ancestors;
	for (const FSubobjectDataHandle& Handle : SubobjectData)
	{
		int32 Depth = 0;
		for (const FSubobjectData* Data = Handle.GetData(); Data; Data = Data->GetParentData())
		{
			if (const int32* KnownDepth = Depths.Find(Data))
			{
				if (*KnownDepth == INDEX_NONE)
				{
					// Revisiting a node on the current path means a cycle. Keep the original order.
					return true;
				}
				Depth = *KnownDepth + 1;
				break;
			}
			Depths.Add(Data, INDEX_NONE);
			Ancestors.Add(Data);
		}
		while (!Ancestors.IsEmpty())
		{
			Depths.FindChecked(Ancestors.Pop(EAllowShrinking::No)) = Depth++;
		}
	}

	SubobjectData.Sort([&Depths](const FSubobjectDataHandle& A, const FSubobjectDataHandle& B) -> bool
	{
		const FSubobjectData* DataA = A.GetData();
		const FSubobjectData* DataB = B.GetData();
		const int32 DepthA = Depths.FindChecked(DataA);
		const int32 DepthB = Depths.FindChecked(DataB);
		if (DepthA != DepthB)
		{
			return DepthA < DepthB;
		}

		// Within a level, sort actors first, then scene components, then other subobjects.
		if (DataA->IsActor() != DataB->IsActor())
		{
			return DataA->IsActor();
		}
		if (DataA->IsSceneComponent() != DataB->IsSceneComponent())
		{
			return DataA->IsSceneComponent();
		}
		return DataA->GetDisplayName().CompareTo(DataB->GetDisplayName()) < 0;
	});

	return true;
}


