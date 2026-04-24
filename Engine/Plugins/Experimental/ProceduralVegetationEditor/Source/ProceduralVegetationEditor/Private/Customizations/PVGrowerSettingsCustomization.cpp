// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerSettingsCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"

#include "Nodes/PVGrowerSettings.h"

#include "Input/Reply.h"
#include "Misc/Attribute.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Views/STableViewBase.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "PVGrowerSettingsCustomization"

FString FPVGrowerSettingsCustomization::ActiveSection(TEXT("Basic"));

namespace
{
	/** Returns the top-level category name (the part before the first '|', trimmed). */
	FString GetTopLevelCategory(const FString& Category)
	{
		int32 PipeIndex;
		if (Category.FindChar(TEXT('|'), PipeIndex))
		{
			return Category.Left(PipeIndex).TrimEnd();
		}
		return Category;
	}

	/** Returns the last pipe-segment of a category string, trimmed (used as button label). */
	FString GetSectionLabel(const FString& SectionId)
	{
		int32 PipeIndex;
		if (SectionId.FindLastChar(TEXT('|'), PipeIndex))
		{
			return SectionId.RightChop(PipeIndex + 1).TrimStart();
		}
		return SectionId;
	}
}

// ---------------------------------------------------------------------------
// SPVScrollAnchor
//
// Zero-height sentinel widget embedded in the Settings category.  On its first
// OnPaint call the widget is already parented into the full Slate tree, so
// GetParentWidget() can walk up to SDetailTree and call ScrollToTop().
//
// A new instance is created every time CustomizeDetails runs (i.e. on every
// node selection), so bScrolled resets naturally for each selection without
// any explicit reset logic.
// ---------------------------------------------------------------------------

class SPVScrollAnchor : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPVScrollAnchor) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs) {}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	                      const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	                      int32 LayerId, const FWidgetStyle& InWidgetStyle,
	                      bool bParentEnabled) const override
	{
		if (!bScrolled)
		{
			bScrolled = true;
			ScrollToTop(GetParentWidget());
		}
		return LayerId;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	static void ScrollToTop(TSharedPtr<SWidget> Widget)
	{
		while (Widget.IsValid())
		{
			const FName WidgetType = Widget->GetType();
			if (WidgetType == TEXT("SDetailTree") ||
				WidgetType == TEXT("STreeView") ||
				WidgetType == TEXT("SListView"))
			{
				StaticCastSharedPtr<STableViewBase>(Widget)->ScrollToTop();
				break;
			}
			Widget = Widget->GetParentWidget();
		}
	}

private:
	mutable bool bScrolled = false;
};

// ---- FPVGrowerSettingsCustomization ----

TSharedRef<IDetailCustomization> FPVGrowerSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FPVGrowerSettingsCustomization());
}

void FPVGrowerSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// ---- Gather GrowerParams children and build the hide/section lists dynamically ----
	//
	// This single pass over the GrowerParams struct members drives everything:
	//   - Categories to suppress in the default auto-layout (HideCategory + HideProperty)
	//   - The ordered, deduplicated list of toggle sections for the button bar
	//
	// Adding a new UPROPERTY to FPVGrowerParams with a new Category value will
	// automatically create a new toggle button and show/hide that property correctly
	// without any changes here.

	TSharedRef<IPropertyHandle> GrowerParamsHandle =
		DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPVGrowerSettings, GrowerParams));
	DetailBuilder.HideProperty(GrowerParamsHandle);

	uint32 NumGrowerChildren = 0;
	GrowerParamsHandle->GetNumChildren(NumGrowerChildren);

	TArray<FString> DiscoveredSections; // ordered, deduplicated top-level category names

	for (uint32 i = 0; i < NumGrowerChildren; ++i)
	{
		TSharedPtr<IPropertyHandle> Child = GrowerParamsHandle->GetChildHandle(i);
		if (!Child.IsValid())
		{
			continue;
		}

		const FProperty* Prop = Child->GetProperty();
		if (!Prop)
		{
			continue;
		}

		const FString Category = Prop->GetMetaData(TEXT("Category"));
		if (Category.IsEmpty())
		{
			continue; // Skip non-editable / uncategorised properties (e.g. GuideSettings)
		}

		DetailBuilder.HideProperty(Child.ToSharedRef());
		DetailBuilder.HideCategory(FName(*Category));

		const FString TopLevel = GetTopLevelCategory(Category);
		DetailBuilder.HideCategory(FName(*TopLevel));

		// Basic properties are always visible — no toggle button for them.
		if (TopLevel != TEXT("Basic"))
		{
			DiscoveredSections.AddUnique(Category);
		}

		// Recurse one level for ShowOnlyInnerProperties sub-structs so their inlined
		// children are also suppressed in the auto-layout.
		uint32 NumSubChildren = 0;
		Child->GetNumChildren(NumSubChildren);
		for (uint32 j = 0; j < NumSubChildren; ++j)
		{
			TSharedPtr<IPropertyHandle> SubChild = Child->GetChildHandle(j);
			if (!SubChild.IsValid())
			{
				continue;
			}

			const FProperty* SubProp = SubChild->GetProperty();
			if (SubProp)
			{
				const FString SubCategory = SubProp->GetMetaData(TEXT("Category"));
				if (!SubCategory.IsEmpty())
				{
					DetailBuilder.HideCategory(FName(*SubCategory));
				}
			}

			// Children whose parent category uses a pipe-subcategory path (e.g.
			// "Senesence | Age Senescence") have ShowOnlyInnerProperties and the same
			// category as the parent, so their sub-children get promoted directly into
			// the auto-layout.  Hide them here; AddProperty below overrides HideProperty
			// for explicit additions.
			if (Category.Contains(TEXT("|")))
			{
				DetailBuilder.HideProperty(SubChild.ToSharedRef());
			}
		}
	}

	// Preset is a UPVGrowerSettings property (not part of GrowerParams) so hide it
	// separately and add "Preset" as the first section manually.
	TSharedRef<IPropertyHandle> PresetHandle =
		DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPVGrowerSettings, Preset));
	DetailBuilder.HideCategory(TEXT("Preset"));
	DetailBuilder.HideProperty(PresetHandle);

	// Ensure ActiveSection is still valid after a potential schema change.
	if (ActiveSection != TEXT("All") && ActiveSection != TEXT("Preset") && !DiscoveredSections.Contains(ActiveSection) && ActiveSection != TEXT("Basic"))
	{
		ActiveSection = DiscoveredSections.IsEmpty() ? TEXT("Preset") : DiscoveredSections[0];
	}

	// ---- Settings category: button bar + section content ----

	IDetailCategoryBuilder& SettingsCategory =
		DetailBuilder.EditCategory(TEXT("Settings"), FText::GetEmpty(), ECategoryPriority::Important);

	// Scroll anchor: zero-height widget added first so that on its initial paint
	// pass (fired after the panel is fully inserted into the Slate tree) it can
	// walk up to SDetailTree and call ScrollToTop().  This fixes the bug where
	// switching nodes leaves the details panel scrolled to the position of the
	// previously selected node — CustomizeDetails is called before the widget
	// tree is ready, so a direct ScrollToTop() call here would have no parent
	// chain to traverse.
	SettingsCategory.AddCustomRow(FText::GetEmpty())
	.WholeRowContent()
	[
		SNew(SPVScrollAnchor)
	];

	// Build toggle button bar from the discovered sections.
	// "Preset" is prepended as it is a fixed UPVGrowerSettings concern.
	TSharedRef<SWrapBox> ButtonBar = SNew(SWrapBox).UseAllottedSize(true);

	TWeakPtr<SWidget> WeakButtonBar = ButtonBar;
	TWeakPtr<IPropertyUtilities> WeakUtils = DetailBuilder.GetPropertyUtilities();

	auto AddSectionButton = [WeakButtonBar, WeakUtils, ButtonBar](const FString& SectionName, const FText& Label)
	{
		ButtonBar->AddSlot()
		.Padding(2.f, 2.f)
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "DetailsView.SectionButton")
			.OnCheckStateChanged_Lambda([SectionName, WeakButtonBar, WeakUtils](ECheckBoxState)
			{
				ActiveSection = SectionName;

				if (TSharedPtr<SWidget> Widget = WeakButtonBar.Pin())
				{
					SPVScrollAnchor::ScrollToTop(Widget);
				}
			})
			.IsChecked_Lambda([SectionName]()
			{
				return ActiveSection == SectionName
					? ECheckBoxState::Checked
					: ECheckBoxState::Unchecked;
			})
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), "SmallText")
				.Text(Label)
			]
		];
	};

	AddSectionButton(TEXT("All"),    LOCTEXT("All",    "All"));
	AddSectionButton(TEXT("Preset"), LOCTEXT("Preset", "Preset"));
	for (const FString& Section : DiscoveredSections)
	{
		AddSectionButton(Section, FText::FromString(GetSectionLabel(Section)));
	}

	SettingsCategory.AddCustomRow(FText::GetEmpty())
	.WholeRowContent()
	[
		ButtonBar
	];

	// ---- Preset section content ----

	{
		auto PresetVis = MakeAttributeLambda([]() -> EVisibility
		{
			return (ActiveSection == TEXT("Preset") || ActiveSection == TEXT("All"))
				? EVisibility::Visible : EVisibility::Collapsed;
		});

		SettingsCategory.AddProperty(PresetHandle)
			.ShouldAutoExpand(true)
			.Visibility(PresetVis);

		TArray<TWeakObjectPtr<UObject>> SelectedObjects;
		DetailBuilder.GetObjectsBeingCustomized(SelectedObjects);

		SettingsCategory.AddCustomRow(LOCTEXT("SaveToPreset", "Save to Preset"))
		.Visibility(PresetVis)
		.WholeRowContent()
		[
			SNew(SButton)
			.Text(LOCTEXT("SaveToPreset", "Save to Preset"))
			.OnClicked_Lambda([SelectedObjects]()
			{
				for (const TWeakObjectPtr<UObject>& WeakObj : SelectedObjects)
				{
					if (UObject* Obj = WeakObj.Get())
					{
						if (UFunction* Func = Obj->FindFunction(FName("SaveToPreset")))
						{
							Obj->ProcessEvent(Func, nullptr);
						}
					}
				}
				return FReply::Handled();
			})
		];

		SettingsCategory.AddCustomRow(LOCTEXT("ApplyToSelectedPreset", "Apply to Selected Preset"))
		.Visibility(PresetVis)
		.WholeRowContent()
		[
			SNew(SButton)
			.Text(LOCTEXT("ApplyToSelectedPreset", "Apply to Selected Preset"))
			.OnClicked_Lambda([SelectedObjects]()
			{
				for (const TWeakObjectPtr<UObject>& WeakObj : SelectedObjects)
				{
					if (UObject* Obj = WeakObj.Get())
					{
						if (UFunction* Func = Obj->FindFunction(FName("ApplyToSelectedPreset")))
						{
							Obj->ProcessEvent(Func, nullptr);
						}
					}
				}
				return FReply::Handled();
			})
		];
	}

	// ---- GrowerParams section content ----
	//
	// Every child is added with a Visibility binding so switching sections only
	// requires Slate to re-evaluate the attribute — no panel rebuild needed.

	for (uint32 i = 0; i < NumGrowerChildren; ++i)
	{
		TSharedPtr<IPropertyHandle> ChildHandle = GrowerParamsHandle->GetChildHandle(i);
		if (!ChildHandle.IsValid())
		{
			continue;
		}

		const FProperty* Prop = ChildHandle->GetProperty();
		if (!Prop)
		{
			continue;
		}

		const FString Category = Prop->GetMetaData(TEXT("Category"));
		if (Category.IsEmpty())
		{
			continue;
		}

		const FString TopLevel = GetTopLevelCategory(Category);

		// Basic properties are always shown regardless of the active section.
		if (TopLevel == TEXT("Basic"))
		{
			SettingsCategory.AddProperty(ChildHandle.ToSharedRef())
				.ShouldAutoExpand(true);
			continue;
		}

		auto VisAttr = MakeAttributeLambda([Category]() -> EVisibility
		{
			return (Category == ActiveSection || ActiveSection == TEXT("All"))
				? EVisibility::Visible : EVisibility::Collapsed;
		});

		if (Category.Contains(TEXT("|")))
		{
			// Pipe-subcategory child (e.g. AgeSenescence, LightSenescence):
			// sub-children were hidden above — re-add them individually so they
			// appear as flat rows in the active section.
			uint32 NumSubChildren = 0;
			ChildHandle->GetNumChildren(NumSubChildren);
			for (uint32 j = 0; j < NumSubChildren; ++j)
			{
				TSharedPtr<IPropertyHandle> SubChild = ChildHandle->GetChildHandle(j);
				if (SubChild.IsValid())
				{
					SettingsCategory.AddProperty(SubChild.ToSharedRef())
						.Visibility(VisAttr);
				}
			}
		}
		else
		{
			SettingsCategory.AddProperty(ChildHandle.ToSharedRef())
				.ShouldAutoExpand(true)
				.Visibility(VisAttr);
		}
	}

}

#undef LOCTEXT_NAMESPACE
