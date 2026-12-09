// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SAudioPropertiesSheetInheritanceTreeWidget.h"

#include "AssetDefinition.h"
#include "AssetDefinitionRegistry.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AudioPropertiesEditorLogCategory.h"
#include "AudioPropertiesEditorModule.h"
#include "AudioPropertiesSheet.h"
#include "ContentBrowserModule.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "InputCoreTypes.h"
#include "ScopedTransaction.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Framework/Docking/LayoutService.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"
#include "AudioPropertiesUtils.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "Sound/SoundBase.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SAudioPropertiesSheetInheritanceTreeWidget"

namespace AudioPropertiesSheetInheritanceTreeWidget
{
	using namespace AudioPropertiesSheetInheritanceTree;

	static const FName NameColumnName = "Name";
	static const FName TypeColumnName = "Type";
	static const FName RelationColumnName = "Relation";
	static const FName PathColumnName = "Path";
	static const FName ActionsColumnName = "Actions";

	static const FName PropertyNameColumnName = "PropertyName";
	static const FName PropertyValueColumnName = "PropertyValue";
	static const FName PropertySourceColumnName = "PropertySource";

	namespace InheritanceTreeLayout
	{
		static const FName TreeTabId = "AudioPropertiesSheetInheritanceTree_Tree";
		static const FName PropertiesTabId = "AudioPropertiesSheetInheritanceTree_Properties";
		static const FName DetailsTabId = "AudioPropertiesSheetInheritanceTree_Details";

		//Change the version when the default layout changes, so users get the new default
		static const FName LayoutName = "AudioPropertiesSheetInheritanceTree_Layout_v3";

		void SaveLayout(const TSharedRef<FTabManager::FLayout>& InLayout)
		{
			FLayoutSaveRestore::SaveToConfig(GEditorLayoutIni, InLayout);
		}
	}

	const float ColumnItemBoxPadding = 1.f;
	const FVector2D HeaderItemPadding = FVector2D(5.f, 3.f);
	const FVector2D ComboBoxPadding = FVector2D(5.f, 0.f);

	//Builds asset data from the loaded object without gathering asset registry tags, which can be slow for sound waves
	FAssetData MakeLightweightAssetData(const UObject& InAsset)
	{
		const UPackage* Package = InAsset.GetPackage();
		const FName PackagePath = FName(*FPackageName::GetLongPackagePath(Package->GetName()));

		return FAssetData(Package->GetFName(), PackagePath, InAsset.GetFName(), InAsset.GetClass()->GetClassPathName());
	}

	FTreeNodePtr MakeNode(const FAssetData& InAssetData, ENodeRelation InRelation)
	{
		FTreeNodePtr Node = MakeShared<FTreeNode>();
		Node->AssetData = InAssetData;
		Node->Relation = InRelation;
		return Node;
	}

	//Gets the assets of InClass (or of a child class) whose packages reference the sheet package on disk
	void GetRegistryReferencers(const UAudioPropertiesSheetAsset& InSheet, const UClass* InClass, TArray<FAssetData>& OutAssets)
	{
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

		FARFilter Filter;
		AssetRegistry.GetReferencers(InSheet.GetPackage()->GetFName(), Filter.PackageNames);

		//A filter with only a class path returns every asset of that class
		if (Filter.PackageNames.IsEmpty())
		{
			return;
		}

		Filter.ClassPaths.Add(InClass->GetClassPathName());
		Filter.bRecursiveClasses = true;
		AssetRegistry.GetAssets(Filter, OutAssets);
	}

	FText GetRelationText(ENodeRelation InRelation)
	{
		switch (InRelation)
		{
		case ENodeRelation::Ancestor:
			return LOCTEXT("RelationAncestor", "Ancestor");
		case ENodeRelation::Selected:
			return LOCTEXT("RelationSelected", "Selected");
		case ENodeRelation::Descendant:
			return LOCTEXT("RelationDescendant", "Descendant");
		case ENodeRelation::Referencer:
			return LOCTEXT("RelationReferencer", "Referencing Sound");
		default:
			return FText::GetEmpty();
		}
	}

	TSharedRef<SWidget> BuildAssetPickerWidget(const FAssetData& InInitialObject, FOnAssetSelected InOnAssetSelected)
	{
		const TArray<const UClass*> AllowedClasses = { UAudioPropertiesSheetAsset::StaticClass() };

		return PropertyCustomizationHelpers::MakeAssetPickerWithMenu(
			InInitialObject,
			false,
			AllowedClasses,
			PropertyCustomizationHelpers::GetNewAssetFactoriesForClasses(AllowedClasses),
			FOnShouldFilterAsset(),
			InOnAssetSelected,
			FSimpleDelegate());
	}

	//Same color the Content Browser uses for the asset type
	FSlateColor GetAssetColor(const FAssetData& InAssetData)
	{
		if (const UAssetDefinitionRegistry* DefRegistry = UAssetDefinitionRegistry::Get())
		{
			if (const UAssetDefinition* AssetDefinition = DefRegistry->GetAssetDefinitionForAsset(InAssetData))
			{
				return FSlateColor(AssetDefinition->GetAssetColor());
			}
		}

		return FSlateColor::UseForeground();
	}

	void OpenAssetInEditor(const FAssetData& InAssetData)
	{
		if (InAssetData.IsValid())
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(InAssetData.ToSoftObjectPath());
		}
	}

	void BrowseToAssetInContentBrowser(const FAssetData& InAssetData)
	{
		if (InAssetData.IsValid())
		{
			GEditor->SyncBrowserToObject(InAssetData);
		}
	}

	FString ExportPropertyValue(const FProperty& InProperty, const void* InValuePtr)
	{
		FString PropertyValue;

		if (InValuePtr)
		{
			InProperty.ExportTextItem_Direct(PropertyValue, InValuePtr, nullptr, nullptr, PPF_None);
		}

		return PropertyValue;
	}

	//Gets the path held by object, class, soft reference, and soft path properties
	bool GetReferencedPath(const FProperty& InProperty, const void* InValuePtr, FSoftObjectPath& OutPath)
	{
		if (!InValuePtr)
		{
			return false;
		}

		//Soft properties derive from FObjectPropertyBase, so test them first to read the path without resolving it
		if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(&InProperty))
		{
			OutPath = SoftObjectProperty->GetPropertyValue(InValuePtr).ToSoftObjectPath();
			return true;
		}

		if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&InProperty))
		{
			OutPath = FSoftObjectPath(ObjectProperty->GetObjectPropertyValue(InValuePtr));
			return true;
		}

		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty))
		{
			if (StructProperty->Struct == TBaseStructure<FSoftObjectPath>::Get() || StructProperty->Struct == TBaseStructure<FSoftClassPath>::Get())
			{
				OutPath = *static_cast<const FSoftObjectPath*>(InValuePtr);
				return true;
			}
		}

		return false;
	}

	//The last segment of an object path: "/Game/Audio/SW_Step.SW_Step" gives "SW_Step"
	FString GetShortObjectName(const FSoftObjectPath& InPath)
	{
		const FString PathString = InPath.ToString();
		const int32 SeparatorIndex = PathString.FindLastCharByPredicate([](TCHAR Character) { return Character == TEXT('.') || Character == TEXT(':') || Character == TEXT('/'); });

		return SeparatorIndex == INDEX_NONE ? PathString : PathString.RightChop(SeparatorIndex + 1);
	}

	//The package asset named by the path, or its Blueprint for a generated class, else the first asset in the package
	FAssetData FindAssetForPath(const FSoftObjectPath& InPath)
	{
		const FString PackageName = InPath.GetLongPackageName();

		if (PackageName.IsEmpty() || PackageName.StartsWith(TEXT("/Script/")))
		{
			return FAssetData();
		}

		TArray<FAssetData> PackageAssets;
		IAssetRegistry::GetChecked().GetAssetsByPackageName(FName(*PackageName), PackageAssets);

		if (PackageAssets.IsEmpty())
		{
			return FAssetData();
		}

		const FString AssetName = InPath.GetAssetName();
		const FString BlueprintName = AssetName.EndsWith(TEXT("_C")) ? AssetName.LeftChop(2) : AssetName;

		for (const FString& CandidateName : { AssetName, BlueprintName })
		{
			if (const FAssetData* MatchingAsset = PackageAssets.FindByPredicate([&CandidateName](const FAssetData& PackageAsset) { return PackageAsset.AssetName.ToString() == CandidateName; }))
			{
				return *MatchingAsset;
			}
		}

		return PackageAssets[0];
	}

	bool IsReferenceProperty(const FProperty& InProperty)
	{
		if (InProperty.IsA<FObjectPropertyBase>())
		{
			return true;
		}

		const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty);
		return StructProperty && (StructProperty->Struct == TBaseStructure<FSoftObjectPath>::Get() || StructProperty->Struct == TBaseStructure<FSoftClassPath>::Get());
	}

	void AddReference(FPropertyListEntry& OutEntry, const FProperty& InElementProperty, const void* InElementPtr)
	{
		FSoftObjectPath ReferencedPath;

		if (!GetReferencedPath(InElementProperty, InElementPtr, ReferencedPath))
		{
			return;
		}

		FPropertyReference& Reference = OutEntry.References.AddDefaulted_GetRef();

		if (ReferencedPath.IsNull())
		{
			Reference.ShortName = TEXT("None");
			Reference.FullPath = Reference.ShortName;
		}
		else
		{
			Reference.ShortName = GetShortObjectName(ReferencedPath);
			Reference.FullPath = ReferencedPath.ToString();
			Reference.Asset = FindAssetForPath(ReferencedPath);
		}
	}

	//Fills the value, the referenced objects, and the type icons of an entry
	void FillPropertyEntry(FPropertyListEntry& OutEntry, const FProperty& InProperty, const void* InValuePtr)
	{
		const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&InProperty);
		const FSetProperty* SetProperty = CastField<FSetProperty>(&InProperty);

		if (IsReferenceProperty(InProperty))
		{
			OutEntry.bIsReferenceValue = true;
			AddReference(OutEntry, InProperty, InValuePtr);
		}
		else if (ArrayProperty && InValuePtr && IsReferenceProperty(*ArrayProperty->Inner))
		{
			OutEntry.bIsReferenceValue = true;
			FScriptArrayHelper ArrayHelper(ArrayProperty, InValuePtr);

			for (int32 ElementIndex = 0; ElementIndex < ArrayHelper.Num(); ++ElementIndex)
			{
				AddReference(OutEntry, *ArrayProperty->Inner, ArrayHelper.GetRawPtr(ElementIndex));
			}
		}
		else if (SetProperty && InValuePtr && IsReferenceProperty(*SetProperty->ElementProp))
		{
			OutEntry.bIsReferenceValue = true;
			FScriptSetHelper SetHelper(SetProperty, InValuePtr);

			//Set storage is sparse, so skip the indices that hold no element
			for (int32 SparseIndex = 0; SparseIndex < SetHelper.GetMaxIndex(); ++SparseIndex)
			{
				if (SetHelper.IsValidIndex(SparseIndex))
				{
					AddReference(OutEntry, *SetProperty->ElementProp, SetHelper.GetElementPtr(SparseIndex));
				}
			}
		}
		else
		{
			OutEntry.Value = ExportPropertyValue(InProperty, InValuePtr);
		}

		const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();
		FEdGraphPinType PinType;
		K2Schema->ConvertPropertyToPinType(&InProperty, PinType);

		OutEntry.TypeIcon = FBlueprintEditorUtils::GetIconFromPin(PinType);
		OutEntry.TypeColor = K2Schema->GetPinTypeColor(PinType);

		if (PinType.IsMap())
		{
			OutEntry.SecondaryTypeIcon = FBlueprintEditorUtils::GetSecondaryIconFromPin(PinType);
			OutEntry.SecondaryTypeColor = K2Schema->GetSecondaryPinTypeColor(PinType);
		}
	}

	class SPropertyListRow : public SMultiColumnTableRow<FPropertyListEntryPtr>
	{
	public:
		SLATE_BEGIN_ARGS(SPropertyListRow) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, const FPropertyListEntryPtr InEntryItem)
		{
			Item = InEntryItem;

			//Editor default style with alternating row backgrounds
			SMultiColumnTableRow<FPropertyListEntryPtr>::Construct(
				FSuperRowType::FArguments().Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.AlternatingRow")),
				InOwnerTableView);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			if (!Item)
			{
				return SNullWidget::NullWidget;
			}

			//Local overrides show the value the sound applies, so they use the normal color
			const FSlateColor TextColor = FSlateColor::UseForeground();

			if (ColumnName == PropertyNameColumnName)
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, ColumnItemBoxPadding, 1.f, ColumnItemBoxPadding)
					[
						SNew(SImage)
						.Image(Item->TypeIcon)
						.ColorAndOpacity(Item->TypeColor)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(1.f, ColumnItemBoxPadding)
					[
						SNew(SImage)
						.Image(Item->SecondaryTypeIcon)
						.ColorAndOpacity(Item->SecondaryTypeColor)
						.Visibility(Item->SecondaryTypeIcon ? EVisibility::Visible : EVisibility::Collapsed)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, ColumnItemBoxPadding)
					[
						SNew(STextBlock)
						.Text(Item->Name)
						.ToolTipText(Item->Name)
						.ColorAndOpacity(TextColor)
					];
			}
			else if (ColumnName == PropertyValueColumnName)
			{
				if (!Item->bIsReferenceValue)
				{
					const FText ValueText = FText::FromString(Item->Value);

					return SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, ColumnItemBoxPadding)
						[
							SNew(STextBlock)
							.Text(ValueText)
							.ToolTipText(ValueText)
							.ColorAndOpacity(TextColor)
						];
				}

				//One line per referenced object, each with its own browse button
				TSharedRef<SVerticalBox> ReferenceLines = SNew(SVerticalBox);

				if (Item->References.IsEmpty())
				{
					ReferenceLines->AddSlot()
					.AutoHeight()
					.Padding(4.f, ColumnItemBoxPadding)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("EmptyReferenceContainer", "Empty"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					];
				}

				for (const FPropertyReference& Reference : Item->References)
				{
					const FAssetData ReferencedAsset = Reference.Asset;

					ReferenceLines->AddSlot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, ColumnItemBoxPadding)
						[
							SNew(STextBlock)
							.Text(FText::FromString(Reference.ShortName))
							.ToolTipText(FText::FromString(Reference.FullPath))
							.ColorAndOpacity(TextColor)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(2.f, 0.f)
						[
							ReferencedAsset.IsValid()
								? PropertyCustomizationHelpers::MakeBrowseButton(
									FSimpleDelegate::CreateLambda([ReferencedAsset]() { BrowseToAssetInContentBrowser(ReferencedAsset); }),
									LOCTEXT("ValueBrowseButtonTooltip", "Browse to the referenced asset in the Content Browser"))
								: SNullWidget::NullWidget
						]
					];
				}

				return ReferenceLines;
			}
			else if (ColumnName == PropertySourceColumnName)
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, ColumnItemBoxPadding)
					[
						SNew(STextBlock)
						.Text(Item->Source)
						.ToolTipText(Item->SourceToolTip)
						.ColorAndOpacity(TextColor)
					];
			}

			return SNullWidget::NullWidget;
		}

	private:
		FPropertyListEntryPtr Item;
	};

	void OpenBuilderForAsset(const FAssetData& InAssetData)
	{
		FModuleManager::LoadModuleChecked<FAudioPropertiesEditorModule>("AudioPropertiesEditor").OpenPropertySheetBuilder(InAssetData);
	}

	TArray<FAssetData> GetDraggedSounds(const FDragDropEvent& InDragDropEvent)
	{
		TArray<FAssetData> DraggedSounds;

		if (const TSharedPtr<FAssetDragDropOp> AssetDragDropOp = InDragDropEvent.GetOperationAs<FAssetDragDropOp>())
		{
			DraggedSounds = AssetDragDropOp->GetAssets().FilterByPredicate([](const FAssetData& AssetData) { return AssetData.IsInstanceOf<USoundBase>(); });
		}

		return DraggedSounds;
	}

	DECLARE_DELEGATE_TwoParams(FOnAssignSheetToSounds, const FAssetData& /*Sheet*/, const TArray<FAssetData>& /*Sounds*/);
	DECLARE_DELEGATE_OneParam(FOnRecenterOnSheet, const FAssetData& /*Sheet*/);

	class SInheritanceTreeRow : public SMultiColumnTableRow<FTreeNodePtr>
	{
	public:
		SLATE_BEGIN_ARGS(SInheritanceTreeRow) {}

			//The filter text to highlight in the name and type columns
			SLATE_ATTRIBUTE(FText, HighlightText)

			//Called when sounds are dropped onto a sheet row
			SLATE_EVENT(FOnAssignSheetToSounds, OnAssignSheetToSounds)

			//Called when the re-center button of a sheet row is clicked
			SLATE_EVENT(FOnRecenterOnSheet, OnRecenterOnSheet)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, const FTreeNodePtr InEntryItem)
		{
			Item = InEntryItem;
			HighlightText = InArgs._HighlightText;
			OnAssignSheetToSounds = InArgs._OnAssignSheetToSounds;
			OnRecenterOnSheet = InArgs._OnRecenterOnSheet;

			//Rows drag as assets, and sheet rows accept dropped sounds
			SMultiColumnTableRow<FTreeNodePtr>::Construct(
				FSuperRowType::FArguments()
				.OnDragDetected(this, &SInheritanceTreeRow::HandleDragDetected)
				.OnDragEnter(this, &SInheritanceTreeRow::HandleDragEnter)
				.OnDragLeave(this, &SInheritanceTreeRow::HandleDragLeave)
				.OnCanAcceptDrop(this, &SInheritanceTreeRow::HandleCanAcceptDrop)
				.OnAcceptDrop(this, &SInheritanceTreeRow::HandleAcceptDrop),
				InOwnerTableView);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			if (!Item)
			{
				return SNullWidget::NullWidget;
			}

			const bool bIsSelectedSheet = Item->Relation == ENodeRelation::Selected;
			const bool bIsReferencer = Item->Relation == ENodeRelation::Referencer;
			const FSlateColor TextColor = bIsReferencer ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
			const FSlateFontInfo TextFont = bIsSelectedSheet ? FCoreStyle::Get().GetFontStyle("BoldFont") : FCoreStyle::Get().GetFontStyle("NormalFont");

			if (ColumnName == NameColumnName)
			{
				const UClass* AssetClass = Item->AssetData.GetClass();

				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SExpanderArrow, SharedThis(this))
						.IndentAmount(12.f)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(2.f, ColumnItemBoxPadding)
					[
						SNew(SImage)
						.Image(FSlateIconFinder::FindIconBrushForClass(AssetClass ? AssetClass : UObject::StaticClass()))
						.ColorAndOpacity(GetAssetColor(Item->AssetData))
						.DesiredSizeOverride(FVector2D(16.f, 16.f))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, ColumnItemBoxPadding)
					[
						SNew(STextBlock)
						.Text(FText::FromName(Item->AssetData.AssetName))
						.HighlightText(HighlightText)
						.Font(TextFont)
						.ColorAndOpacity(TextColor)
						.ToolTipText(FText::FromString(Item->AssetData.GetObjectPathString()))
					];
			}
			else if (ColumnName == TypeColumnName)
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, ColumnItemBoxPadding)
					[
						SNew(STextBlock)
						.Text(FText::FromName(Item->AssetData.AssetClassPath.GetAssetName()))
						.HighlightText(HighlightText)
						.ColorAndOpacity(TextColor)
					];
			}
			else if (ColumnName == RelationColumnName)
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, ColumnItemBoxPadding)
					[
						SNew(STextBlock)
						.Text(GetRelationText(Item->Relation))
						.Font(TextFont)
						.ColorAndOpacity(TextColor)
					];
			}
			else if (ColumnName == PathColumnName)
			{
				const FText PackagePath = FText::FromName(Item->AssetData.PackagePath);

				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, ColumnItemBoxPadding)
					[
						SNew(STextBlock)
						.Text(PackagePath)
						.ToolTipText(PackagePath)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					];
			}
			else if (ColumnName == ActionsColumnName)
			{
				const FAssetData AssetData = Item->AssetData;

				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(2.0f, 0.f)
					.VAlign(VAlign_Center)
					[
						//Sound rows keep a hidden add button, so the browse and edit buttons line up on every row
						SNew(SBox)
						.Visibility(IsSheetRow() ? EVisibility::Visible : EVisibility::Hidden)
						[
							PropertyCustomizationHelpers::MakeAddButton(
								FSimpleDelegate::CreateLambda([AssetData]() { OpenBuilderForAsset(AssetData); }),
								LOCTEXT("RowAddButtonTooltip", "Opens the property sheet builder to make a child of this property sheet"))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(2.0f, 0.f)
					.VAlign(VAlign_Center)
					[
						PropertyCustomizationHelpers::MakeBrowseButton(
							FSimpleDelegate::CreateLambda([AssetData]() { BrowseToAssetInContentBrowser(AssetData); }),
							LOCTEXT("RowBrowseButtonTooltip", "Browse to this asset in the Content Browser")
						)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f)
					.VAlign(VAlign_Center)
					[
						//Sheet rows re-center this tool on the sheet, sound rows open the sound editor
						IsSheetRow()
							? PropertyCustomizationHelpers::MakeCustomButton(
								FAppStyle::GetBrush("ClassIcon.TargetPoint"),
								FSimpleDelegate::CreateLambda([this, AssetData]() { OnRecenterOnSheet.ExecuteIfBound(AssetData); }),
								LOCTEXT("RowRecenterButtonTooltip", "Re-center this inheritance tree on this property sheet"))
							: PropertyCustomizationHelpers::MakeEditButton(
								FSimpleDelegate::CreateLambda([AssetData]() { OpenAssetInEditor(AssetData); }),
								LOCTEXT("RowEditButtonTooltip", "Open the editor for this asset"))
					];
			}

			return SNullWidget::NullWidget;
		}

	private:
		bool IsSheetRow() const
		{
			return Item && Item->Relation != ENodeRelation::Referencer;
		}

		FReply HandleDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
		{
			if (Item && InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
			{
				return FReply::Handled().BeginDragDrop(FAssetDragDropOp::New(Item->AssetData));
			}

			return FReply::Unhandled();
		}

		void HandleDragEnter(const FDragDropEvent& InDragDropEvent)
		{
			const TSharedPtr<FAssetDragDropOp> AssetDragDropOp = InDragDropEvent.GetOperationAs<FAssetDragDropOp>();

			if (!AssetDragDropOp || !IsSheetRow())
			{
				return;
			}

			const int32 NumSounds = GetDraggedSounds(InDragDropEvent).Num();

			if (NumSounds > 0)
			{
				AssetDragDropOp->SetToolTip(
					FText::Format(LOCTEXT("AssignSheetDragTooltip", "Assign {0} to {1} {1}|plural(one=sound,other=sounds)"), FText::FromName(Item->AssetData.AssetName), NumSounds),
					FAppStyle::GetBrush("Graph.ConnectorFeedback.OK"));
			}
			else
			{
				AssetDragDropOp->SetToolTip(LOCTEXT("AssignSheetNoSoundsDragTooltip", "Only sounds can take a property sheet"), FAppStyle::GetBrush("Graph.ConnectorFeedback.Error"));
			}
		}

		void HandleDragLeave(const FDragDropEvent& InDragDropEvent)
		{
			if (const TSharedPtr<FAssetDragDropOp> AssetDragDropOp = InDragDropEvent.GetOperationAs<FAssetDragDropOp>())
			{
				AssetDragDropOp->ResetToDefaultToolTip();
			}
		}

		TOptional<EItemDropZone> HandleCanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, FTreeNodePtr InTargetItem)
		{
			if (IsSheetRow() && !GetDraggedSounds(InDragDropEvent).IsEmpty())
			{
				return EItemDropZone::OntoItem;
			}

			return TOptional<EItemDropZone>();
		}

		FReply HandleAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, FTreeNodePtr InTargetItem)
		{
			const TArray<FAssetData> DraggedSounds = GetDraggedSounds(InDragDropEvent);

			if (!IsSheetRow() || DraggedSounds.IsEmpty())
			{
				return FReply::Unhandled();
			}

			OnAssignSheetToSounds.ExecuteIfBound(Item->AssetData, DraggedSounds);
			return FReply::Handled();
		}

		FTreeNodePtr Item;
		TAttribute<FText> HighlightText;
		FOnAssignSheetToSounds OnAssignSheetToSounds;
		FOnRecenterOnSheet OnRecenterOnSheet;
	};
}

bool AudioPropertiesSheetInheritanceTree::IsOnlyAssetInPackage(const FAssetData& InAssetData)
{
	TArray<FAssetData> PackageAssets;
	IAssetRegistry::GetChecked().GetAssetsByPackageName(InAssetData.PackageName, PackageAssets);

	return PackageAssets.Num() == 1;
}

SAudioPropertiesSheetInheritanceTreeWidget::~SAudioPropertiesSheetInheritanceTreeWidget()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnObjectPropertyChangedHandle);

	if (FContentBrowserModule* ContentBrowserModule = FModuleManager::GetModulePtr<FContentBrowserModule>("ContentBrowser"))
	{
		ContentBrowserModule->GetOnAssetSelectionChanged().Remove(ContentBrowserSelectionChangedHandle);
	}

	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnAssetAdded().Remove(AssetAddedHandle);
		AssetRegistry->OnAssetRemoved().Remove(AssetRemovedHandle);
		AssetRegistry->OnAssetRenamed().Remove(AssetRenamedHandle);
		AssetRegistry->OnFilesLoaded().Remove(FilesLoadedHandle);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnRegistryAssetChanged(const FAssetData& InAssetData)
{
	//The initial scan adds every asset, so the tree rebuilds once when OnFilesLoaded fires instead
	if (IAssetRegistry::GetChecked().IsLoadingAssets())
	{
		return;
	}

	if (InAssetData.IsInstanceOf<UAudioPropertiesSheetAsset>() || InAssetData.IsInstanceOf<USoundBase>())
	{
		RequestDeferredRebuild();
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnRegistryAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath)
{
	const FSoftObjectPath OldPath(InOldObjectPath);

	//The old path can stop resolving after a rename, so the stored selection follows the asset to its new path
	if (SelectedSheet.ToSoftObjectPath() == OldPath)
	{
		SelectedSheet = InAssetData;
		UpdateSheetPickerComboText();
	}

	if (LastSelectedAssetPath == OldPath)
	{
		LastSelectedAssetPath = InAssetData.ToSoftObjectPath();
	}

	OnRegistryAssetChanged(InAssetData);
}

void SAudioPropertiesSheetInheritanceTreeWidget::PostUndo(bool bSuccess)
{
	RequestDeferredRebuild();
}

void SAudioPropertiesSheetInheritanceTreeWidget::PostRedo(bool bSuccess)
{
	RequestDeferredRebuild();
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnContentBrowserSelectionChanged(const TArray<FAssetData>& InSelectedAssets, bool bIsPrimaryBrowser)
{
	if (bAutoSelectFromContentBrowser)
	{
		SelectFirstSheetIn(InSelectedAssets);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::SelectFirstSheetIn(const TArray<FAssetData>& InAssets)
{
	const FAssetData* FirstSheet = InAssets.FindByPredicate([](const FAssetData& AssetData) { return AssetData.IsInstanceOf<UAudioPropertiesSheetAsset>(); });

	//Selections without a sheet, or with the sheet that is already shown, keep the current tree
	if (FirstSheet && FirstSheet->ToSoftObjectPath() != SelectedSheet.ToSoftObjectPath())
	{
		SetSelectedSheet(*FirstSheet);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::Construct(const FArguments& InArgs)
{
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	SelectedSheet = InArgs._SelectedSheet;
	LastSelectedAssetPath = SelectedSheet.ToSoftObjectPath();

	//Panels are created once, the tab spawners only wrap them, so they keep their state when docked again
	TreePanelWidget = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(HeaderItemPadding)
		[
			SNew(SSearchBox)
			.HintText(LOCTEXT("FilterHintText", "Filter by name or type"))
			.OnTextChanged(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnFilterTextChanged)
		]
		+ SVerticalBox::Slot()
		[
			GenerateTreeWidget()
		];

	PropertiesPanelWidget = GeneratePropertyListWidget();
	DetailsPanelWidget = GenerateDetailsWidget();
	OnSelectedSheetChanged = InArgs._OnSelectedSheetChanged;

	RegisterExternalDelegates();

	//Without an owner tab the widget is embedded in the asset editor, which docks the properties and details panels itself
	if (!InArgs._OwnerTab.IsValid())
	{
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				GenerateSheetPickerWidget()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				GenerateOptionsWidget()
			]
			+ SVerticalBox::Slot()
			[
				TreePanelWidget.ToSharedRef()
			]
		];

		RebuildTree();
		return;
	}

	//The child tab manager lets users dock the tree, properties, and details panels side by side, stacked, or floating
	TSharedRef<SDockTab> OwnerTab = InArgs._OwnerTab.ToSharedRef();
	TabManager = FGlobalTabmanager::Get()->NewTabManager(OwnerTab);
	TabManager->SetOnPersistLayout(FTabManager::FOnPersistLayout::CreateStatic(&InheritanceTreeLayout::SaveLayout));

	TabManager->RegisterTabSpawner(InheritanceTreeLayout::TreeTabId, FOnSpawnTab::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::SpawnPanelTab, InheritanceTreeLayout::TreeTabId))
		.SetDisplayName(LOCTEXT("TreeTabLabel", "Inheritance Tree"));

	TabManager->RegisterTabSpawner(InheritanceTreeLayout::PropertiesTabId, FOnSpawnTab::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::SpawnPanelTab, InheritanceTreeLayout::PropertiesTabId))
		.SetDisplayName(LOCTEXT("PropertiesTabLabel", "Properties"));

	TabManager->RegisterTabSpawner(InheritanceTreeLayout::DetailsTabId, FOnSpawnTab::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::SpawnPanelTab, InheritanceTreeLayout::DetailsTabId))
		.SetDisplayName(LOCTEXT("DetailsTabLabel", "Details"));

	//Same default as the property sheet editor: the tree on the left half, details on top and properties below on the right half
	TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout(InheritanceTreeLayout::LayoutName)
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.5f)
				->AddTab(InheritanceTreeLayout::TreeTabId, ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.5f)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(InheritanceTreeLayout::DetailsTabId, ETabState::OpenedTab)
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(InheritanceTreeLayout::PropertiesTabId, ETabState::OpenedTab)
				)
			)
		);

	Layout = FLayoutSaveRestore::LoadFromConfig(GEditorLayoutIni, Layout);

	TSharedPtr<SWidget> DockedPanels = TabManager->RestoreFrom(Layout, InArgs._OwnerWindow);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			GenerateSheetPickerWidget()
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			GenerateOptionsWidget()
		]
		+ SVerticalBox::Slot()
		[
			DockedPanels.IsValid() ? DockedPanels.ToSharedRef() : SNullWidget::NullWidget
		]
	];

	RebuildTree();
}

void SAudioPropertiesSheetInheritanceTreeWidget::RegisterExternalDelegates()
{
	OnObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnObjectPropertyChanged);

	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	ContentBrowserSelectionChangedHandle = ContentBrowserModule.GetOnAssetSelectionChanged().AddSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnContentBrowserSelectionChanged);

	//Rebuild when sheets or sounds are created, deleted, or renamed, for example a sheet made by the builder
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	AssetAddedHandle = AssetRegistry.OnAssetAdded().AddSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnRegistryAssetChanged);
	AssetRemovedHandle = AssetRegistry.OnAssetRemoved().AddSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnRegistryAssetChanged);
	AssetRenamedHandle = AssetRegistry.OnAssetRenamed().AddSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnRegistryAssetRenamed);
	FilesLoadedHandle = AssetRegistry.OnFilesLoaded().AddSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::RequestDeferredRebuild);
}

TSharedRef<SDockTab> SAudioPropertiesSheetInheritanceTreeWidget::SpawnPanelTab(const FSpawnTabArgs& Args, FName InTabId)
{
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	TSharedPtr<SWidget> PanelWidget = PropertiesPanelWidget;
	FText PanelLabel = LOCTEXT("PropertiesTabLabel", "Properties");

	if (InTabId == InheritanceTreeLayout::TreeTabId)
	{
		PanelWidget = TreePanelWidget;
		PanelLabel = LOCTEXT("TreeTabLabel", "Inheritance Tree");
	}
	else if (InTabId == InheritanceTreeLayout::DetailsTabId)
	{
		PanelWidget = DetailsPanelWidget;
		PanelLabel = LOCTEXT("DetailsTabLabel", "Details");
	}

	//Panels cannot close, so users can move them but cannot lose them
	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		.CanEverClose(false)
		.Label(PanelLabel)
		[
			PanelWidget.IsValid() ? PanelWidget.ToSharedRef() : SNullWidget::NullWidget
		];
}

void SAudioPropertiesSheetInheritanceTreeWidget::SetSelectedSheet(const FAssetData& InSelectedSheet)
{
	SelectedSheet = InSelectedSheet;
	LastSelectedAssetPath = InSelectedSheet.ToSoftObjectPath();
	UpdateSheetPickerComboText();
	RebuildTree();

	OnSelectedSheetChanged.ExecuteIfBound(SelectedSheet);
}

TSharedRef<SWidget> SAudioPropertiesSheetInheritanceTreeWidget::GenerateSheetPickerWidget()
{
	TSharedRef<SWidget> ComboBoxContent = SNew(SHorizontalBox)
	+ SHorizontalBox::Slot()
	.FillWidth(1.0f)
	.VAlign(VAlign_Center)
	.Padding(5, 0)
	[
		SAssignNew(SheetPickerComboText, STextBlock)
	];

	UpdateSheetPickerComboText();

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(AudioPropertiesSheetInheritanceTreeWidget::HeaderItemPadding)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SelectedSheetLabel", "Property Sheet"))
				.Font(FCoreStyle::Get().GetFontStyle("BoldFont"))
				.ToolTipText(LOCTEXT("SelectedSheetTooltip", "The property sheet to show the inheritance tree of"))
			]
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.Padding(AudioPropertiesSheetInheritanceTreeWidget::ComboBoxPadding)
			.AutoWidth()
			[
				SAssignNew(SheetPickerComboButton, SComboButton)
				.OnGetMenuContent_Lambda([this]()
				{
					return AudioPropertiesSheetInheritanceTreeWidget::BuildAssetPickerWidget(SelectedSheet, FOnAssetSelected::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnSheetAssetSelected));
				})
				.ButtonContent()
				[
					ComboBoxContent
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f, 0.f)
			.VAlign(VAlign_Center)
			[
				PropertyCustomizationHelpers::MakeUseSelectedButton(
					FSimpleDelegate::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnSheetUseSelectedButtonClicked)
				)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f, 0.f)
			.VAlign(VAlign_Center)
			[
				PropertyCustomizationHelpers::MakeBrowseButton(
					FSimpleDelegate::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnSheetBrowseToButtonClicked)
				)
			]
		];
}

TSharedRef<SWidget> SAudioPropertiesSheetInheritanceTreeWidget::GenerateOptionsWidget()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(AudioPropertiesSheetInheritanceTreeWidget::HeaderItemPadding)
		[
			SNew(SButton)
			.Text(LOCTEXT("RefreshButton", "Refresh"))
			.ToolTipText(LOCTEXT("RefreshButtonTooltip", "Rebuilds the tree from the asset registry and the loaded assets"))
			.OnClicked_Lambda([this]()
			{
				RebuildTree();
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(AudioPropertiesSheetInheritanceTreeWidget::HeaderItemPadding)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([this]()
			{
				return bShowSoundBases ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
			{
				bShowSoundBases = NewState == ECheckBoxState::Checked;
				RebuildTree();
			})
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ShowSoundBasesCheckBox", "Show Referencing Sounds"))
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(AudioPropertiesSheetInheritanceTreeWidget::HeaderItemPadding)
		[
			SNew(SCheckBox)
			.ToolTipText(LOCTEXT("AutoSelectCheckBoxTooltip", "When the Content Browser selection contains a property sheet, show the inheritance tree of that sheet"))
			.IsChecked_Lambda([this]()
			{
				return bAutoSelectFromContentBrowser ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
			{
				bAutoSelectFromContentBrowser = NewState == ECheckBoxState::Checked;

				//Apply the current selection, so the user does not need to select the sheet again
				if (bAutoSelectFromContentBrowser)
				{
					TArray<FAssetData> SelectedAssets;
					GEditor->GetContentBrowserSelections(SelectedAssets);
					SelectFirstSheetIn(SelectedAssets);
				}
			})
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AutoSelectCheckBox", "CB Auto-Select"))
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		.Padding(AudioPropertiesSheetInheritanceTreeWidget::HeaderItemPadding)
		[
			SNew(STextBlock)
			.Text(this, &SAudioPropertiesSheetInheritanceTreeWidget::GetStatusText)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
}

TSharedRef<SWidget> SAudioPropertiesSheetInheritanceTreeWidget::GenerateTreeWidget()
{
	using namespace AudioPropertiesSheetInheritanceTree;

	TreeView = SNew(STreeView<FTreeNodePtr>)
		.TreeItemsSource(&FilteredRootNodes)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnGenerateRowForTree)
		.OnGetChildren(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnGetChildrenForTree)
		.OnMouseButtonDoubleClick(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnTreeItemDoubleClicked)
		.OnSelectionChanged(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnTreeSelectionChanged)
		.OnContextMenuOpening(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnTreeContextMenuOpening)
		.HeaderRow
		(
			SNew(SHeaderRow)
			+ SHeaderRow::Column(AudioPropertiesSheetInheritanceTreeWidget::NameColumnName)
				.DefaultLabel(LOCTEXT("NameColumnHeaderName", "Name"))
				.FillWidth(0.4f)
			+ SHeaderRow::Column(AudioPropertiesSheetInheritanceTreeWidget::ActionsColumnName)
				.DefaultLabel(FText::GetEmpty())
				.FixedWidth(80.f)
				.HAlignCell(HAlign_Center)
			+ SHeaderRow::Column(AudioPropertiesSheetInheritanceTreeWidget::TypeColumnName)
				.DefaultLabel(LOCTEXT("TypeColumnHeaderName", "Type"))
				.FillWidth(0.15f)
			+ SHeaderRow::Column(AudioPropertiesSheetInheritanceTreeWidget::RelationColumnName)
				.DefaultLabel(LOCTEXT("RelationColumnHeaderName", "Relation"))
				.FillWidth(0.15f)
			+ SHeaderRow::Column(AudioPropertiesSheetInheritanceTreeWidget::PathColumnName)
				.DefaultLabel(LOCTEXT("PathColumnHeaderName", "Path"))
				.FillWidth(0.3f)
		);

	return TreeView.ToSharedRef();
}

void SAudioPropertiesSheetInheritanceTreeWidget::UpdateSheetPickerComboText() const
{
	if (SheetPickerComboText)
	{
		SheetPickerComboText->SetText(FText::FromString(SelectedSheet.IsValid() ? SelectedSheet.AssetName.ToString() : "None"));
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::RebuildTree()
{
	using namespace AudioPropertiesSheetInheritanceTree;
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	bRebuildPending = false;
	RootNodes.Empty();
	SelectedNode.Reset();

	const UAudioPropertiesSheetAsset* Sheet = SelectedSheet.IsValid() ? Cast<UAudioPropertiesSheetAsset>(SelectedSheet.GetAsset()) : nullptr;

	if (Sheet)
	{
		FSheetToChildrenMap LoadedChildren;
		FSheetToSoundsMap LoadedReferencers;
		GatherLoadedRelations(LoadedChildren, LoadedReferencers);

		//Parents are hard references, so the whole chain is loaded with the selected sheet
		TSet<const UAudioPropertiesSheetAsset*> VisitedSheets = { Sheet };
		TArray<const UAudioPropertiesSheetAsset*> AncestorChain;

		for (const UAudioPropertiesSheetAsset* Parent = Sheet->PropertiesSheet.Parent; Parent; Parent = Parent->PropertiesSheet.Parent)
		{
			bool bAlreadyVisited = false;
			VisitedSheets.Add(Parent, &bAlreadyVisited);

			if (bAlreadyVisited)
			{
				UE_LOGF(LogAudioPropertiesEditor, Warning, "Found a cycle in the parent chain of property sheet %ls at %ls", *Sheet->GetPathName(), *Parent->GetPathName());
				break;
			}

			AncestorChain.Add(Parent);
		}

		SelectedNode = MakeNode(MakeLightweightAssetData(*Sheet), ENodeRelation::Selected);
		AddDescendantNodes(*SelectedNode, *Sheet, VisitedSheets, LoadedChildren, LoadedReferencers);

		if (bShowSoundBases)
		{
			AddReferencerNodes(*SelectedNode, *Sheet, LoadedReferencers);
		}

		//Wrap the selected node in its ancestors, from the closest parent to the root sheet
		FTreeNodePtr CurrentNode = SelectedNode;

		for (const UAudioPropertiesSheetAsset* Ancestor : AncestorChain)
		{
			FTreeNodePtr AncestorNode = MakeNode(MakeLightweightAssetData(*Ancestor), ENodeRelation::Ancestor);
			AncestorNode->Children.Add(CurrentNode);

			if (bShowSoundBases)
			{
				AddReferencerNodes(*AncestorNode, *Ancestor, LoadedReferencers);
			}

			CurrentNode = AncestorNode;
		}

		RootNodes.Add(CurrentNode);
	}

	ApplyFilter();
}

void SAudioPropertiesSheetInheritanceTreeWidget::ApplyFilter()
{
	using namespace AudioPropertiesSheetInheritanceTree;

	FilteredRootNodes.Empty();
	FilteredSelectedNode.Reset();
	FilteredLastSelectedNode.Reset();

	for (const FTreeNodePtr& RootNode : RootNodes)
	{
		if (FTreeNodePtr FilteredRootNode = FilterNodeRecursive(RootNode))
		{
			FilteredRootNodes.Add(FilteredRootNode);
		}
	}

	if (TreeView.IsValid())
	{
		for (const FTreeNodePtr& RootNode : FilteredRootNodes)
		{
			ExpandNodeRecursive(RootNode);
		}

		TreeView->RequestTreeRefresh();

		//Keep the row the user selected if it is still visible, otherwise fall back to the selected sheet
		const FTreeNodePtr NodeToSelect = FilteredLastSelectedNode ? FilteredLastSelectedNode : FilteredSelectedNode;

		if (NodeToSelect)
		{
			TreeView->SetSelection(NodeToSelect);
			TreeView->RequestScrollIntoView(NodeToSelect);
		}
		else
		{
			TreeView->ClearSelection();
		}
	}
}

AudioPropertiesSheetInheritanceTree::FTreeNodePtr SAudioPropertiesSheetInheritanceTreeWidget::FilterNodeRecursive(const AudioPropertiesSheetInheritanceTree::FTreeNodePtr& Node)
{
	using namespace AudioPropertiesSheetInheritanceTree;

	if (!Node)
	{
		return nullptr;
	}

	//Filtered nodes are copies, so the unfiltered tree stays intact when the filter text changes
	FTreeNodePtr FilteredNode = MakeShared<FTreeNode>();
	FilteredNode->AssetData = Node->AssetData;
	FilteredNode->Relation = Node->Relation;

	for (const FTreeNodePtr& ChildNode : Node->Children)
	{
		if (FTreeNodePtr FilteredChildNode = FilterNodeRecursive(ChildNode))
		{
			FilteredNode->Children.Add(FilteredChildNode);
		}
	}

	//Keep a node if it matches, or if it is on the path to a node that matches
	const FString FilterString = FilterText.ToString();
	const bool bMatchesFilter = FilterString.IsEmpty()
		|| Node->AssetData.AssetName.ToString().Contains(FilterString)
		|| Node->AssetData.AssetClassPath.GetAssetName().ToString().Contains(FilterString);

	if (!bMatchesFilter && FilteredNode->Children.IsEmpty())
	{
		return nullptr;
	}

	if (Node == SelectedNode)
	{
		FilteredSelectedNode = FilteredNode;
	}

	if (!FilteredLastSelectedNode && Node->AssetData.ToSoftObjectPath() == LastSelectedAssetPath)
	{
		FilteredLastSelectedNode = FilteredNode;
	}

	return FilteredNode;
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnFilterTextChanged(const FText& InFilterText)
{
	FilterText = InFilterText;
	ApplyFilter();
}

void SAudioPropertiesSheetInheritanceTreeWidget::RequestDeferredRebuild()
{
	if (bRebuildPending)
	{
		return;
	}

	bRebuildPending = true;

	//Rebuild on the next tick, so the tree does not load assets inside a property change notification
	RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateLambda([WeakThis = SharedThis(this).ToWeakPtr()](double InCurrentTime, float InDeltaTime)
	{
		if (TSharedPtr<SAudioPropertiesSheetInheritanceTreeWidget> PinnedThis = WeakThis.Pin())
		{
			if (PinnedThis->bRebuildPending)
			{
				PinnedThis->RebuildTree();
			}
		}

		return EActiveTimerReturnType::Stop;
	}));
}

void SAudioPropertiesSheetInheritanceTreeWidget::GatherLoadedRelations(FSheetToChildrenMap& OutLoadedChildren, FSheetToSoundsMap& OutLoadedReferencers) const
{
	//The asset registry only knows saved references, so loaded assets are the source of truth for unsaved changes
	for (TObjectIterator<UAudioPropertiesSheetAsset> It; It; ++It)
	{
		const UAudioPropertiesSheetAsset* LoadedSheet = *It;

		if (LoadedSheet->IsAsset() && LoadedSheet->PropertiesSheet.Parent)
		{
			OutLoadedChildren.FindOrAdd(LoadedSheet->PropertiesSheet.Parent.Get()).Add(LoadedSheet);
		}
	}

	if (!bShowSoundBases)
	{
		return;
	}

	for (TObjectIterator<USoundBase> It; It; ++It)
	{
		const USoundBase* LoadedSound = *It;

		if (!LoadedSound->IsAsset())
		{
			continue;
		}

		if (const UAudioPropertiesSheetAsset* ReferencedSheet = Cast<UAudioPropertiesSheetAsset>(LoadedSound->AudioPropertiesSheet))
		{
			OutLoadedReferencers.FindOrAdd(ReferencedSheet).Add(LoadedSound);
		}
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::AddDescendantNodes(AudioPropertiesSheetInheritanceTree::FTreeNode& Node, const UAudioPropertiesSheetAsset& Sheet, TSet<const UAudioPropertiesSheetAsset*>& VisitedSheets, const FSheetToChildrenMap& LoadedChildren, const FSheetToSoundsMap& LoadedReferencers) const
{
	using namespace AudioPropertiesSheetInheritanceTree;
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	TSet<const UAudioPropertiesSheetAsset*> ChildSheets;

	if (const TArray<const UAudioPropertiesSheetAsset*>* LoadedChildSheets = LoadedChildren.Find(&Sheet))
	{
		ChildSheets.Append(*LoadedChildSheets);
	}

	//A package reference does not prove the sheet is a child, so load each candidate and check its parent
	TArray<FAssetData> RegistryChildren;
	GetRegistryReferencers(Sheet, UAudioPropertiesSheetAsset::StaticClass(), RegistryChildren);

	for (const FAssetData& ChildData : RegistryChildren)
	{
		const UAudioPropertiesSheetAsset* ChildSheet = Cast<UAudioPropertiesSheetAsset>(ChildData.GetAsset());

		if (ChildSheet && ChildSheet->PropertiesSheet.Parent == &Sheet)
		{
			ChildSheets.Add(ChildSheet);
		}
	}

	TArray<const UAudioPropertiesSheetAsset*> SortedChildSheets = ChildSheets.Array();
	SortedChildSheets.Sort([](const UAudioPropertiesSheetAsset& First, const UAudioPropertiesSheetAsset& Second)
	{
		return First.GetFName().LexicalLess(Second.GetFName());
	});

	for (const UAudioPropertiesSheetAsset* ChildSheet : SortedChildSheets)
	{
		bool bAlreadyVisited = false;
		VisitedSheets.Add(ChildSheet, &bAlreadyVisited);

		if (bAlreadyVisited)
		{
			UE_LOGF(LogAudioPropertiesEditor, Warning, "Found a cycle in the descendants of property sheet %ls at %ls", *Sheet.GetPathName(), *ChildSheet->GetPathName());
			continue;
		}

		FTreeNodePtr ChildNode = MakeNode(MakeLightweightAssetData(*ChildSheet), ENodeRelation::Descendant);
		AddDescendantNodes(*ChildNode, *ChildSheet, VisitedSheets, LoadedChildren, LoadedReferencers);

		if (bShowSoundBases)
		{
			AddReferencerNodes(*ChildNode, *ChildSheet, LoadedReferencers);
		}

		Node.Children.Add(ChildNode);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::AddReferencerNodes(AudioPropertiesSheetInheritanceTree::FTreeNode& Node, const UAudioPropertiesSheetAsset& Sheet, const FSheetToSoundsMap& LoadedReferencers) const
{
	using namespace AudioPropertiesSheetInheritanceTree;
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	TArray<FAssetData> ReferencerAssets;

	if (const TArray<const USoundBase*>* LoadedSounds = LoadedReferencers.Find(&Sheet))
	{
		for (const USoundBase* LoadedSound : *LoadedSounds)
		{
			ReferencerAssets.Add(MakeLightweightAssetData(*LoadedSound));
		}
	}

	//A sound alone in its package references the sheet itself, through its sheet property or its asset user data, so it needs no load
	TArray<FAssetData> RegistrySounds;
	GetRegistryReferencers(Sheet, USoundBase::StaticClass(), RegistrySounds);

	for (const FAssetData& SoundData : RegistrySounds)
	{
		//A loaded sound was already handled above from its in-memory sheet pointer, which can differ from the saved one
		if (SoundData.IsAssetLoaded())
		{
			continue;
		}

		if (IsOnlyAssetInPackage(SoundData))
		{
			ReferencerAssets.Add(SoundData);
			continue;
		}

		//The reference can come from another asset in the same package, so load the sound and check its sheet
		const USoundBase* Sound = Cast<USoundBase>(SoundData.GetAsset());

		if (Sound && Sound->AudioPropertiesSheet.Get() == &Sheet)
		{
			ReferencerAssets.Add(SoundData);
		}
	}

	ReferencerAssets.Sort([](const FAssetData& First, const FAssetData& Second)
	{
		return First.AssetName.LexicalLess(Second.AssetName);
	});

	for (const FAssetData& ReferencerAsset : ReferencerAssets)
	{
		Node.Children.Add(MakeNode(ReferencerAsset, ENodeRelation::Referencer));
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::ExpandNodeRecursive(const AudioPropertiesSheetInheritanceTree::FTreeNodePtr& Node)
{
	if (!Node || !TreeView.IsValid())
	{
		return;
	}

	TreeView->SetItemExpansion(Node, true);

	for (const AudioPropertiesSheetInheritanceTree::FTreeNodePtr& ChildNode : Node->Children)
	{
		ExpandNodeRecursive(ChildNode);
	}
}

TSharedRef<ITableRow> SAudioPropertiesSheetInheritanceTreeWidget::OnGenerateRowForTree(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(AudioPropertiesSheetInheritanceTreeWidget::SInheritanceTreeRow, OwnerTable, InItem)
		.HighlightText_Lambda([this]() { return FilterText; })
		.OnAssignSheetToSounds(this, &SAudioPropertiesSheetInheritanceTreeWidget::AssignSheetToSounds)
		.OnRecenterOnSheet(this, &SAudioPropertiesSheetInheritanceTreeWidget::SetSelectedSheet);
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnGetChildrenForTree(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem, TArray<AudioPropertiesSheetInheritanceTree::FTreeNodePtr>& OutChildren)
{
	if (InItem)
	{
		OutChildren = InItem->Children;
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnTreeItemDoubleClicked(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem)
{
	if (InItem)
	{
		OpenAsset(InItem->AssetData);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnTreeSelectionChanged(AudioPropertiesSheetInheritanceTree::FTreeNodePtr InItem, ESelectInfo::Type InSelectInfo)
{
	//A row hidden by the filter clears the selection, but the user choice is kept for when the row shows again
	if (InItem)
	{
		LastSelectedAssetPath = InItem->AssetData.ToSoftObjectPath();
	}

	UpdatePropertyList(InItem);
}

TSharedRef<SWidget> SAudioPropertiesSheetInheritanceTreeWidget::GeneratePropertyListWidget()
{
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	PropertyListView = SNew(SListView<AudioPropertiesSheetInheritanceTree::FPropertyListEntryPtr>)
		.ListItemsSource(&PropertyEntries)
		.SelectionMode(ESelectionMode::None)
		.OnGenerateRow(this, &SAudioPropertiesSheetInheritanceTreeWidget::OnGenerateRowForPropertyList)
		.HeaderRow
		(
			SNew(SHeaderRow)
			+ SHeaderRow::Column(PropertyNameColumnName)
				.DefaultLabel(LOCTEXT("PropertyNameColumnHeaderName", "Property"))
				.FillWidth(0.35f)
			+ SHeaderRow::Column(PropertyValueColumnName)
				.DefaultLabel(LOCTEXT("PropertyValueColumnHeaderName", "Value"))
				.FillWidth(0.45f)
			+ SHeaderRow::Column(PropertySourceColumnName)
				.DefaultLabel(LOCTEXT("PropertySourceColumnHeaderName", "Source"))
				.DefaultTooltip(LOCTEXT("PropertySourceColumnHeaderTooltip",
					"The sheet that provides the value.\n"
					"- \"This sheet\": the selected sheet sets the value. If a parent sheet also defines the property, the selected sheet overrides it.\n"
					"- A parent sheet name: the selected sheet inherits the value from that parent and does not override it.\n"
					"Hover a cell to see which parent value is overridden, if any.\n"
					"For a sound, \"Asset Local Override\" means the sound ignores the sheet for this property and applies its own value, which is the value shown."))
				.FillWidth(0.2f)
		);

	return PropertyListView.ToSharedRef();
}

TSharedRef<ITableRow> SAudioPropertiesSheetInheritanceTreeWidget::OnGenerateRowForPropertyList(AudioPropertiesSheetInheritanceTree::FPropertyListEntryPtr InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(AudioPropertiesSheetInheritanceTreeWidget::SPropertyListRow, OwnerTable, InItem);
}

void SAudioPropertiesSheetInheritanceTreeWidget::UpdatePropertyList(const AudioPropertiesSheetInheritanceTree::FTreeNodePtr& InItem)
{
	UObject* SelectedObject = InItem ? InItem->AssetData.GetAsset() : nullptr;
	ShownAsset = SelectedObject;
	RefreshPropertyList();

	//Filter changes select copies of the same rows, so refresh the details view only when the object changes
	if (DetailsView.IsValid())
	{
		const TArray<TWeakObjectPtr<UObject>>& DetailsObjects = DetailsView->GetSelectedObjects();

		if (DetailsObjects.Num() != 1 || DetailsObjects[0].Get() != SelectedObject)
		{
			DetailsView->SetObject(SelectedObject);
		}
	}
}

TSharedRef<SWidget> SAudioPropertiesSheetInheritanceTreeWidget::GenerateDetailsWidget()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = true;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ObjectsUseNameArea;

	DetailsView = PropertyModule.CreateDetailView(DetailsViewArgs);

	//Space between the tab and the name area of the inspected object
	return SNew(SBox)
		.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			DetailsView.ToSharedRef()
		];
}

void SAudioPropertiesSheetInheritanceTreeWidget::RefreshPropertyList()
{
	using namespace AudioPropertiesSheetInheritanceTree;

	PropertyEntries.Reset();

	const UObject* Asset = ShownAsset.Get();

	if (const UAudioPropertiesSheetAsset* Sheet = Cast<UAudioPropertiesSheetAsset>(Asset))
	{
		GatherSheetPropertyEntries(*Sheet);
	}
	else if (const USoundBase* Sound = Cast<USoundBase>(Asset))
	{
		GatherSoundPropertyEntries(*Sound);
	}

	PropertyEntries.Sort([](const FPropertyListEntryPtr& First, const FPropertyListEntryPtr& Second)
	{
		return First->Name.CompareTo(Second->Name) < 0;
	});

	if (PropertyListView.IsValid())
	{
		PropertyListView->RequestListRefresh();
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::GatherSheetPropertyEntries(const UAudioPropertiesSheetAsset& InSheet)
{
	using namespace AudioPropertiesSheetInheritanceTree;
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	//Map each sheet struct in the parent chain to its asset, to name the sheet that provides each value
	TMap<const FAudioPropertiesSheet*, const UAudioPropertiesSheetAsset*> SheetToAsset;

	for (const UAudioPropertiesSheetAsset* ChainSheet = &InSheet; ChainSheet && !SheetToAsset.Contains(&ChainSheet->PropertiesSheet); ChainSheet = ChainSheet->PropertiesSheet.Parent)
	{
		SheetToAsset.Add(&ChainSheet->PropertiesSheet, ChainSheet);
	}

	TSet<FName> VisitedPropertyNames;

	auto OnPropertyVisited = [this, &InSheet, &SheetToAsset, &VisitedPropertyNames](const FPropertyBagPropertyDesc& PropertyDesc, const FAudioPropertiesSheet& OwningSheet)
	{
		//The visitor walks from the leaf to the root, so the first sheet that declares a property provides its value
		bool bAlreadyVisited = false;
		VisitedPropertyNames.Add(PropertyDesc.Name, &bAlreadyVisited);

		if (bAlreadyVisited || !PropertyDesc.CachedProperty)
		{
			return;
		}

		const void* ValuePtr = PropertyDesc.CachedProperty->ContainerPtrToValuePtr<void>(OwningSheet.Properties.GetValue().GetMemory());
		const UAudioPropertiesSheetAsset* const* OwningAsset = SheetToAsset.Find(&OwningSheet);

		FPropertyListEntryPtr Entry = MakeShared<FPropertyListEntry>();
		Entry->Name = FText::FromName(PropertyDesc.Name);
		FillPropertyEntry(*Entry, *PropertyDesc.CachedProperty, ValuePtr);

		//The closest parent of the providing sheet that also defines the property, which the providing sheet overrides
		const UAudioPropertiesSheetAsset* OverriddenParent = OwningSheet.FindClosestParentWithProperty(*PropertyDesc.CachedProperty).Value.Get();
		const FText OverriddenParentName = OverriddenParent ? FText::FromName(OverriddenParent->GetFName()) : FText::GetEmpty();

		if (OwningAsset && *OwningAsset == &InSheet)
		{
			Entry->Source = LOCTEXT("SourceLocalSheet", "This sheet");
			Entry->SourceToolTip = OverriddenParent
				? FText::Format(LOCTEXT("SourceLocalOverrideTooltip", "This sheet overrides the value from {0}."), OverriddenParentName)
				: LOCTEXT("SourceLocalOnlyTooltip", "Only this sheet defines this property. No parent sheet defines it.");
		}
		else
		{
			Entry->Source = OwningAsset ? FText::FromName((*OwningAsset)->GetFName()) : FText::GetEmpty();
			Entry->SourceToolTip = OverriddenParent
				? FText::Format(LOCTEXT("SourceInheritedOverrideTooltip", "Inherited from {0}. This sheet does not override it.\n{0} overrides the value from {1}."), Entry->Source, OverriddenParentName)
				: FText::Format(LOCTEXT("SourceInheritedTooltip", "Inherited from {0}. This sheet does not override it."), Entry->Source);
		}

		PropertyEntries.Add(Entry);
	};

	AudioPropertiesUtils::VisitLeafMostProperties(InSheet, OnPropertyVisited);
}

void SAudioPropertiesSheetInheritanceTreeWidget::GatherSoundPropertyEntries(const USoundBase& InSound)
{
	using namespace AudioPropertiesSheetInheritanceTree;
	using namespace AudioPropertiesSheetInheritanceTreeWidget;

	const UAudioPropertiesSheetAsset* SoundSheet = Cast<UAudioPropertiesSheetAsset>(InSound.AudioPropertiesSheet);

	if (!SoundSheet)
	{
		return;
	}

	//GetTargetedPropertyNames ignores local overrides, so properties the sound skips are also listed
	TArray<FName> TargetedPropertyNames;
	SoundSheet->GetTargetedPropertyNames(&InSound, TargetedPropertyNames);

	const TSet<FName> UniquePropertyNames(TargetedPropertyNames);

	for (const FName& PropertyName : UniquePropertyNames)
	{
		const FProperty* Property = FindFProperty<FProperty>(InSound.GetClass(), PropertyName);

		if (!Property)
		{
			continue;
		}

		FPropertyListEntryPtr Entry = MakeShared<FPropertyListEntry>();
		Entry->Name = Property->GetDisplayNameText();
		FillPropertyEntry(*Entry, *Property, Property->ContainerPtrToValuePtr<void>(&InSound));
		Entry->bIsLocalOverride = !InSound.ShouldParseProperty(*Property);
		const FText SoundSheetName = FText::FromName(SoundSheet->GetFName());
		Entry->Source = Entry->bIsLocalOverride ? LOCTEXT("SourceAssetLocalOverride", "Asset Local Override") : SoundSheetName;
		Entry->SourceToolTip = Entry->bIsLocalOverride
			? FText::Format(LOCTEXT("SourceAssetLocalOverrideTooltip", "This sound ignores {0} for this property and applies its own value.\nThe value shown is the value of the sound, which is the value it uses."), SoundSheetName)
			: FText::Format(LOCTEXT("SourceSoundSheetTooltip", "{0} sets this value on the sound."), SoundSheetName);

		PropertyEntries.Add(Entry);
	}
}

TSharedPtr<SWidget> SAudioPropertiesSheetInheritanceTreeWidget::OnTreeContextMenuOpening()
{
	using namespace AudioPropertiesSheetInheritanceTree;

	TArray<FTreeNodePtr> SelectedItems = TreeView->GetSelectedItems();

	if (SelectedItems.IsEmpty() || !SelectedItems[0])
	{
		return nullptr;
	}

	const FTreeNodePtr Node = SelectedItems[0];

	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("OpenAssetMenuEntry", "Open"),
		LOCTEXT("OpenAssetMenuEntryTooltip", "Opens the editor for this asset"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::OpenAsset, Node->AssetData)));

	MenuBuilder.AddMenuEntry(
		LOCTEXT("BrowseToAssetMenuEntry", "Browse to Asset"),
		LOCTEXT("BrowseToAssetMenuEntryTooltip", "Shows this asset in the Content Browser"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SAudioPropertiesSheetInheritanceTreeWidget::BrowseToAsset, Node->AssetData)));

	if (Node->Relation == ENodeRelation::Ancestor || Node->Relation == ENodeRelation::Descendant)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("ShowTreeMenuEntry", "Show Inheritance Tree"),
			LOCTEXT("ShowTreeMenuEntryTooltip", "Shows the inheritance tree of this property sheet"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSPLambda(this, [this, SheetAssetData = Node->AssetData]()
			{
				SetSelectedSheet(SheetAssetData);
			})));
	}

	//The builder makes a child of a sheet, or a new sheet from the properties of a sound
	const bool bIsSheet = Node->Relation != ENodeRelation::Referencer;

	MenuBuilder.AddMenuEntry(
		LOCTEXT("MakePropertySheetMenuEntry", "Make Property Sheet"),
		bIsSheet
			? LOCTEXT("MakeChildSheetMenuEntryTooltip", "Opens the property sheet builder to make a child of this property sheet")
			: LOCTEXT("MakeSheetFromSoundMenuEntryTooltip", "Opens the property sheet builder to make a property sheet from the properties of this sound"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Adjust"),
		FUIAction(FExecuteAction::CreateLambda([SourceAssetData = Node->AssetData]()
		{
			AudioPropertiesSheetInheritanceTreeWidget::OpenBuilderForAsset(SourceAssetData);
		})));

	return MenuBuilder.MakeWidget();
}

FText SAudioPropertiesSheetInheritanceTreeWidget::GetStatusText() const
{
	if (IAssetRegistry::GetChecked().IsLoadingAssets())
	{
		return LOCTEXT("StatusRegistryLoading", "The asset registry is still scanning. The tree can be incomplete until you refresh it.");
	}

	if (!SelectedSheet.IsValid())
	{
		return LOCTEXT("StatusNoSheet", "Select a property sheet.");
	}

	if (RootNodes.IsEmpty())
	{
		return LOCTEXT("StatusSheetNotLoaded", "Could not load the selected property sheet.");
	}

	if (FilteredRootNodes.IsEmpty())
	{
		return LOCTEXT("StatusNoFilterMatch", "No assets match the filter.");
	}

	return FText::GetEmpty();
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnSheetAssetSelected(const FAssetData& InSelectedSheet)
{
	SetSelectedSheet(InSelectedSheet);

	if (SheetPickerComboButton)
	{
		SheetPickerComboButton->SetIsOpen(false);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnSheetBrowseToButtonClicked() const
{
	BrowseToAsset(SelectedSheet);
}


void SAudioPropertiesSheetInheritanceTreeWidget::OnSheetUseSelectedButtonClicked()
{
	TArray<FAssetData> SelectedAssets;
	GEditor->GetContentBrowserSelections(SelectedAssets);

	const FAssetData* SelectedSheetData = SelectedAssets.FindByPredicate([](const FAssetData& AssetData) { return AssetData.IsInstanceOf<UAudioPropertiesSheetAsset>(); });

	if (SelectedSheetData)
	{
		SetSelectedSheet(*SelectedSheetData);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::OpenAsset(FAssetData InAssetData) const
{
	AudioPropertiesSheetInheritanceTreeWidget::OpenAssetInEditor(InAssetData);
}

void SAudioPropertiesSheetInheritanceTreeWidget::BrowseToAsset(FAssetData InAssetData) const
{
	AudioPropertiesSheetInheritanceTreeWidget::BrowseToAssetInContentBrowser(InAssetData);
}

void SAudioPropertiesSheetInheritanceTreeWidget::AssignSheetToSounds(const FAssetData& InSheetData, const TArray<FAssetData>& InSoundDatas)
{
	UAudioPropertiesSheetAsset* Sheet = Cast<UAudioPropertiesSheetAsset>(InSheetData.GetAsset());
	FProperty* SheetProperty = FindFProperty<FProperty>(USoundBase::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundBase, AudioPropertiesSheet));

	if (!Sheet || !SheetProperty)
	{
		return;
	}

	const FScopedTransaction Transaction(FText::Format(LOCTEXT("AssignSheetTransaction", "Assign Property Sheet {0}"), FText::FromName(Sheet->GetFName())));

	for (const FAssetData& SoundData : InSoundDatas)
	{
		USoundBase* Sound = Cast<USoundBase>(SoundData.GetAsset());

		if (!Sound || Sound->AudioPropertiesSheet == Sheet)
		{
			continue;
		}

		//Same edit path as the details panel, so the sound rebinds to the sheet and injects its values
		Sound->Modify();
		Sound->PreEditChange(SheetProperty);
		Sound->AudioPropertiesSheet = Sheet;

		FPropertyChangedEvent PropertyChangedEvent(SheetProperty, EPropertyChangeType::ValueSet);
		Sound->PostEditChangeProperty(PropertyChangedEvent);
	}
}

void SAudioPropertiesSheetInheritanceTreeWidget::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent)
{
	if (!InObject)
	{
		return;
	}

	const FName PropertyName = InPropertyChangedEvent.GetPropertyName();
	const bool bSheetParentChanged = InObject->IsA<UAudioPropertiesSheetAsset>() && PropertyName == GET_MEMBER_NAME_CHECKED(FAudioPropertiesSheet, Parent);
	const bool bSoundSheetChanged = InObject->IsA<USoundBase>() && PropertyName == GET_MEMBER_NAME_CHECKED(USoundBase, AudioPropertiesSheet);

	if (bSheetParentChanged || bSoundSheetChanged)
	{
		RequestDeferredRebuild();
	}

	//Any edit on the shown asset or on a sheet can change the listed values
	const UObject* Asset = ShownAsset.Get();

	if (Asset && (InObject == Asset || InObject->IsA<UAudioPropertiesSheetAsset>()))
	{
		RefreshPropertyList();
	}
}

#undef LOCTEXT_NAMESPACE
