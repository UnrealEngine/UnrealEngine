// Copyright Epic Games, Inc. All Rights Reserved.

#include "TypedElementSCCWidget.h"

#include "ISourceControlModule.h"
#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TedsRevisionControlColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "RevisionControlStyle/RevisionControlStyle.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/Layout/SBox.h"
#include "Textures/SlateIcon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TypedElementSCCWidget)

#define LOCTEXT_NAMESPACE "TypedElementSCC_UI"

namespace UE::Editor::DataStorage
{
	FText FSCCWidgetSorter::GetShortName() const
	{
		return LOCTEXT("SCCWidgetSorter", "SCC Sorter");
	}

	FName FSCCWidgetSorter::GetIdentifier() const
	{
		return "TedsOutliner.SourceControl";
	}

	int32 FSCCWidgetSorter::CachedCompare(const ICoreProvider& Storage, RowHandle Left, FScratchEntry LeftScratch,
		RowHandle Right, FScratchEntry RightScratch) const
	{
		checkf(false, TEXT("A sorter without a scratch type is only ever compared through the version that takes no scratch."));
		return 0;
	}

	FPrefixInfo FSCCWidgetSorter::CachedCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, FScratchEntry Scratch,
		uint32 ByteIndex) const
	{
		checkf(false, TEXT("A sorter without a scratch type only ever calculates prefixes through the version that takes no scratch."));
		return FPrefixInfo{};
	}

	const UScriptStruct* FSCCWidgetSorter::GetScratchType() const
	{
		return nullptr;
	}

	void FSCCWidgetSorter::CacheRows(const ICoreProvider& Storage, TConstArrayView<RowHandle> Rows, FStructArrayView Scratch) const
	{
	}

	FColumnSorterInterface::ESortType FSCCWidgetSorter::GetSortType() const
	{
		return ESortType::FixedSize64;
	}

	int32 FSCCWidgetSorter::Compare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const
	{
		return 0;
	}

	FPrefixInfo FSCCWidgetSorter::CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const
	{
		int32 PathStatus = 0;
		const ESccSortCategories RowSortCategory = ExtractSortInformation(Storage, Row);

		if(RowSortCategory == ESccSortCategories::HasStatus)
		{
			if (const FTypedElementPackageReference* PathRow = Storage.GetColumn<FTypedElementPackageReference>(Row))
			{
				if (const FSccStateColumn* State = Storage.GetColumn<FSccStateColumn>(PathRow->Row))
				{
					PathStatus = static_cast<int32>(State->Modification);
				}
			}
		}
		return CreateSortPrefix(ByteIndex, static_cast<int32>(RowSortCategory), PathStatus);
	}

	const ESccSortCategories FSCCWidgetSorter::ExtractSortInformation(const ICoreProvider& Storage, RowHandle Row) const
	{
		if (const FTypedElementPackageReference* PathRow = Storage.GetColumn<FTypedElementPackageReference>(Row))
		{
			const FSccStateColumn* State = Storage.GetColumn<FSccStateColumn>(PathRow->Row);
			if (State && State->Modification != ESCCModification::None)
			{
				return ESccSortCategories::HasStatus;
			}
			if (State && State->bIsLocked)
			{
				return ESccSortCategories::LockedByUser;
			}
			if (State && State->bIsExternallyLocked)
			{
				return ESccSortCategories::ExternallyLocked;
			}
		}
		return ESccSortCategories::None;
	}
}

static void UpdateStatusWidget(
	const TSharedPtr<SWidget>& Widget,
	const FSccStateColumn* State)
{
	checkf(Widget && Widget->GetType() == SBox::StaticWidgetClass().GetWidgetType(),
		TEXT("Provided widget was incorrect or in an unexpected state."));
	TSharedPtr<SLayeredImage> LayeredImage = StaticCastSharedRef<SLayeredImage>(StaticCastSharedPtr<SBox>(Widget)->GetChildren()->GetChildAt(0));

	if (State)
	{
		LayeredImage->SetFromSlateIcon(FSlateIcon(
			State->IconStyleSetName,
			State->IconStyleName,
			NAME_None,
			State->IconOverlayName));
		LayeredImage->SetToolTipText(State->DisplayTooltip);
	}
	else
	{
		LayeredImage->SetFromSlateIcon(FSlateIcon());
		LayeredImage->SetToolTipText(FText::GetEmpty());
	}
}

void UTypedElementSCCWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FTypedElementSCCWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "Cell", NAME_None).GeneratePurposeID()),
		TColumn<FTypedElementPackageUnresolvedReference>() || TColumn<FTypedElementPackageReference>());

	DataStorageUi.RegisterWidgetFactory<FTypedElementSCCWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "Cell", NAME_None).GeneratePurposeID()),
		TColumn<FTypedElementPackageReference>());
	

	DataStorageUi.RegisterWidgetFactory<FTypedElementSCCHeaderConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "Header", NAME_None).GeneratePurposeID()),
		TColumn<FTypedElementPackageReference>());
}

void UTypedElementSCCWidgetFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	QueryHandle WidgetToObjectQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FTypedElementPackageReference>()
		.Compile());
	QueryHandle ObjectToSCCQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FTypedElementPackagePathColumn>()
			.ReadOnly<FSccStateColumn>(EOptional::Yes)
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync revision control status to widget"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncWidgets))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](
				IQueryContext& Context,
				FTypedElementSlateWidgetReferenceColumn& Widget,
				const FTypedElementRowReferenceColumn& Target)
			{
				RowHandle ObjectRowHandle = Target.Row;

				Context.RunSubquery(0, ObjectRowHandle, CreateSubqueryCallbackBinding(
					[&Context, &Widget](ISubqueryContext& ObjectContext, RowHandle, const FTypedElementPackageReference& PackageReference)
					{
						RowHandle SCCRowHandle = PackageReference.Row;

						const bool bShouldDisplay =
							ObjectContext.HasColumn<FTedsPrimaryPackageObjectTag>()
							|| ObjectContext.HasColumn<UE::Editor::DataStorage::FWorldTag>();

						Context.RunSubquery(1, SCCRowHandle, CreateSubqueryCallbackBinding(
							[&Widget, bShouldDisplay](ISubqueryContext& Context){

								if (Context.HasColumn<FSccStateDirtyTag>())
								{
									UpdateStatusWidget(
										Widget.Widget.Pin(),
										bShouldDisplay ? Context.GetColumn<FSccStateColumn>() : nullptr
									);
								}
							})
						);
					})
				);
			})
		.Where()
			.Any<FSccWidgetTag>()
		.DependsOn()
			.SubQuery({ WidgetToObjectQuery, ObjectToSCCQuery })
		.Compile());
}

FTypedElementSCCWidgetConstructor::FTypedElementSCCWidgetConstructor()
	: Super(StaticStruct())
{
}

FTypedElementSCCWidgetConstructor::FTypedElementSCCWidgetConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
}

TSharedPtr<SWidget> FTypedElementSCCWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return SNew(SBox)
		.WidthOverride(16.0f)
		.MinAspectRatio(1.0f)
		.MaxAspectRatio(1.0f)
		[
			SNew(SLayeredImage)
				.DesiredSizeOverride(FVector2D{ 16.0f, 16.0f })
				.Image(FSlateIcon{ FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.NotInDepot", NAME_None, NAME_None }.GetIcon())
		];
}

bool FTypedElementSCCWidgetConstructor::FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle Target, const TSharedPtr<SWidget>& Widget)
{
	using namespace UE::Editor::DataStorage;

	const FTypedElementRowReferenceColumn* RowReference = DataStorage->GetColumn<FTypedElementRowReferenceColumn>(Target);
	if (!RowReference)
	{
		return true;
	}

	const RowHandle ObjectRowHandle = RowReference->Row;

	if (const FTypedElementPackageReference* PackageReference = DataStorage->GetColumn<FTypedElementPackageReference>(ObjectRowHandle))
	{
		// The "Sync revision control status to widget" processor mirrors this check via its object-row subquery context.
		const bool bShouldDisplay = DataStorage->HasColumns<FTedsPrimaryPackageObjectTag>(ObjectRowHandle)
			|| DataStorage->HasColumns<FWorldTag>(ObjectRowHandle);
		UpdateStatusWidget(
			Widget,
			bShouldDisplay ? DataStorage->GetColumn<FSccStateColumn>(PackageReference->Row) : nullptr
			);
	}

	return true;
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FTypedElementSCCWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSorterInterface>>(
		{
			MakeShared<FSCCWidgetSorter>()
		});
}

FText FTypedElementSCCWidgetConstructor::CreateWidgetDisplayNameText(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle Row) const
{
	return LOCTEXT("SCCWidgetDisplayName", "Revision Control");
}

TConstArrayView<const UScriptStruct*> FTypedElementSCCWidgetConstructor::GetAdditionalColumnsList() const
{
	using namespace UE::Editor::DataStorage;
	static TTypedElementColumnTypeList<FSccWidgetTag> Columns;
	return Columns;
}

FTypedElementSCCHeaderConstructor::FTypedElementSCCHeaderConstructor()
	: Super(StaticStruct())
{
}

FTypedElementSCCHeaderConstructor::FTypedElementSCCHeaderConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
}

TSharedPtr<SWidget> FTypedElementSCCHeaderConstructor::CreateWidget(
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	TSharedRef<SLayeredImage> HeaderRowIcon = SNew(SLayeredImage)
		.ColorAndOpacity(FSlateColor::UseForeground())
		.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.Icon"));
	
	HeaderRowIcon->AddLayer(TAttribute<const FSlateBrush*>::CreateLambda([]() -> const FSlateBrush*
	{
		if (ISourceControlModule::Get().IsEnabled())
		{
			return FRevisionControlStyleManager::Get().GetBrush("RevisionControl.Icon.ConnectedBadge");
		}
		return nullptr;
	}));

	return SNew(SBox)
		.MinAspectRatio(1.0f)
		.MaxAspectRatio(1.0f)
		.ToolTipText(LOCTEXT("RevisionControlHeaderTooltip", "Revision Control"))
		[
			HeaderRowIcon
		];
}

bool FTypedElementSCCHeaderConstructor::FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle Row, const TSharedPtr<SWidget>& Widget)
{
	DataStorage->AddColumn(Row, FHeaderWidgetSizeColumn
		{
			.ColumnSizeMode = EColumnSizeMode::Fixed,
			.Width = 24.0f
		});
	return true;
}

#undef LOCTEXT_NAMESPACE
