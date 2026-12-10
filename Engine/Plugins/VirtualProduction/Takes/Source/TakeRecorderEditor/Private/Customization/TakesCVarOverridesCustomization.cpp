// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customization/TakesCVarOverridesCustomization.h"

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "DetailWidgetRow.h"
#include "HAL/IConsoleManager.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailCustomNodeBuilder.h"
#include "IDetailPropertyRow.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "TakesCVarOverrides.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STakesCVarNameInputBox.h"

#define LOCTEXT_NAMESPACE "FTakesCVarOverridesCustomization"

namespace UE::TakeRecorder::Private
{

/**
 * Gathers the console variable name of every entry of InMapHandle other than the one at InIgnoreIndex. Pass
 * INDEX_NONE for InIgnoreIndex to gather all entries.
 */
static TSet<FName> GatherOverriddenCVarNames(const TSharedPtr<IPropertyHandle>& InMapHandle, int32 InIgnoreIndex)
{
	TSet<FName> CVarNames;

	uint32 NumElements = 0;
	if (!InMapHandle.IsValid() || InMapHandle->GetNumChildren(NumElements) != FPropertyAccess::Success)
	{
		return CVarNames;
	}

	const int32 ElementCount = static_cast<int32>(NumElements);
	CVarNames.Reserve(ElementCount);

	for (int32 ElementIndex = 0; ElementIndex < ElementCount; ++ElementIndex)
	{
		if (ElementIndex == InIgnoreIndex)
		{
			continue;
		}

		const TSharedPtr<IPropertyHandle> ElementHandle = InMapHandle->GetChildHandle(ElementIndex);
		const TSharedPtr<IPropertyHandle> KeyHandle = ElementHandle.IsValid() ? ElementHandle->GetKeyHandle() : nullptr;

		FName CVarName;
		if (KeyHandle.IsValid() && KeyHandle->GetValue(CVarName) == FPropertyAccess::Success)
		{
			CVarNames.Emplace(CVarName);
		}
	}

	return CVarNames;
}

/** The entries GatherOverriddenCVarNames returns, as strings for the suggestion list, which works in text the user types. */
static TSet<FString> GatherOverriddenCVarNameStrings(const TSharedPtr<IPropertyHandle>& InMapHandle, int32 InIgnoreIndex)
{
	const TSet<FName> CVarNames = GatherOverriddenCVarNames(InMapHandle, InIgnoreIndex);

	TSet<FString> CVarNameStrings;
	CVarNameStrings.Reserve(CVarNames.Num());

	for (const FName CVarName : CVarNames)
	{
		CVarNameStrings.Emplace(CVarName.ToString());
	}

	return CVarNameStrings;
}

/**
 * Rejects InCVarName if it is not a registered console variable, or if InMapHandle already holds it in an entry
 * other than the one at InIgnoreIndex.
 */
static bool VerifyCVarNameForMap(const TSharedPtr<IPropertyHandle>& InMapHandle, int32 InIgnoreIndex, const FString& InCVarName, FText& OutError)
{
	if (InCVarName.IsEmpty())
	{
		OutError = LOCTEXT("EmptyCVarName", "Enter a console variable name.");
		return false;
	}

	if (IConsoleManager::Get().FindConsoleVariable(*InCVarName) == nullptr)
	{
		OutError = LOCTEXT("UnknownCVar", "No console variable with that name is registered.");
		return false;
	}

	if (!InMapHandle.IsValid())
	{
		OutError = LOCTEXT("InvalidCVarMapHandle", "Invalid CVar map property handle.");
		return false;
	}

	if (GatherOverriddenCVarNames(InMapHandle, InIgnoreIndex).Contains(FName(*InCVarName)))
	{
		OutError = LOCTEXT("DuplicateCVar", "That console variable is already in the list.");
		return false;
	}

	return true;
}

/**
 * Whether InCVarName resolves to a cheat console variable. A build that compiles cheat console variables out, such as
 * Shipping, leaves them disabled, so a recording skips any override of one, but they are enabled in the editor and so
 * are worth authoring an override for. This is why they are reported rather than rejected.
 */
static bool IsCheatCVar(const FString& InCVarName)
{
	// The warning polls this every frame it is laid out, which the console manager would otherwise report as an
	// excessive number of lookups.
	constexpr bool bTrackFrequentCalls = false;
	const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*InCVarName, bTrackFrequentCalls);

	return CVar != nullptr && CVar->TestFlags(ECVF_Cheat);
}

/** One row per entry of an FTakesCVarOverrides, regenerated when the map gains or loses entries. */
class FTakesCVarOverridesElementsBuilder : public IDetailCustomNodeBuilder
{
public:
	explicit FTakesCVarOverridesElementsBuilder(const TSharedRef<IPropertyHandle>& InCVarsHandle)
		: CVarsHandle(InCVarsHandle)
		, CVarsMapHandle(InCVarsHandle->AsMap())
	{
		if (CVarsMapHandle.IsValid())
		{
			OnNumElementsChangedHandle = CVarsMapHandle->SetOnNumElementsChanged(
				FSimpleDelegate::CreateRaw(this, &FTakesCVarOverridesElementsBuilder::RefreshChildren));
		}
	}

	virtual ~FTakesCVarOverridesElementsBuilder() override
	{
		if (CVarsMapHandle.IsValid())
		{
			CVarsMapHandle->UnregisterOnNumElementsChanged(OnNumElementsChangedHandle);
		}
	}

	//~ Begin IDetailCustomNodeBuilder interface
	virtual void SetOnRebuildChildren(FSimpleDelegate InOnRebuildChildren) override
	{
		OnRebuildChildren = InOnRebuildChildren;
	}

	virtual void GenerateHeaderRowContent(FDetailWidgetRow& InNodeRow) override
	{
		// Leaving the row empty makes the details view render only the child rows, so the entries sit directly
		// beneath the struct row rather than under a row of their own.
	}

	virtual void GenerateChildContent(IDetailChildrenBuilder& InChildrenBuilder) override
	{
		uint32 NumElements = 0;
		if (!CVarsMapHandle.IsValid() || CVarsHandle->GetNumChildren(NumElements) != FPropertyAccess::Success)
		{
			return;
		}

		const TSharedPtr<IPropertyHandle> MapHandle = CVarsHandle;

		const int32 ElementCount = static_cast<int32>(NumElements);
		for (int32 ElementIndex = 0; ElementIndex < ElementCount; ++ElementIndex)
		{
			const TSharedPtr<IPropertyHandle> ElementHandle = CVarsHandle->GetChildHandle(ElementIndex);
			if (!ElementHandle.IsValid())
			{
				continue;
			}

			// A map's child handle is the entry's value, so ElementHandle is the value string itself.
			const TSharedPtr<IPropertyHandle> KeyHandle = ElementHandle->GetKeyHandle();
			if (!KeyHandle.IsValid())
			{
				continue;
			}

			constexpr bool bShowChildren = false;
			InChildrenBuilder.AddProperty(ElementHandle.ToSharedRef())
				.CustomWidget(bShowChildren)
				.WholeRowContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 4.0f, 0.0f)
						[
							SNew(SImage)
								.Image(FAppStyle::GetBrush("Icons.Warning"))
								.ToolTipText(LOCTEXT("CheatCVarWarning", "This is a cheat console variable. A recording will not set it in a build that compiles cheat console variables out, such as Shipping."))
								.Visibility_Lambda([KeyHandle]()
									{
										FString CVarName;
										if (KeyHandle->GetValue(CVarName) == FPropertyAccess::Success && IsCheatCVar(CVarName))
										{
											return EVisibility::Visible;
										}

										// Hidden rather than collapsed keeps the slot's width reserved, so a warning
										// appearing or clearing does not move the rest of the row. This is how the
										// details view keeps its own expander arrow from shifting rows about.
										return EVisibility::Hidden;
									})
						]
					+ SHorizontalBox::Slot()
						.FillWidth(0.5f)
						.VAlign(VAlign_Center)
						[
							SNew(STakesCVarNameInputBox)
								.Text_Lambda([KeyHandle]()
									{
										FString CVarName;
										if (KeyHandle->GetValue(CVarName) == FPropertyAccess::Success)
										{
											return FText::FromString(CVarName);
										}

										return FText::GetEmpty();
									})
								.HintText(LOCTEXT("CVarNameHint", "Console variable"))
								.ProposedCVarsFilter_Lambda([MapHandle, ElementIndex]()
									{
										return GatherOverriddenCVarNameStrings(MapHandle, ElementIndex);
									})
								.OnVerifyCVarName_Lambda([MapHandle, ElementIndex](const FString& InCVarName, FText& OutError)
									{
										return VerifyCVarNameForMap(MapHandle, ElementIndex, InCVarName, OutError);
									})
								.OnCVarNameCommitted_Lambda([KeyHandle](const FString& InCVarName)
									{
										// A map key only rehashes on the change notifications, so setting the value
										// alone would leave the entry under its previous key.
										KeyHandle->NotifyPreChange();
										KeyHandle->SetValue(InCVarName);
										KeyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
									})
						]
					+ SHorizontalBox::Slot()
						.FillWidth(0.5f)
						.VAlign(VAlign_Center)
						.Padding(4.0f, 0.0f, 0.0f, 0.0f)
						[
							// The default property buttons come with the widget, so the entry keeps the delete button
							// the details view gives every map entry.
							ElementHandle->CreatePropertyValueWidget()
						]
				];
		}
	}

	virtual FName GetName() const override
	{
		if (const FProperty* CVarsProperty = CVarsHandle->GetProperty())
		{
			return CVarsProperty->GetFName();
		}

		return NAME_None;
	}

	virtual bool InitiallyCollapsed() const override
	{
		return false;
	}

	virtual TSharedPtr<IPropertyHandle> GetPropertyHandle() const override
	{
		return CVarsHandle;
	}
	//~ End IDetailCustomNodeBuilder interface

private:
	/** Regenerates the entry rows. */
	void RefreshChildren()
	{
		OnRebuildChildren.ExecuteIfBound();
	}

	/** Handle to the map whose entries are listed. */
	TSharedRef<IPropertyHandle> CVarsHandle;

	/** CVarsHandle as a map, invalid if the handle does not refer to a map. */
	TSharedPtr<IPropertyHandleMap> CVarsMapHandle;

	/** Supplied by the details view to request a rebuild of this node's children. */
	FSimpleDelegate OnRebuildChildren;

	/** Registration of RefreshChildren against the map's element count. */
	FDelegateHandle OnNumElementsChangedHandle;
};

} // namespace UE::TakeRecorder::Private

namespace UE::TakeRecorder
{

TSharedRef<IPropertyTypeCustomization> FTakesCVarOverridesCustomization::MakeInstance()
{
	return MakeShared<FTakesCVarOverridesCustomization>();
}

void FTakesCVarOverridesCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	CVarsHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FTakesCVarOverrides, CVars));
	if (!CVarsHandle.IsValid())
	{
		return;
	}

	InHeaderRow
		.NameContent()
		[
			InStructPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			// The map's own value widget, so the entry count and the add and empty buttons behave as they do
			// for any other container.
			CVarsHandle->CreatePropertyValueWidget()
		];
}

void FTakesCVarOverridesCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	if (CVarsHandle.IsValid())
	{
		InChildBuilder.AddCustomBuilder(MakeShared<UE::TakeRecorder::Private::FTakesCVarOverridesElementsBuilder>(CVarsHandle.ToSharedRef()));
	}
}

} // namespace UE::TakeRecorder

#undef LOCTEXT_NAMESPACE
