// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Workspace/SDebugObjectSelector.h"

#include "EditorModeManager.h"
#include "Widgets/Input/STextComboBox.h"

#define LOCTEXT_NAMESPACE "UE::UAF::Editor::SDebugObjectSelector"

namespace UE::UAF::Editor
{
	void SDebugObjectSelector::Construct(const FArguments& InArgs)
	{
		GetDebugObjectsDelegate = InArgs._GetDebugObjects;
		ClearDebugObjectItem = MakeShared<FDebugObjectIdentifier>();

		ChildSlot
		[
			SNew(SComboBox<TSharedPtr<FDebugObjectIdentifier>>)
			.OptionsSource(&DebugObjects)
			// The combo's own selection can go stale when the selection is set externally, so picking an item it
			// already considers selected (e.g. the clear item) must still be honored
			.ReselectionTriggersOnSelectionChanged(true)
			.OnComboBoxOpening(this, &SDebugObjectSelector::ComboBox_OnComboBoxOpening)
			.OnSelectionChanged(this, &SDebugObjectSelector::ComboBox_OnSelectionChanged)
			.OnGenerateWidget(this, &SDebugObjectSelector::ComboBox_OnGenerateWidget)
			.ContentPadding(FMargin(0.f, 4.f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]()
				{
					return Selected.IsValid()
						? FText::FromString(Selected->Label)
						: LOCTEXT("NoDebugObjectSelected", "No debug object selected");
				})
			]
		];
	}

	TSharedRef<SWidget> SDebugObjectSelector::ComboBox_OnGenerateWidget(TSharedPtr<FDebugObjectIdentifier> InItem)
	{
		if (InItem == ClearDebugObjectItem)
		{
			return SNew(STextBlock)
				.Text(LOCTEXT("ClearDebugTarget", "<clear debug target>"));
		}

		FString ItemString;
		FString ItemTooltip;

		if (InItem.IsValid())
		{
			ItemString = InItem->Label;
			ItemTooltip = InItem->FullPath;
		}

		return SNew(STextBlock)
			.Text(FText::FromString(*ItemString))
			.ToolTipText(FText::FromString(*ItemTooltip));
	}

	void SDebugObjectSelector::ComboBox_OnSelectionChanged(TSharedPtr<FDebugObjectIdentifier> NewSelection, ESelectInfo::Type SelectInfo)
	{
		Selected = NewSelection == ClearDebugObjectItem ? TSharedPtr<FDebugObjectIdentifier>() : NewSelection;
		OnDebugObjectChangedDelegate.Broadcast();
	}
	
	void SDebugObjectSelector::ComboBox_OnComboBoxOpening()
	{
		RegenerateDebugObjects();
	}
	
	void SDebugObjectSelector::RegenerateDebugObjects()
	{
		TArray<FDebugObjectIdentifier> NewDebugObjects;
		GetDebugObjectsDelegate.ExecuteIfBound(NewDebugObjects);
		
		DebugObjects.Empty();

		// SComboBox tracks its selection by shared pointer identity, so the entry standing for the current selection
		// has to be the retained one rather than a fresh copy of it - otherwise the combo loses its selection.
		auto IsSelected = [this](const FDebugObjectIdentifier& DebugObject)
		{
			if (!Selected.IsValid())
			{
				return false;
			}

			if (DebugObject.TraceId != 0 || Selected->TraceId != 0)
			{
				return DebugObject.TraceId == Selected->TraceId;
			}

			return DebugObject.Object.IsValid() && DebugObject.Object == Selected->Object;
		};
		
		const FDebugObjectIdentifier* SelectedId = nullptr;
		
		// try to find current selection in list:
		if (Selected)
		{
			// first match by object pointer
			for (const FDebugObjectIdentifier& DebugObject : NewDebugObjects)
			{
				if (Selected->Object.IsValid())
				{
					if (DebugObject.Object == Selected->Object)
					{
						SelectedId = &DebugObject;
						break;
					}
				}
			}
		
			if (SelectedId == nullptr)
			{
				// next match by trace id (objects are always null when debugging a loaded trace file)
				for (const FDebugObjectIdentifier& DebugObject : NewDebugObjects)
				{
					if (Selected->TraceId != 0)
					{
						if (DebugObject.TraceId == Selected->TraceId)
						{
							SelectedId = &DebugObject;
							break;
						}
					}
				}
			
				if (SelectedId == nullptr)
				{
					// then match by Label  (when you stop and restart pie, selection will be retained by name)
					for (const FDebugObjectIdentifier& DebugObject : NewDebugObjects)
					{
						if (!Selected->Label.IsEmpty())
						{
							if (DebugObject.Label == Selected->Label)
							{
								SelectedId = &DebugObject;
								break;
							}
						}
					}			
				}
			}
		}
		
		if (SelectedId)
		{
			// if we found a selection copy over it
			*Selected = *SelectedId;
		}

		DebugObjects.Add(ClearDebugObjectItem);
		for (const FDebugObjectIdentifier& DebugObject : NewDebugObjects)
		{
			DebugObjects.Add(&DebugObject == SelectedId ? Selected : MakeShared<FDebugObjectIdentifier>(DebugObject));
		}
	}
	
	FDebugObjectIdentifier SDebugObjectSelector::GetDebugObject() const
	{
		return Selected.IsValid() ? *Selected : FDebugObjectIdentifier();
	}

	void SDebugObjectSelector::SetDebugObject(const FDebugObjectIdentifier& InDebugObject)
	{
		const bool bIsEmpty = !InDebugObject.Object.IsValid() && InDebugObject.TraceId == 0 && InDebugObject.Label.IsEmpty();
		Selected = bIsEmpty ? TSharedPtr<FDebugObjectIdentifier>() : MakeShared<FDebugObjectIdentifier>(InDebugObject);

		// Re-resolve against the current candidates so the combo list holds the new selection's shared pointer
		RegenerateDebugObjects();
		OnDebugObjectChangedDelegate.Broadcast();
	}

	FDelegateHandle SDebugObjectSelector::RegisterOnDebugObjectChanged(FOnDebugObjectChanged::FDelegate InDelegate)
	{
		return OnDebugObjectChangedDelegate.Add(InDelegate);
	}
	
	bool SDebugObjectSelector::UnregisterOnDebugObjectChanged(const FDelegateHandle InHandle)
	{
		return OnDebugObjectChangedDelegate.Remove(InHandle);
	}
}

#undef LOCTEXT_NAMESPACE