// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccessSpecifier/VerseAccessSpecifierWidgets.h"

#include "AccessSpecifier/FieldAccessUtil.h"
#include "AccessSpecifier/SVerseFieldAccessCombo.h"
#include "AccessSpecifier/VerseAccessPreview.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/World.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "SubobjectData.h"
#include "SubobjectDataAdapterBase.h"
#include "UObject/Object.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseAccessSpecifierWidgets"

namespace UE::EntityEditor::AccessSpecifier
{
	static const FName AccessSpecifiersCategoryName(TEXT("AccessSpecifiers"));

	bool ShouldSuppress(TConstArrayView<TWeakObjectPtr<UObject>> Objects)
	{
		if (Objects.IsEmpty())
		{
			return true;
		}
		for (const TWeakObjectPtr<UObject>& WeakObject : Objects)
		{
			const UObject* Object = WeakObject.Get();
			if (!Object)
			{
				continue;
			}
			// Never on CDOs (the prefab root object).
			if (Object->HasAnyFlags(RF_ClassDefaultObject))
			{
				return true;
			}
			// Archetype objects are the prefab's authored child entities/components. The in-place
			// editor mode edits them while they live in the level editor world, so allow them there.
			if (Object->HasAnyFlags(RF_ArchetypeObject))
			{
				continue;
			}
			// Non-archetype object in the level editor: a real placed instance, out of scope.
			// Possibly superfluous (a plain instance won't resolve to a Field row) but kept as a guard.
			if (const UWorld* World = Object->GetWorld())
			{
				if (World->WorldType == EWorldType::Editor)
				{
					return true;
				}
			}
		}
		return false;
	}

	static void AddComboRow(
		IDetailCategoryBuilder& Category,
		Editor::DataStorage::ICoreProvider& Storage,
		const TArray<FFieldAccessTarget>& Targets,
		EFieldAccessVerb Verb,
		const FText& Label,
		const FText& ToolTip,
		bool bEditable)
	{
		const FText InheritedToolTip = LOCTEXT("InheritedFieldAccess_Tooltip", "This field is inherited. It can only be changed in the class/object that declares the field.");

		FText RowToolTip = ToolTip;
		if (!bEditable)
		{
			RowToolTip = ToolTip.IsEmpty()
				? InheritedToolTip
				: FText::Format(LOCTEXT("FieldAccessWithInherited_Tooltip", "{0}\n\n{1}"), ToolTip, InheritedToolTip);
		}

		Category.AddCustomRow(Label)
		.IsValueEnabled(bEditable)
		.NameContent()
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.ToolTipText(RowToolTip)
		]
		.ValueContent()
		[
			SNew(SVerseFieldAccessCombo)
			.Storage(&Storage)
			.Targets(Targets)
			.Verb(Verb)
		];
	}

	void TryAddAccessCategory(IDetailLayoutBuilder& Layout)
	{
		TArray<TWeakObjectPtr<UObject>> Objects;
		Layout.GetObjectsBeingCustomized(Objects);
		TryAddAccessCategory(Layout, Objects);
	}

	void TryAddAccessCategory(IDetailLayoutBuilder& Layout,
							TConstArrayView<TWeakObjectPtr<UObject>> Objects)
	{
		if (!VerseFields::IsEnabled())
		{
			return;
		}
		if (ShouldSuppress(Objects))
		{
			return;
		}

		TArray<FName> CategoryNames;
		Layout.GetCategoryNames(CategoryNames);
		if (CategoryNames.Contains(AccessSpecifiersCategoryName))
		{
			return;
		}

		Editor::DataStorage::ICoreProvider* Storage =
			UE::Editor::DataStorage::GetMutableDataStorageFeature<Editor::DataStorage::ICoreProvider>(
				Editor::DataStorage::StorageFeatureName);
		if (!Storage)
		{
			return;
		}

		// Unlike class access, field access never reaches the Verse compiler, so authoring it does nothing while enforcement is off
		if (!AreAccessSpecifiersEnforced(*Storage))
		{
			return;
		}

		const TArray<FFieldAccessTarget> Targets = ResolveFieldAccessTargets(*Storage, Objects);
		if (Targets.IsEmpty())
		{
			return;
		}

		IDetailCategoryBuilder& Category = Layout.EditCategory(
			AccessSpecifiersCategoryName,
			LOCTEXT("FieldAttributesCategory", "Field Attributes"),
			ECategoryPriority::Important);

		const bool bEditable = AllTargetsDeclaredHere(*Storage, Targets);

		AddComboRow(Category, *Storage, Targets, EFieldAccessVerb::Read,
			LOCTEXT("FieldAccessLabel", "Access"),
			LOCTEXT("AccessLabel_Tooltip", "Controls who can see and use this field. PUBLIC: Anyone can access it, including code and content outside this module. INTERNAL: Only code and content in the same module can access it. PRIVATE: Can only be accessed within the class that declares it."),
			bEditable);

		// Write access only applies to var-bound fields (Verse: the write specifier rides the
		// `var` keyword). Nothing sets FVerseIsVarTag yet, so this row is dormant until var-ness
		// is plumbed through Field-row creation; the rendering and write path are ready.
		if (AllTargetsAreVar(*Storage, Targets))
		{
			AddComboRow(Category, *Storage, Targets, EFieldAccessVerb::Write,
				LOCTEXT("WriteAccessLabel", "write access"), FText::GetEmpty(), bEditable);
		}
	}

	FText GetAccessPreviewMarkLabel(EVerseAccessPreviewMode Mode)
	{
		return Mode == EVerseAccessPreviewMode::Scoped
			? LOCTEXT("AccessPreviewOutOfScopeLabel", "(Out of Scope)")
			: LOCTEXT("AccessPreviewMarkLabel", "(Hidden)");
	}

	namespace Private
	{
		FTedsRowHandle GetSubobjectTedsRow(const FSubobjectData& SubobjectData)
		{
			const FSubobjectDataSubsystemContextData_TedsRow* TedsRow =
				SubobjectData.GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			return TedsRow != nullptr ? TedsRow->GetRow() : FTedsRowHandle{};
		}
	}

	bool IsAccessPreviewMarked(const FSubobjectData& SubobjectData)
	{
		using namespace UE::Editor::DataStorage;

		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		return Storage != nullptr && IsAccessPreviewMarked(*Storage, Private::GetSubobjectTedsRow(SubobjectData));
	}

	FText GetAccessPreviewMarkLabel(const FSubobjectData& SubobjectData)
	{
		using namespace UE::Editor::DataStorage;

		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		return Storage != nullptr ? GetAccessPreviewMarkLabel(*Storage, Private::GetSubobjectTedsRow(SubobjectData)) : FText::GetEmpty();
	}

	FText GetAccessPreviewMarkToolTip(const FSubobjectData& SubobjectData)
	{
		using namespace UE::Editor::DataStorage;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		return Storage != nullptr ? GetAccessPreviewMarkToolTip(*Storage, Private::GetSubobjectTedsRow(SubobjectData)) : FText::GetEmpty();
	}

	UE::Editor::DataStorage::FVerseAccessDecision FDetailsAccessPreview::GetPropertyDecision(const FProperty& Property) const
	{
		if (!ObjectsDecision.bAllowed || Storage == nullptr || !AccessPreview.IsPreviewActive())
		{
			return ObjectsDecision;
		}
		return CanReadPropertyFromScope(*Storage, AccessPreview.PreviewVerseRow, Property);
	}

	FDetailsAccessPreview GetDetailsAccessPreview(TConstArrayView<TWeakObjectPtr<UObject>> Objects)
	{
		using namespace UE::Editor::DataStorage;

		// Reads the preview once, then checks the previewed path can reach every object the details panel shows
		FDetailsAccessPreview Result;
		Result.Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Result.Storage == nullptr)
		{
			return Result;
		}

		const FTedsRowHandle ScopeRow = Scope::GetCurrentScope();
		const TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> AccessPreview = GetAccessPreview(*Result.Storage, ScopeRow);
		if (!AccessPreview.HasValue() || !AccessPreview.GetValue().IsPreviewActive())
		{
			return Result;
		}
		Result.AccessPreview = AccessPreview.GetValue();

		// Rows edit every object, so one the previewed path can't reach denies them all
		for (const TWeakObjectPtr<UObject>& Object : Objects)
		{
			if (Object.IsValid())
			{
				const FTedsRowHandle Row = Result.Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(Object.Get()));
				Result.ObjectsDecision = GetAccessPreviewDecision(*Result.Storage, ScopeRow, Row, Result.AccessPreview);
				if (!Result.ObjectsDecision.bAllowed)
				{
					break;
				}
			}
		}
		return Result;
	}

	void MarkPropertyRowForAccessPreview(
		IDetailPropertyRow& PropertyRow,
		const IPropertyHandle& PropertyHandle,
		const FDetailsAccessPreview& DetailsPreview,
		const UE::Editor::DataStorage::FVerseAccessDecision& Decision)
	{
		const FText MarkLabel = GetAccessPreviewMarkLabel(DetailsPreview.AccessPreview.Mode);
		PropertyRow.DisplayName(FText::Format(LOCTEXT("MarkedPropertyName", "{0} {1}"), PropertyHandle.GetPropertyDisplayName(), MarkLabel));
		PropertyRow.ToolTip(DescribeAccessDenial(*DetailsPreview.Storage, Decision));
	}
}

#undef LOCTEXT_NAMESPACE
