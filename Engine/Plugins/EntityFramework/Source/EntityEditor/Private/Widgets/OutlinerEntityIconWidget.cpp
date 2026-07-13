// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/OutlinerEntityIconWidget.h"

#include "Columns/EntityIdentificationColumns.h"
#include "DetailsItemStatusWidgetBuilder.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "SceneGraphEditorUtil.h"
#include "Templates/Casts.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/OutlinerIconWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerEntityIconWidget)

#define LOCTEXT_NAMESPACE "OutlinerEntityIconWidget"

void UOutlinerEntityIconWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FOutlinerEntityIconWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Icon").GeneratePurposeID()),
		TColumn<FEntityTag>() && (TColumn<FTypedElementClassTypeInfoColumn>() || TColumn<FTypedElementScriptStructTypeInfoColumn>()));
}

FOutlinerEntityIconWidgetConstructor::FOutlinerEntityIconWidgetConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
}

namespace UE::EntityEditor::OutlinerIconTooltip
{
	// Cap how many overridden properties we list in the tooltip. Above this we just print "+N more".
	constexpr int32 MaxPropertiesInTooltip = 10;

	// Entity instance names carry a globally-unique id suffix (e.g. "door_efo8jhe355zy_1333050977"). Strip it
	// for display via the shared parser, matching OutlinerEntityTextWidget's name column.
	FString PlainEntityName(TNotNull<const verse::entity*> Entity)
	{
		const FName Name = Entity->GetFName();
		UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
		if (UE::EntityNameHelpers::ParseUniversallyUniqueObjectName(Name, &Result))
		{
			return Result.PlainName.Left(Result.SuffixIndex);
		}
		return Name.ToString();
	}

	// Short identifier for an override owner. Components show "<owning-entity>.<component-class>"; entities show
	// their display name (id suffix stripped); other objects their plain name.
	FString FormatOwnerName(const UObject* Owner)
	{
		if (!Owner)
		{
			return TEXT("?");
		}
		if (const verse::component* Component = Cast<verse::component>(Owner))
		{
			const verse::entity* OwningEntity = Component->GetEntity();
			const FString EntityName = OwningEntity ? PlainEntityName(OwningEntity) : FString(TEXT("?"));
			return FString::Printf(TEXT("%s.%s"), *EntityName, *Component->GetClass()->GetName());
		}
		if (const verse::entity* Entity = Cast<verse::entity>(Owner))
		{
			return PlainEntityName(Entity);
		}
		return Owner->GetName();
	}

	FText FormatDescriptor(const UE::SceneGraphEditorUtil::FOverrideDesc& Desc)
	{
		const FString Owner = FormatOwnerName(Desc.Object.Get());
		switch (Desc.Operation)
		{
		case EOverriddenPropertyOperation::Add:
			return FText::Format(LOCTEXT("OverrideTooltipAddedFmt", "+ added {0} on {1}"),
				FText::FromString(GetNameSafe(Desc.SubObject.Get())),
				FText::FromString(Owner));
		case EOverriddenPropertyOperation::Remove:
			return FText::Format(LOCTEXT("OverrideTooltipRemovedFmt", "- removed {0} on {1}"),
				FText::FromString(GetNameSafe(Desc.SubObject.Get())),
				FText::FromString(Owner));
		case EOverriddenPropertyOperation::Modified:
		case EOverriddenPropertyOperation::Replace:
		default:
			return FText::Format(LOCTEXT("OverrideTooltipPropertyFmt", "{0} on {1}"),
				FText::FromString(UE::SceneGraphEditorUtil::GetUserFacingPropertyDisplayName(Desc.Property)),
				FText::FromString(Owner));
		}
	}

	FText BuildEntityTooltip(const FText& HeaderText, verse::entity* Entity)
	{
		using namespace UE::SceneGraphEditorUtil;

		// Pull one more than we display so we can show an accurate "+N more" trailer when the cap is hit.
		TArray<FOverrideDesc> Descs;
		GetUserFacingOverrideDescriptors(Entity, Descs, MaxPropertiesInTooltip + 1);

		if (Descs.IsEmpty())
		{
			return HeaderText;
		}

		TStringBuilder<512> Builder;
		Builder.Append(HeaderText.ToString());
		Builder.Append(TEXT("\n\n"));
		Builder.Append(LOCTEXT("OverrideTooltipListHeader", "Overrides:").ToString());
		Builder.AppendChar('\n');

		const int32 Shown = FMath::Min(Descs.Num(), MaxPropertiesInTooltip);
		for (int32 Index = 0; Index < Shown; ++Index)
		{
			Builder.Append(TEXT("\u2022 ")); // bullet
			Builder.Append(FormatDescriptor(Descs[Index]).ToString());
			Builder.AppendChar('\n');
		}

		if (Descs.Num() > MaxPropertiesInTooltip)
		{
			// We requested MaxPropertiesInTooltip + 1; if we got that many, there may be more. Show
			// indeterminate trailer ("+more") rather than a misleading exact count.
			Builder.Append(LOCTEXT("OverrideTooltipMore", "  + more not shown").ToString());
		}

		return FText::FromString(Builder.ToString());
	}
}

struct FOutlinerEntityIconWidgetLogic : public FOutlinerIconWidgetLogic
{
	virtual EOverriddenState GetOverriddenState(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row) const override
	{
		const FEntityUserFacingOverrideColumn* Column = Storage.GetColumn<FEntityUserFacingOverrideColumn>(Row);
		return Column ? Column->UserFacingOverriddenState : EOverriddenState::NoOverrides;
	}

	virtual FText GetOverrideTooltip(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row) const override
	{
		const FText HeaderText = FOutlinerIconWidgetLogic::GetOverrideTooltip(Storage, Row);
		if (HeaderText.IsEmpty())
		{
			return HeaderText;
		}

		// Only the entity flavour of this widget has a live UObject we can walk descriptors on.
		const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(Row);
		if (!ObjectColumn)
		{
			return HeaderText;
		}
		verse::entity* Entity = Cast<verse::entity>(ObjectColumn->Object.Get());
		if (!Entity)
		{
			return HeaderText;
		}

		return UE::EntityEditor::OutlinerIconTooltip::BuildEntityTooltip(HeaderText, Entity);
	}
};

const FOutlinerIconWidgetLogic& FOutlinerEntityIconWidgetConstructor::GetLogic() const
{
	static FOutlinerEntityIconWidgetLogic Logic;
	return Logic;
}

#undef LOCTEXT_NAMESPACE
