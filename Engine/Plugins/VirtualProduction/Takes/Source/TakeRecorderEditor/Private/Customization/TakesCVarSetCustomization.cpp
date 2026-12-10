// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customization/TakesCVarSetCustomization.h"

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DetailWidgetRow.h"
#include "HAL/IConsoleManager.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "Internationalization/Text.h"
#include "PropertyHandle.h"
#include "TakesCVarSet.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/STakesCVarNameInputBox.h"

#define LOCTEXT_NAMESPACE "FTakesCVarSetCustomization"

namespace UE::TakeRecorder::Private
{

/**
 * Gathers every entry of InSetHandle other than the one at InIgnoreIndex. Pass INDEX_NONE for InIgnoreIndex to
 * gather all entries.
 */
static TSet<FName> GatherCVarNames(const TSharedPtr<IPropertyHandleSet>& InSetHandle, int32 InIgnoreIndex)
{
	TSet<FName> CVarNames;

	uint32 NumElements = 0;
	if (!InSetHandle.IsValid() || InSetHandle->GetNumElements(NumElements) != FPropertyAccess::Success)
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

		FName CVarName;
		if (InSetHandle->GetElement(ElementIndex)->GetValue(CVarName) == FPropertyAccess::Success)
		{
			CVarNames.Emplace(CVarName);
		}
	}

	return CVarNames;
}

/** The entries GatherCVarNames returns, as strings for the suggestion list, which works in text the user types. */
static TSet<FString> GatherCVarNameStrings(const TSharedPtr<IPropertyHandleSet>& InSetHandle, int32 InIgnoreIndex)
{
	const TSet<FName> CVarNames = GatherCVarNames(InSetHandle, InIgnoreIndex);

	TSet<FString> CVarNameStrings;
	CVarNameStrings.Reserve(CVarNames.Num());

	for (const FName CVarName : CVarNames)
	{
		CVarNameStrings.Emplace(CVarName.ToString());
	}

	return CVarNameStrings;
}

/**
 * Rejects InCVarName if it is not a registered console variable, or if InSetHandle already holds it in an entry
 * other than the one at InIgnoreIndex.
 */
static bool VerifyCVarNameForSet(const TSharedPtr<IPropertyHandleSet>& InSetHandle, int32 InIgnoreIndex, const FString& InCVarName, FText& OutError)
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

	if (!InSetHandle.IsValid())
	{
		OutError = LOCTEXT("InvalidCVarSetHandle", "Invalid CVar set property handle.");
		return false;
	}

	if (GatherCVarNames(InSetHandle, InIgnoreIndex).Contains(FName(*InCVarName)))
	{
		OutError = LOCTEXT("DuplicateCVar", "That console variable is already in the list.");
		return false;
	}

	return true;
}

/** One row per entry of an FTakesCVarSet, regenerated when the set gains or loses entries. */
class FTakesCVarSetElementsBuilder : public IDetailCustomNodeBuilder
{
public:
	explicit FTakesCVarSetElementsBuilder(const TSharedRef<IPropertyHandle>& InCVarsHandle)
		: CVarsHandle(InCVarsHandle)
		, CVarsSetHandle(InCVarsHandle->AsSet())
	{
		if (CVarsSetHandle.IsValid())
		{
			OnNumElementsChangedHandle = CVarsSetHandle->SetOnNumElementsChanged(
				FSimpleDelegate::CreateRaw(this, &FTakesCVarSetElementsBuilder::RefreshChildren));
		}
	}

	virtual ~FTakesCVarSetElementsBuilder() override
	{
		if (CVarsSetHandle.IsValid())
		{
			CVarsSetHandle->UnregisterOnNumElementsChanged(OnNumElementsChangedHandle);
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
		if (!CVarsSetHandle.IsValid() || CVarsSetHandle->GetNumElements(NumElements) != FPropertyAccess::Success)
		{
			return;
		}

		const int32 ElementCount = static_cast<int32>(NumElements);
		for (int32 ElementIndex = 0; ElementIndex < ElementCount; ++ElementIndex)
		{
			const TSharedRef<IPropertyHandle> ElementHandle = CVarsSetHandle->GetElement(ElementIndex);
			const TSharedPtr<IPropertyHandleSet> SetHandle = CVarsSetHandle;

			InChildrenBuilder.AddProperty(ElementHandle)
				.CustomWidget()
				.NameContent()
				[
					ElementHandle->CreatePropertyNameWidget()
				]
				.ValueContent()
				.MinDesiredWidth(250.0f)
				[
					SNew(STakesCVarNameInputBox)
						.Text_Lambda([ElementHandle]()
							{
								FString CVarName;
								if (ElementHandle->GetValue(CVarName) == FPropertyAccess::Success)
								{
									return FText::FromString(CVarName);
								}

								return FText::GetEmpty();
							})
						.HintText(LOCTEXT("CVarNameHint", "Console variable"))
						.ProposedCVarsFilter_Lambda([SetHandle, ElementIndex]()
							{
								return Private::GatherCVarNameStrings(SetHandle, ElementIndex);
							})
						.OnVerifyCVarName_Lambda([SetHandle, ElementIndex](const FString& InCVarName, FText& OutError)
							{
								return Private::VerifyCVarNameForSet(SetHandle, ElementIndex, InCVarName, OutError);
							})
						.OnCVarNameCommitted_Lambda([ElementHandle](const FString& InCVarName)
							{
								ElementHandle->SetValue(InCVarName);
							})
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

	/** Handle to the set whose entries are listed. */
	TSharedRef<IPropertyHandle> CVarsHandle;

	/** CVarsHandle as a set, invalid if the handle does not refer to a set. */
	TSharedPtr<IPropertyHandleSet> CVarsSetHandle;

	/** Supplied by the details view to request a rebuild of this node's children. */
	FSimpleDelegate OnRebuildChildren;

	/** Registration of RefreshChildren against the set's element count. */
	FDelegateHandle OnNumElementsChangedHandle;
};

} // namespace UE::TakeRecorder::Private

namespace UE::TakeRecorder
{

TSharedRef<IPropertyTypeCustomization> FTakesCVarSetCustomization::MakeInstance()
{
	return MakeShared<FTakesCVarSetCustomization>();
}

void FTakesCVarSetCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	CVarsHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FTakesCVarSet, CVars));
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
			// The set's own value widget, so the entry count and the add and empty buttons behave as they do
			// for any other container.
			CVarsHandle->CreatePropertyValueWidget()
		];
}

void FTakesCVarSetCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	if (CVarsHandle.IsValid())
	{
		InChildBuilder.AddCustomBuilder(MakeShared<UE::TakeRecorder::Private::FTakesCVarSetElementsBuilder>(CVarsHandle.ToSharedRef()));
	}
}

} // namespace UE::TakeRecorder

#undef LOCTEXT_NAMESPACE
