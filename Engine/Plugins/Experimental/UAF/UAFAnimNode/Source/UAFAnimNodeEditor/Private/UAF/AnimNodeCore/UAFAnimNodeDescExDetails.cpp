// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeDescExDetails.h"

#include "DetailWidgetRow.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "InstancedStructDetails.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "SDropTarget.h"
#include "SInstancedStructPicker.h"
#include "Styling/SlateIconFinder.h"
#include "StructViewerModule.h"
#include "StructViewerFilter.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierListController.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAFAnimNodeDescFactory.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "UAFAnimNodeDescExDetails"

namespace UE::UAF::AnimNodeEditor
{
	//////////////////////////////////////////////////////////////////////////
	// Wrapper widget to pop up a context menu
	class SContextMenuWrapper : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_RetVal(TSharedRef<SWidget>, FOnGetContextMenu)

		SLATE_BEGIN_ARGS(SContextMenuWrapper) {}
			SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_EVENT(FOnGetContextMenu, OnGetContextMenu)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			OnGetContextMenu = InArgs._OnGetContextMenu;
			ChildSlot
			[
				InArgs._Content.Widget
			];
		}

		virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && OnGetContextMenu.IsBound())
			{
				const FWidgetPath WidgetPath = MouseEvent.GetEventPath() ? *MouseEvent.GetEventPath() : FWidgetPath();
				FSlateApplication::Get().PushMenu(
					AsShared(),
					WidgetPath,
					OnGetContextMenu.Execute(),
					MouseEvent.GetScreenSpacePosition(),
					FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));

				return FReply::Handled();
			}
			return FReply::Unhandled();
		}

	private:
		FOnGetContextMenu OnGetContextMenu;
	};

	//////////////////////////////////////////////////////////////////////////
	// Base node inner-property builder
	//
	// Shows the base node desc's inner properties as children, but hides the asset property in-place: that
	// property is instead edited via the header-row asset selector. The property to hide is reported by the
	// node type itself through IUAFAnimNodeDescHasAsset::GetAssetPropertyName().
	class FBaseNodeDataDetails : public FInstancedStructDataDetails
	{
	public:
		explicit FBaseNodeDataDetails(TSharedPtr<IPropertyHandle> InStructProperty)
			: FInstancedStructDataDetails(InStructProperty)
			, StructPropertyHandle(InStructProperty)
		{
		}

		virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override
		{
			if (TSharedPtr<IPropertyHandle> ChildHandle = ChildRow.GetPropertyHandle())
			{
				if (const FProperty* Property = ChildHandle->GetProperty())
				{
					if (Property->GetFName() == GetAssetPropertyName())
					{
						// Edited via the header asset selector instead
						ChildRow.Visibility(EVisibility::Collapsed);
					}
				}
			}
		}

	private:
		// Resolves the (common) base node desc's asset property name, or NAME_None if there's no asset-backed
		// type / the selection's types differ.
		FName GetAssetPropertyName() const
		{
			FName AssetPropertyName = NAME_None;
			bool bFirst = true;

			if (StructPropertyHandle.IsValid() && StructPropertyHandle->IsValidHandle())
			{
				StructPropertyHandle->EnumerateConstRawData([&AssetPropertyName, &bFirst](const void* RawData, const int32, const int32)
					{
						FName ThisName = NAME_None;
						if (const FInstancedStruct* InstancedStruct = static_cast<const FInstancedStruct*>(RawData))
						{
							if (const FUAFAnimNodeDesc* Desc = InstancedStruct->GetPtr<FUAFAnimNodeDesc>())
							{
								if (const IUAFAnimNodeDescHasAsset* HasAsset = Desc->GetInterface<IUAFAnimNodeDescHasAsset>())
								{
									ThisName = HasAsset->GetAssetPropertyName();
								}
							}
						}

						if (bFirst)
						{
							AssetPropertyName = ThisName;
							bFirst = false;
						}
						else if (AssetPropertyName != ThisName)
						{
							AssetPropertyName = NAME_None;
							return false;
						}
						return true;
					});
			}

			return AssetPropertyName;
		}

		TSharedPtr<IPropertyHandle> StructPropertyHandle;
	};

	static const TArray<TSoftObjectPtr<const UScriptStruct>>& GetBaseNodeAllowedStructs()
	{
		// Static to compute it only once
		static TArray<TSoftObjectPtr<const UScriptStruct>> CachedAllowedStructs;

		if (CachedAllowedStructs.IsEmpty())
		{
			for (TObjectIterator<UScriptStruct> StructIt; StructIt; ++StructIt)
			{
				if (*StructIt != FUAFAnimNodeDesc::StaticStruct() && StructIt->IsChildOf<FUAFAnimNodeDesc>())
				{
					uint32 NumChildren = 0;

					for (const FProperty* Property = StructIt->PropertyLink; Property != nullptr; Property = Property->PropertyLinkNext)
					{
						if (Property->GetCPPType() == TEXT("FInstancedStruct") && Property->GetMetaData(TEXT("BaseStruct")) == TEXT("/Script/UAFAnimNode.UAFAnimNodeDesc"))
						{
							NumChildren++;
						}
					}

					if (NumChildren != 1)
					{
						CachedAllowedStructs.Add(*StructIt);
					}
				}
			}
		}

		return CachedAllowedStructs;
	}

	void FUAFAnimNodeDescExDetails::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
	{
		CachedUtils = StructCustomizationUtils.GetPropertyUtilities();
		DataListHandle = InStructPropertyHandle;

		InStructPropertyHandle->SetOnChildPropertyValueChanged(FSimpleDelegate::CreateRaw(this, &FUAFAnimNodeDescExDetails::OnNodeDataChanged));

		TSharedPtr<IPropertyHandle> BaseNodeHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FUAFAnimNodeDescEx, BaseNode));

		// Filter dropped/selected assets to those that can legally be referenced from the owning asset
		FAssetReferenceFilterContext AssetReferenceFilterContext;
		TArray<UObject*> OuterObjects;
		InStructPropertyHandle->GetOuterObjects(OuterObjects);
		AssetReferenceFilterContext.AddReferencingAssets(OuterObjects);
		TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter = GEditor ? GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext) : nullptr;

		// The struct's own header row hosts the base node UI:
		//  - name side: the FUAFAnimNodeDescEx property name plus the base-node-type dropdown (sharing the space)
		//  - value side: the asset selector (shown only for node types backed by an asset)
		// Selecting an asset (or dragging/pasting one onto the row) swaps the node type to match the asset's factory.
		HeaderRow
			.NameContent()
			.HAlign(HAlign_Fill)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				[
					InStructPropertyHandle->CreatePropertyNameWidget()
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				[
					// Combo button for selecting node type
					SNew(SComboButton)
						.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
						.HasDownArrow(false)
						.OnGetMenuContent(this, &FUAFAnimNodeDescExDetails::MakeBaseNodeTypeMenu)
						.ToolTipText(LOCTEXT("BaseNodeTypeTooltip", "Select the base node type"))
						.ButtonContent()
						[
							SNew(SImage)
								.Image(this, &FUAFAnimNodeDescExDetails::GetBaseNodeTypeIcon)
								.ColorAndOpacity(FSlateColor::UseForeground())
						]
				]
			]
			.ValueContent()
			.HAlign(HAlign_Fill)
			[
				// Drop target for Value side, so assets can be dropped when the asset picker is not showna (multiple value, or node type name mode)
				SNew(SDropTarget)
					.OnAllowDrop_Lambda([this](TSharedPtr<FDragDropOperation> DragDropOperation)
						{
							return OnAllowBaseNodeAssetDrop(DragDropOperation);
						})
					.OnDropped_Lambda([this](const FGeometry& Geometry, const FDragDropEvent& DragDropEvent)
						{
							return OnBaseNodeAssetDropped(Geometry, DragDropEvent);
						})
					[
						SNew(SWidgetSwitcher)
							.WidgetIndex(this, &FUAFAnimNodeDescExDetails::GetBaseNodeValueWidgetIndex)
							// Slot 0: asset picker
							+ SWidgetSwitcher::Slot()
							[
								SNew(SContextMenuWrapper)
									.OnGetContextMenu(this, &FUAFAnimNodeDescExDetails::MakeBaseNodeAssetContextMenu)
									[
										SNew(SObjectPropertyEntryBox)
											.AllowedClass(UObject::StaticClass())
											.AllowClear(true)
											.DisplayThumbnail(true)
											.DisplayCompactSize(false)
											.ThumbnailPool(StructCustomizationUtils.GetThumbnailPool())
											.OnShouldFilterAsset_Lambda([AssetReferenceFilter](const FAssetData& AssetData)
												{
													// Filter out assets that can't be referenced (e.g. unrelated game feature plugins)
													if (AssetReferenceFilter.IsValid() && !AssetReferenceFilter->PassesFilter(AssetData))
													{
														return true;
													}

													// Only allow assets that have a registered anim node factory
													const UClass* AssetClass = AssetData.GetClass();
													return AssetClass == nullptr || !FUAFAnimNodeDataFactory::IsAssetRegistered(AssetClass);
												})
											.ObjectPath(this, &FUAFAnimNodeDescExDetails::GetBaseNodeAssetPath)
											.OnObjectChanged(this, &FUAFAnimNodeDescExDetails::OnBaseNodeAssetSelected)
									]
							]
							// Slot 1: multiple (differing) values
							+ SWidgetSwitcher::Slot()
							[
								SNew(STextBlock)
									.Text(NSLOCTEXT("PropertyEditor", "MultipleValues", "Multiple Values"))
									.Font(StructCustomizationUtils.GetRegularFont())
							]
							// Slot 2: node type display name
							+ SWidgetSwitcher::Slot()
							[
								SNew(STextBlock)
									.Text(this, &FUAFAnimNodeDescExDetails::GetBaseNodeTypeDisplayName)
									.Font(StructCustomizationUtils.GetRegularFont())
							]
					]
			];
	}

	void FUAFAnimNodeDescExDetails::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
	{
		check(InStructPropertyHandle->IsValidHandle());

		// Instanced structs don't have properties/children so we can't navigate them too well
		// Easier to have an editor only base node and a modifier array
		// From those, we can bake an instanced struct tree on demand
		// Base node should be constrained to those without children (e.g. sequence player)
		// Modifier array should be constrained to nodes with a single child (e.g. scale play rate)

		TSharedPtr<IPropertyHandle> BakedNodeHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FUAFAnimNodeDescEx, BakedNode));
		TSharedPtr<IPropertyHandle> BaseNodeHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FUAFAnimNodeDescEx, BaseNode));
		TSharedPtr<IPropertyHandle> ModifierNodesHandle = InStructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FUAFAnimNodeDescEx, ModifierNodes));

		// The baked result
		StructBuilder.AddProperty(BakedNodeHandle.ToSharedRef());

		// Display Base Node's inner properties as children of this struct (hiding the asset property, which is
		// edited via the header-row asset selector). Base Node type selection is handled in the Header row by a
		// Type selector or Asset Selector.
		{
			TSharedRef<FBaseNodeDataDetails> BaseNodeDataDetails = MakeShared<FBaseNodeDataDetails>(BaseNodeHandle);
			StructBuilder.AddCustomBuilder(BaseNodeDataDetails);
		}

		// Modifiers are also added directly as children of this struct
		{
			ModifierController = MakeShared<FModifierListController>(
				ModifierNodesHandle.ToSharedRef(),
				CachedUtils,
				FSimpleDelegate::CreateSP(this, &FUAFAnimNodeDescExDetails::OnNodeDataChanged));

			const int32 NumModifiers = ModifierController->GetNumModifiers();
			for (int32 Index = 0; Index < NumModifiers; ++Index)
			{
				TSharedRef<FModifierNodeDetails> ModifierDetails = MakeShared<FModifierNodeDetails>(
					ModifierController->GetElementHandle(Index), ModifierController, Index);
				StructBuilder.AddCustomBuilder(ModifierDetails);
			}

			// "Add Modifier" button after the modifier list. Paste Appends pasted modifier
			TWeakPtr<FModifierListController> ControllerWeak = ModifierController;
			StructBuilder.AddCustomRow(LOCTEXT("AddModifier", "Add Modifier"))
				// The row only shows Copy/Paste menu entries when BOTH actions are bound, so bind a disabled Copy
				.CopyAction(FUIAction(
					FExecuteAction::CreateLambda([]() {}),
					FCanExecuteAction::CreateLambda([]() { return false; })))
				.PasteAction(FUIAction(
					FExecuteAction::CreateLambda([ControllerWeak]()
						{
							if (TSharedPtr<FModifierListController> Controller = ControllerWeak.Pin())
							{
								Controller->PasteModifier(INDEX_NONE); // append
							}
						}),
					FCanExecuteAction::CreateLambda([ControllerWeak]()
						{
							TSharedPtr<FModifierListController> Controller = ControllerWeak.Pin();
							return Controller.IsValid() && Controller->CanPasteModifier();
						})))
				.NameContent()
				.HAlign(HAlign_Left)
				[
					ModifierController->MakeAddModifierButton()
				];
		}
	}

	void FUAFAnimNodeDescExDetails::OnNodeDataChanged()
	{
		check(DataListHandle);

		FScopedTransaction ScopedTransaction(LOCTEXT("UAFRefreshNodeData", "Refresh Node Data"));
		DataListHandle->NotifyPreChange();
		DataListHandle->EnumerateRawData([](void* RawData, const int32 DataIndex, const int32 NumDatas)
			{
				FUAFAnimNodeDescEx* DataList = static_cast<FUAFAnimNodeDescEx*>(RawData);
				DataList->Refresh();

				return true;
			});
		DataListHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		DataListHandle->NotifyFinishedChangingProperties();

	}

	bool FUAFAnimNodeDescExDetails::OnAllowBaseNodeAssetDrop(TSharedPtr<FDragDropOperation> DragDropOperation) const
	{
		if (DragDropOperation.IsValid())
		{
			if (DragDropOperation->IsOfType<FAssetDragDropOp>())
			{
				const TSharedPtr<FAssetDragDropOp> AssetOp = StaticCastSharedPtr<FAssetDragDropOp>(DragDropOperation);
				if (AssetOp->GetAssets().Num() == 1)
				{
					if (const UClass* AssetClass = AssetOp->GetAssets()[0].GetClass())
					{
						// Accept the drop if any dragged asset has a registered anim node factory.
						if (FUAFAnimNodeDataFactory::IsAssetRegistered(AssetClass))
						{
							return true;
						}
					}
				}
			}
		}

		return false;
	}

	FReply FUAFAnimNodeDescExDetails::OnBaseNodeAssetDropped(const FGeometry& Geometry, const FDragDropEvent& DragDropEvent)
	{
		if (const TSharedPtr<FAssetDragDropOp> AssetOp = DragDropEvent.GetOperationAs<FAssetDragDropOp>())
		{
			if (AssetOp->GetAssets().Num() == 1)
			{
				SetBaseNodeFromAsset(AssetOp->GetAssets()[0].GetAsset());
				return FReply::Handled();
			}
		}
		
		return FReply::Unhandled();
	}

	void FUAFAnimNodeDescExDetails::SetBaseNodeFromAsset(UObject* Asset)
	{
		check(DataListHandle);

		if (Asset && FUAFAnimNodeDataFactory::IsAssetRegistered(Asset->GetClass()))
		{
			FScopedTransaction ScopedTransaction(LOCTEXT("UAFSetBaseNodeFromAsset", "Set Base Node From Asset"));
			DataListHandle->NotifyPreChange();
			
			DataListHandle->EnumerateRawData([Asset](void* RawData, const int32 DataIndex, const int32 NumDatas)
				{
					FUAFAnimNodeDescEx* DataList = static_cast<FUAFAnimNodeDescEx*>(RawData);
					DataList->SetBase(FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectWithSettings(Asset, DataList->GetBase()));
					return true;
				});
			
			DataListHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
			DataListHandle->NotifyFinishedChangingProperties();

			// refresh details panel after changing the base node desc struct
			if (CachedUtils.IsValid())
			{
				CachedUtils->RequestForceRefresh();
			}
		}
	}

	bool FUAFAnimNodeDescExDetails::GetCommonBaseNodeAssetPath(FString& OutCommonPath) const
	{
		OutCommonPath.Reset();

		if (!DataListHandle.IsValid() || !DataListHandle->IsValidHandle())
		{
			return true;
		}

		bool bFirst = true;
		bool bUniform = true;

		DataListHandle->EnumerateConstRawData([&OutCommonPath, &bFirst, &bUniform](const void* RawData, const int32 DataIndex, const int32 NumDatas)
			{
				if  (const FUAFAnimNodeDescEx* DataList = static_cast<const FUAFAnimNodeDescEx*>(RawData))
				{
					FString ThisPath;
					if (const FUAFAnimNodeDesc* BaseDesc = DataList->GetBase().GetPtr())
					{
						if (const IUAFAnimNodeDescHasAsset* HasAsset = BaseDesc->GetInterface<IUAFAnimNodeDescHasAsset>())
						{
							if (const UObject* Asset = HasAsset->GetAsset())
							{
								ThisPath = Asset->GetPathName();
							}
						}
					}

					if (bFirst)
					{
						OutCommonPath = ThisPath;
						bFirst = false;
					}
					else if (OutCommonPath != ThisPath)
					{
						bUniform = false;
						OutCommonPath.Reset();
						return false; // values differ; no need to keep enumerating
					}
				}

				return true;
			});

		return bUniform;
	}

	FString FUAFAnimNodeDescExDetails::GetBaseNodeAssetPath() const
	{
		FString CommonPath;
		GetCommonBaseNodeAssetPath(CommonPath);
		return CommonPath;
	}

	int32 FUAFAnimNodeDescExDetails::GetBaseNodeValueWidgetIndex() const
	{
		// figure out which widget to show (Multiple Values, Asset Picker, or Struct Type Name)
		
		bool bValuesDiffer = false;
		const UScriptStruct* Type = nullptr;
		const UObject* Asset = nullptr;
		bool bFirst = true;
		bool bHasAsset = false;
		
		if (DataListHandle.IsValid() && DataListHandle->IsValidHandle())
		{
			DataListHandle->EnumerateConstRawData([&bFirst, &Type, &bValuesDiffer, &bHasAsset, &Asset](const void* RawData, const int32, const int32)
				{
					if (const FUAFAnimNodeDescEx* DataList = static_cast<const FUAFAnimNodeDescEx*>(RawData))
					{
						if (bFirst)
						{
							Type = DataList->GetBase().GetScriptStruct();
							bFirst = false;
							
							if (const FUAFAnimNodeDesc* BaseDesc = DataList->GetBase().GetPtr())
							{
								if (const IUAFAnimNodeDescHasAsset* HasAsset = BaseDesc->GetInterface<IUAFAnimNodeDescHasAsset>())
								{
									bHasAsset = true;
									Asset = HasAsset->GetAsset();
								}
							}
						}
						else
						{
							if (Type != DataList->GetBase().GetScriptStruct())
							{
								bValuesDiffer = true;
								return false;
							}
							
							if (const FUAFAnimNodeDesc* BaseDesc = DataList->GetBase().GetPtr())
							{
								if (const IUAFAnimNodeDescHasAsset* HasAsset = BaseDesc->GetInterface<IUAFAnimNodeDescHasAsset>())
								{
									if (!bHasAsset || Asset!= HasAsset->GetAsset())
									{
										bValuesDiffer = true;
										return false;
									}
								}
							}				
						}
					}
					return true;
				});
		}

		if (bValuesDiffer)
		{
			// in multi-select, show "Multiple Values" if different assets or types of nodes are set
			return MultipleValuesWidgetIndex;
		}
		if (bHasAsset || Type == nullptr)
		{
			// display asset picker when no node type is set, or an asset based node is set
			return AssetPickerWidgetIndex;
		}
		// in all other cases (non asset based types) show the type name 
		return TypeNameWidgetIndex;
	}

	FText FUAFAnimNodeDescExDetails::GetBaseNodeTypeDisplayName() const
	{
		const UScriptStruct* CommonStruct = nullptr;
		bool bFirst = true;
		bool bUniform = true;

		if (DataListHandle.IsValid() && DataListHandle->IsValidHandle())
		{
			DataListHandle->EnumerateConstRawData([&CommonStruct, &bFirst, &bUniform](const void* RawData, const int32, const int32)
				{
					if (const FUAFAnimNodeDescEx* DataList = static_cast<const FUAFAnimNodeDescEx*>(RawData))
					{
						const UScriptStruct* StructType = DataList->GetBase().GetScriptStruct();
						if (bFirst)
						{
							CommonStruct = StructType;
							bFirst = false;
						}
						else if (CommonStruct != StructType)
						{
							bUniform = false;
							return false;
						}
					}
					return true;
				});
		}

		return (bUniform && CommonStruct) ? CommonStruct->GetDisplayNameText() : FText::GetEmpty();
	}

	void FUAFAnimNodeDescExDetails::OnBaseNodeAssetSelected(const FAssetData& AssetData)
	{
		if (UObject* Asset = AssetData.GetAsset())
		{
			// Ignore selections that don't map to a registered factory (the picker already filters these out)
			if (Asset->GetClass() != nullptr && FUAFAnimNodeDataFactory::IsAssetRegistered(Asset->GetClass()))
			{
				SetBaseNodeFromAsset(Asset);
			}
		}
		else
		{
			// The asset was cleared (set to None) - clear the base node desc entirely
			check(DataListHandle);

			FScopedTransaction Transaction(LOCTEXT("UAFClearBaseNode", "Clear Base Node"));
			DataListHandle->NotifyPreChange();
			DataListHandle->EnumerateRawData([](void* RawData, const int32, const int32)
				{
					FUAFAnimNodeDescEx* DataList = static_cast<FUAFAnimNodeDescEx*>(RawData);
					if (DataList != nullptr)
					{
						DataList->ResetBase();
					}
					return true;
				});
			DataListHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
			DataListHandle->NotifyFinishedChangingProperties();

			// The base node type changed (now empty), so rebuild the panel
			if (CachedUtils.IsValid())
			{
				CachedUtils->RequestForceRefresh();
			}
		}
	}

	namespace
	{
		// Resolves an asset from clipboard text if it's Class has a registered NodeDesc factory
		UObject* ResolveRegisteredAssetFromClipboard()
		{
			FString ClipboardText;
			FPlatformApplicationMisc::ClipboardPaste(ClipboardText);
			ClipboardText.TrimStartAndEndInline();

			if (ClipboardText.IsEmpty())
			{
				return nullptr;
			}

			// Accept both raw object paths ("/Game/Foo.Foo") and export-text references ("Class'/Game/Foo.Foo'")
			const FString ObjectPath = FPackageName::ExportTextPathToObjectPath(ClipboardText);
			const FSoftObjectPath SoftObjectPath(ObjectPath);
			if (!SoftObjectPath.IsAsset())
			{
				return nullptr;
			}

			UObject* Asset = SoftObjectPath.TryLoad();
			if (Asset == nullptr || Asset->GetClass() == nullptr || !FUAFAnimNodeDataFactory::IsAssetRegistered(Asset->GetClass()))
			{
				return nullptr;
			}

			return Asset;
		}
	}

	bool FUAFAnimNodeDescExDetails::CanCopyBaseNodeAsset() const
	{
		// Copy is available when the selection shares a single, non-empty base node asset
		FString CommonPath;
		return GetCommonBaseNodeAssetPath(CommonPath) && !CommonPath.IsEmpty();
	}

	void FUAFAnimNodeDescExDetails::OnCopyBaseNodeAsset() const
	{
		FString CommonPath;
		if (!GetCommonBaseNodeAssetPath(CommonPath) || CommonPath.IsEmpty())
		{
			return;
		}

		// Write a paste-compatible export-text reference
		FString ClipboardText = CommonPath;
		if (const UObject* Asset = FSoftObjectPath(CommonPath).ResolveObject())
		{
			ClipboardText = FString::Printf(TEXT("%s'%s'"), *Asset->GetClass()->GetName(), *CommonPath);
		}

		FPlatformApplicationMisc::ClipboardCopy(*ClipboardText);
	}

	bool FUAFAnimNodeDescExDetails::CanPasteBaseNodeAsset() const
	{
		return ResolveRegisteredAssetFromClipboard() != nullptr;
	}

	void FUAFAnimNodeDescExDetails::OnPasteBaseNodeAsset()
	{
		// Pasting an asset behaves the same as dropping one: build the base node from the asset's factory,
		// retaining existing settings when the type is unchanged.
		if (UObject* Asset = ResolveRegisteredAssetFromClipboard())
		{
			SetBaseNodeFromAsset(Asset);
		}
	}

	TSharedRef<SWidget> FUAFAnimNodeDescExDetails::MakeBaseNodeAssetContextMenu()
	{
		// Asset-only Copy/Paste menu for the asset selector (distinct from the row's whole-struct copy/paste).
		FMenuBuilder MenuBuilder(/*bCloseAfterSelection*/ true, /*CommandList*/ nullptr);

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("BaseNodeAssetSection", "Asset"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("CopyAsset", "Copy"),
				LOCTEXT("CopyAssetTooltip", "Copy the base node's asset reference"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
				FUIAction(
					FExecuteAction::CreateSP(this, &FUAFAnimNodeDescExDetails::OnCopyBaseNodeAsset),
					FCanExecuteAction::CreateSP(this, &FUAFAnimNodeDescExDetails::CanCopyBaseNodeAsset)));

			MenuBuilder.AddMenuEntry(
				LOCTEXT("PasteAsset", "Paste"),
				LOCTEXT("PasteAssetTooltip", "Replace the base node from the asset reference on the clipboard"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Paste"),
				FUIAction(
					FExecuteAction::CreateSP(this, &FUAFAnimNodeDescExDetails::OnPasteBaseNodeAsset),
					FCanExecuteAction::CreateSP(this, &FUAFAnimNodeDescExDetails::CanPasteBaseNodeAsset)));
		}
		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	TSharedRef<SWidget> FUAFAnimNodeDescExDetails::MakeBaseNodeTypeMenu()
	{
		TSharedRef<FInstancedStructFilter> StructFilter = MakeShared<FInstancedStructFilter>();
		StructFilter->BaseStruct = FUAFAnimNodeDesc::StaticStruct();
		StructFilter->bAllowUserDefinedStructs = false;
		StructFilter->bAllowBaseStruct = false;
		StructFilter->bAllowChildStructs = true;
		StructFilter->AllowedStructs = GetBaseNodeAllowedStructs();

		if (GEditor && DataListHandle.IsValid())
		{
			FAssetReferenceFilterContext AssetReferenceFilterContext;
			TArray<UObject*> OuterObjects;
			DataListHandle->GetOuterObjects(OuterObjects);
			AssetReferenceFilterContext.AddReferencingAssets(OuterObjects);
			StructFilter->AssetReferenceFilter = GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext);
		}

		FStructViewerInitializationOptions Options;
		Options.bShowNoneOption = false;
		Options.StructFilter = StructFilter;
		Options.NameTypeToDisplay = EStructViewerNameTypeToDisplay::DisplayName;
		Options.DisplayMode = EStructViewerDisplayMode::ListView;
		Options.bAllowViewOptions = false;

		FOnStructPicked OnPicked = FOnStructPicked::CreateSP(this, &FUAFAnimNodeDescExDetails::OnBaseNodeTypePicked);

		return SNew(SBox)
			.WidthOverride(280.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.MaxHeight(500.0f)
				[
					FModuleManager::LoadModuleChecked<FStructViewerModule>("StructViewer").CreateStructViewer(Options, OnPicked)
				]
			];
	}

	void FUAFAnimNodeDescExDetails::OnBaseNodeTypePicked(const UScriptStruct* InStruct)
	{
		FSlateApplication::Get().DismissAllMenus();

		check(DataListHandle);

		FScopedTransaction Transaction(LOCTEXT("UAFSetBaseNodeType", "Set Base Node Type"));
		DataListHandle->NotifyPreChange();
		DataListHandle->EnumerateRawData([InStruct](void* RawData, const int32, const int32)
			{
				FUAFAnimNodeDescEx* DataList = static_cast<FUAFAnimNodeDescEx*>(RawData);

				// Changing the type discards the previous base node's settings (it's a different struct).
				TInstancedStruct<FUAFAnimNodeDesc> NewBase;
				if (InStruct != nullptr)
				{
					NewBase.InitializeAsScriptStruct(InStruct);
				}
				DataList->SetBase(NewBase);

				return true;
			});
		DataListHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		DataListHandle->NotifyFinishedChangingProperties();

		// The base node is now a different struct type, so rebuild the panel to show its properties
		if (CachedUtils.IsValid())
		{
			CachedUtils->RequestForceRefresh();
		}
	}

	const FSlateBrush* FUAFAnimNodeDescExDetails::GetBaseNodeTypeIcon() const
	{
		const UScriptStruct* CommonStruct = nullptr;
		bool bFirst = true;
		bool bUniform = true;

		if (DataListHandle.IsValid() && DataListHandle->IsValidHandle())
		{
			DataListHandle->EnumerateConstRawData([&CommonStruct, &bFirst, &bUniform](const void* RawData, const int32, const int32)
				{
					if (const FUAFAnimNodeDescEx* DataList = static_cast<const FUAFAnimNodeDescEx*>(RawData))
					{
						const UScriptStruct* StructType = DataList->GetBase().GetScriptStruct();
						if (bFirst)
						{
							CommonStruct = StructType;
							bFirst = false;
						}
						else if (CommonStruct != StructType)
						{
							bUniform = false;
							return false;
						}
					}
					return true;
				});
		}

		const UStruct* StructForIcon = (bUniform && CommonStruct) ? static_cast<const UStruct*>(CommonStruct) : UStruct::StaticClass();
		return FSlateIconFinder::FindIconBrushForClass(StructForIcon, "ClassIcon.Object");
	}
}

#undef LOCTEXT_NAMESPACE
