// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeDescExDetails.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetThumbnail.h"
#include "ContentBrowserModule.h"
#include "DetailWidgetRow.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "InstancedStructDetails.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "MRUFavoritesList.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "SDropTarget.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/StyleDefaults.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Textures/SlateIcon.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierListController.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAFAnimNodeDescFactory.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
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
				// Hidden marks the non-instantiable bases, FUAFAnimNodeDesc itself among them.
				if (StructIt->IsChildOf<FUAFAnimNodeDesc>() && !StructIt->HasMetaData(TEXT("Hidden")))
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

	// Does this FUAFAnimNodeDesc implement IUAFAnimNodeDescHasAsset
	static bool IsAssetBackedNodeType(const UScriptStruct* StructType)
	{
		if (StructType == nullptr || !StructType->IsChildOf(FUAFAnimNodeDesc::StaticStruct()))
		{
			return false;
		}
		
		FInstancedStruct Temp;
		Temp.InitializeAs(StructType);
		return Temp.Get<FUAFAnimNodeDesc>().GetInterface<IUAFAnimNodeDescHasAsset>() != nullptr;
	}

	// A quick-filter button shown above the asset picker
	struct FAssetFilterButtonInfo
	{
		const UClass* AssetClass = nullptr;
		FText Label;
	};

	// Builds a list of asset-type quick-filter buttons info, in display order.
	// we could move these to be registered externally, but for now, hard coded types (which will be hidden if the associated plugin isn't loaded)
	static TArray<FAssetFilterButtonInfo> GetBaseNodeAssetTypeButtons()
	{
		const TPair<FName, FText> FilterButtonTypes[] =
		{
			{ TEXT("AnimSequence"),        LOCTEXT("FilterAnimSequence", "Anim Sequence") },
			{ TEXT("BlendSpace"),          LOCTEXT("FilterBlendSpace", "Blend Space") },
			{ TEXT("AnimNextStateTree"),   LOCTEXT("FilterStateTree", "State Tree") },
			{ TEXT("UAFLayerStack"),       LOCTEXT("FilterLayerStack", "Layer Stack") },
			{ TEXT("UAFAnimChooserTable"), LOCTEXT("FilterChooserTable", "Chooser Table") },
			{ TEXT("ProxyAsset"),          LOCTEXT("FilterProxyAsset", "Proxy Asset") },
		};

		TMap<FName, const UClass*> RegisteredByName;
		for (const UClass* Class : FUAFAnimNodeDataFactory::GetRegisteredObjectClasses())
		{
			if (Class != nullptr)
			{
				RegisteredByName.Add(Class->GetFName(), Class);
			}
		}

		TArray<FAssetFilterButtonInfo> Buttons;
		for (const TPair<FName, FText>& DesiredType : FilterButtonTypes)
		{
			if (const UClass* const* Found = RegisteredByName.Find(DesiredType.Key))
			{
				Buttons.Add({ *Found, DesiredType.Value });
			}
		}
		return Buttons;
	}

	FUAFAnimNodeDescExDetails::FUAFAnimNodeDescExDetails(const TWeakPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditorWeak)
		: WeakWorkspaceEditor(InWorkspaceEditorWeak)
	{
	}
	
	void FUAFAnimNodeDescExDetails::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
	{
		CachedUtils = StructCustomizationUtils.GetPropertyUtilities();
		DataListHandle = InStructPropertyHandle;

		InStructPropertyHandle->SetOnChildPropertyValueChanged(FSimpleDelegate::CreateRaw(this, &FUAFAnimNodeDescExDetails::OnNodeDataChanged));

		// Filter dropped/selected assets to those that can legally be referenced from the owning asset
		FAssetReferenceFilterContext AssetReferenceFilterContext;
		TArray<UObject*> OuterObjects;
		InStructPropertyHandle->GetOuterObjects(OuterObjects);
		AssetReferenceFilterContext.AddReferencingAssets(OuterObjects);
		AssetReferenceFilter = GEditor ? GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext) : nullptr;

		// Thumbnail for the currently-selected asset
		FAssetData CurrentAssetData;
		GetCommonBaseNodeAssetData(CurrentAssetData);
		BaseNodeThumbnail = MakeShared<FAssetThumbnail>(CurrentAssetData, 46, 46, StructCustomizationUtils.GetThumbnailPool());

		// The struct's own header row hosts the base node UI:
		//  - name side: just the FUAFAnimNodeDescEx property name
		//  - value side: a single selector dropdown that lists registered assets and, under an "Other Nodes" submenu,
		//    the node types that aren't backed by an asset
		// Selecting an asset (or dragging/pasting one onto the row) swaps the node type to match the asset's factory.
		HeaderRow
			.NameContent()
			.HAlign(HAlign_Fill)
			[
				InStructPropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.HAlign(HAlign_Fill)
			[
				// Drop target so registered assets can be dragged directly onto the row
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
						// Right-click still offers asset Copy/Paste, matching the old asset selector
						SNew(SContextMenuWrapper)
							.OnGetContextMenu(this, &FUAFAnimNodeDescExDetails::MakeBaseNodeAssetContextMenu)
							[
								SNew(SHorizontalBox)
								
								// Left Side: Thumbnail, with double click to open
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(0.0f, 3.0f, 5.0f, 0.0f)
								[
									// Drop-shadowed tile with a rounded border overlay, matching the regular asset selector
									SNew(SBorder)
										.Visibility(EVisibility::SelfHitTestInvisible)
										.Padding(FMargin(0.0f, 0.0f, 4.0f, 4.0f))
										.BorderImage(FAppStyle::Get().GetBrush("PropertyEditor.AssetTileItem.DropShadow"))
										[
											SNew(SOverlay)
											+ SOverlay::Slot()
											.Padding(1.0f)
											[
												SAssignNew(BaseNodeThumbnailBorder, SBorder)
													.Padding(0.0f)
													.BorderImage(FStyleDefaults::GetNoBrush())
													.OnMouseDoubleClick(this, &FUAFAnimNodeDescExDetails::OnBaseNodeThumbnailDoubleClick)
													[
														SNew(SBox)
															.WidthOverride(46.0f)
															.HeightOverride(46.0f)
															[
																SNew(SWidgetSwitcher)
																	.WidgetIndex(this, &FUAFAnimNodeDescExDetails::GetBaseNodeThumbnailWidgetIndex)
																	// 0: asset thumbnail
																	+ SWidgetSwitcher::Slot()
																	[
																		BaseNodeThumbnail->MakeThumbnailWidget()
																	]
																	// 1: node desc struct icon (asset-less node types)
																	+ SWidgetSwitcher::Slot()
																	.HAlign(HAlign_Center)
																	.VAlign(VAlign_Center)
																	[
																		SNew(SImage)
																			.Image(this, &FUAFAnimNodeDescExDetails::GetBaseNodeStructIcon)
																	]
															]
													]
											]
											// Rounded border drawn on top of the thumbnail, brightening on hover
											+ SOverlay::Slot()
											[
												SNew(SImage)
													.Image(this, &FUAFAnimNodeDescExDetails::GetBaseNodeThumbnailBorder)
													.Visibility(EVisibility::SelfHitTestInvisible)
											]
										]
								]
								// Right side: Asset/Node selector dropdown on top, content browser buttons below
								+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								[
									SNew(SVerticalBox)
									+ SVerticalBox::Slot()
									.AutoHeight()
									.VAlign(VAlign_Center)
									[
										SNew(SComboButton)
											.OnGetMenuContent(this, &FUAFAnimNodeDescExDetails::MakeBaseNodeSelectorMenu)
											.ToolTipText(LOCTEXT("BaseNodeSelectorTooltip", "Select a base node asset, or Other Node type"))
											.ContentPadding(FMargin(0.0f, 0.0f))
											.ButtonContent()
											[
												SNew(STextBlock)
													.Text(this, &FUAFAnimNodeDescExDetails::GetBaseNodeButtonText)
													.Font(StructCustomizationUtils.GetRegularFont())
											]
									]
									+ SVerticalBox::Slot()
									.AutoHeight()
									.VAlign(VAlign_Center)
									.Padding(0.0f, 2.0f, 0.0f, 0.0f)
									[
										SNew(SHorizontalBox)
										// "Use Selected Asset from Content Browser"
										+ SHorizontalBox::Slot()
										.AutoWidth()
										.VAlign(VAlign_Center)
										.Padding(2.0f, 0.0f, 2.0f, 0.0f)
										[
											PropertyCustomizationHelpers::MakeUseSelectedButton(
												FSimpleDelegate::CreateSP(this, &FUAFAnimNodeDescExDetails::OnUseSelectedBaseNodeAsset),
												FText(),
												TAttribute<bool>::CreateSP(this, &FUAFAnimNodeDescExDetails::CanUseSelectedBaseNodeAsset))
										]
										// "Browse to Asset in Content Browser"
										+ SHorizontalBox::Slot()
										.AutoWidth()
										.VAlign(VAlign_Center)
										.Padding(2.0f, 0.0f, 2.0f, 0.0f)
										[
											PropertyCustomizationHelpers::MakeBrowseButton(
												FSimpleDelegate::CreateSP(this, &FUAFAnimNodeDescExDetails::OnBrowseToBaseNodeAsset),
												FText(),
												TAttribute<bool>::CreateSP(this, &FUAFAnimNodeDescExDetails::IsBaseNodeAssetSelected))
										]
									]
								]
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
			// in case the DataListHandle is invalid (can happen on details rebuilds)
			// return true, because there aren't "Multiple Values", which is what false return value means.
			return true;
		}

		bool bFirst = true;
		bool bAllAssetsIdentical = true;

		DataListHandle->EnumerateConstRawData([&OutCommonPath, &bFirst, &bAllAssetsIdentical](const void* RawData, const int32 DataIndex, const int32 NumDatas)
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
						bAllAssetsIdentical = false;
						OutCommonPath.Reset();
						return false; // values differ; no need to keep enumerating
					}
				}

				return true;
			});

		return bAllAssetsIdentical;
	}

	bool FUAFAnimNodeDescExDetails::GetCommonBaseNodeAssetData(FAssetData& OutAssetData) const
	{
		OutAssetData = FAssetData();

		if (!DataListHandle.IsValid() || !DataListHandle->IsValidHandle())
		{
			return true;
		}

		const UObject* CommonAsset = nullptr;
		bool bFirst = true;
		bool bUniform = true;

		DataListHandle->EnumerateConstRawData([&CommonAsset, &bFirst, &bUniform](const void* RawData, const int32, const int32)
			{
				const UObject* ThisAsset = nullptr;
				if (const FUAFAnimNodeDescEx* DataList = static_cast<const FUAFAnimNodeDescEx*>(RawData))
				{
					if (const FUAFAnimNodeDesc* BaseDesc = DataList->GetBase().GetPtr())
					{
						if (const IUAFAnimNodeDescHasAsset* HasAsset = BaseDesc->GetInterface<IUAFAnimNodeDescHasAsset>())
						{
							ThisAsset = HasAsset->GetAsset();
						}
					}
				}

				if (bFirst)
				{
					CommonAsset = ThisAsset;
					bFirst = false;
				}
				else if (CommonAsset != ThisAsset)
				{
					bUniform = false;
					CommonAsset = nullptr;
					return false; // values differ; no need to keep enumerating
				}
				return true;
			});

		if (bUniform && CommonAsset != nullptr)
		{
			OutAssetData = FAssetData(CommonAsset);
		}
		return bUniform;
	}

	bool FUAFAnimNodeDescExDetails::IsBaseNodeAssetSelected() const
	{
		FAssetData AssetData;
		return GetCommonBaseNodeAssetData(AssetData) && AssetData.IsValid();
	}

	const UScriptStruct* FUAFAnimNodeDescExDetails::GetUniformBaseNodeStruct() const
	{
		const UScriptStruct* CommonStruct = nullptr;
		bool bFirst = true;
		bool bUniform = true;

		if (DataListHandle.IsValid() && DataListHandle->IsValidHandle())
		{
			DataListHandle->EnumerateConstRawData([&CommonStruct, &bFirst, &bUniform](const void* RawData, const int32, const int32)
				{
					const UScriptStruct* StructType = nullptr;
					if (const FUAFAnimNodeDescEx* DataList = static_cast<const FUAFAnimNodeDescEx*>(RawData))
					{
						StructType = DataList->GetBase().GetScriptStruct();
					}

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
					return true;
				});
		}

		return bUniform ? CommonStruct : nullptr;
	}

	bool FUAFAnimNodeDescExDetails::IsNonAssetNodeSelected() const
	{
		const UScriptStruct* CommonStruct = GetUniformBaseNodeStruct();
		return CommonStruct != nullptr && !IsAssetBackedNodeType(CommonStruct);
	}

	int32 FUAFAnimNodeDescExDetails::GetBaseNodeThumbnailWidgetIndex() const
	{
		// 0: asset thumbnail (asset-backed node), 1: the node type's struct icon (asset-less / empty / mixed)
		return IsBaseNodeAssetSelected() ? 0 : 1;
	}

	const FSlateBrush* FUAFAnimNodeDescExDetails::GetBaseNodeStructIcon() const
	{
		const UScriptStruct* CommonStruct = GetUniformBaseNodeStruct();
		const UStruct* StructForIcon = (CommonStruct != nullptr) ? static_cast<const UStruct*>(CommonStruct) : UStruct::StaticClass();
		return FSlateIconFinder::FindIconBrushForClass(StructForIcon, "ClassIcon.Object");
	}

	const FSlateBrush* FUAFAnimNodeDescExDetails::GetBaseNodeThumbnailBorder() const
	{
		static const FName HoveredBorderName("PropertyEditor.AssetThumbnailBorderHovered");
		static const FName RegularBorderName("PropertyEditor.AssetThumbnailBorder");

		const bool bHovered = BaseNodeThumbnailBorder.IsValid() && BaseNodeThumbnailBorder->IsHovered();
		return FAppStyle::Get().GetBrush(bHovered ? HoveredBorderName : RegularBorderName);
	}

	FReply FUAFAnimNodeDescExDetails::OnBaseNodeThumbnailDoubleClick(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
	{
		FAssetData AssetData;
		if (GetCommonBaseNodeAssetData(AssetData) && AssetData.IsValid() && GEditor != nullptr)
		{
			if (UObject* Asset = AssetData.GetAsset())
			{
				// Prefer opening the asset as a document within the existing workspace editor if that workspace can open the type.
				if (const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = WeakWorkspaceEditor.Pin())
				{
					const UE::Workspace::IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::LoadModuleChecked<UE::Workspace::IWorkspaceEditorModule>("WorkspaceEditor");
					if (WorkspaceEditorModule.IsDocumentTypeRegisteredForObject(Asset))
					{
						WorkspaceEditor->OpenObjects({Asset});
						return FReply::Handled();
					}
				}
				
				// Otherwise, fall back to the default asset editor.
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Asset);
			}
		}
		return FReply::Handled();
	}

	bool FUAFAnimNodeDescExDetails::CanUseSelectedBaseNodeAsset() const
	{
		// Replacing the node with a content-browser selection doesn't apply to deliberately asset-less node types
		return !IsNonAssetNodeSelected();
	}

	void FUAFAnimNodeDescExDetails::OnUseSelectedBaseNodeAsset()
	{
		FEditorDelegates::LoadSelectedAssetsIfNeeded.Broadcast();

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		TArray<FAssetData> SelectedAssets;
		ContentBrowserModule.Get().GetSelectedAssets(SelectedAssets);

		for (const FAssetData& AssetData : SelectedAssets)
		{
			const UClass* AssetClass = AssetData.GetClass();
			if (AssetClass != nullptr && FUAFAnimNodeDataFactory::IsAssetRegistered(AssetClass))
			{
				SetBaseNodeFromAsset(AssetData.GetAsset());
				break;
			}
		}
	}

	void FUAFAnimNodeDescExDetails::OnBrowseToBaseNodeAsset()
	{
		FAssetData AssetData;
		if (GetCommonBaseNodeAssetData(AssetData) && AssetData.IsValid() && GEditor != nullptr)
		{
			GEditor->SyncBrowserToObjects(TArray<FAssetData>{ AssetData });
		}
	}

	FText FUAFAnimNodeDescExDetails::GetBaseNodeButtonText() const
	{
		// Resolve the uniformly-selected node type (null when nothing is set, mixed when the selection differs)
		const UScriptStruct* CommonStruct = nullptr;
		bool bFirst = true;
		bool bUniformType = true;

		if (DataListHandle.IsValid() && DataListHandle->IsValidHandle())
		{
			DataListHandle->EnumerateConstRawData([&CommonStruct, &bFirst, &bUniformType](const void* RawData, const int32, const int32)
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
							bUniformType = false;
							return false;
						}
					}
					return true;
				});
		}

		if (!bUniformType)
		{
			return NSLOCTEXT("PropertyEditor", "MultipleValues", "Multiple Values");
		}
		if (CommonStruct == nullptr)
		{
			return LOCTEXT("SelectBaseNode", "Select Node...");
		}

		// Same type across the selection: show the asset name when asset-backed (or "Multiple Values" if the assets
		// themselves differ), otherwise the type's display name.
		FAssetData AssetData;
		if (!GetCommonBaseNodeAssetData(AssetData))
		{
			return NSLOCTEXT("PropertyEditor", "MultipleValues", "Multiple Values");
		}
		if (AssetData.IsValid())
		{
			return FText::FromName(AssetData.AssetName);
		}
		return CommonStruct->GetDisplayNameText();
	}

	void FUAFAnimNodeDescExDetails::OnClearBaseNode()
	{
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

	void FUAFAnimNodeDescExDetails::OnBaseNodeAssetPicked(const FAssetData& AssetData)
	{
		// The picker lives in a menu; close it before the panel rebuilds
		FSlateApplication::Get().DismissAllMenus();

		// SetBaseNodeFromAsset ignores assets without a registered factory (the picker already filters these out)
		SetBaseNodeFromAsset(AssetData.GetAsset());
	}

	void FUAFAnimNodeDescExDetails::OnBaseNodeAssetEnterPressed(const TArray<FAssetData>& SelectedAssets)
	{
		if (SelectedAssets.Num() > 0)
		{
			OnBaseNodeAssetPicked(SelectedAssets[0]);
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

	TSharedRef<SWidget> FUAFAnimNodeDescExDetails::MakeBaseNodeSelectorMenu()
	{
		const bool bCloseAfterSelection = true;
		FMenuBuilder MenuBuilder(bCloseAfterSelection, /*CommandList*/ nullptr);

		// Node types that aren't backed by an asset are chosen from a submenu, keeping them out of the asset list below.
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("AnimNodesSection", "Anim Nodes"));
		{
			MenuBuilder.AddSubMenu(
				LOCTEXT("OtherNodes", "Other Nodes"),
				LOCTEXT("OtherNodesTooltip", "Select a base node type that is not backed by an asset"),
				FNewMenuDelegate::CreateSP(this, &FUAFAnimNodeDescExDetails::BuildOtherNodesSubMenu));
		}
		MenuBuilder.EndSection();

		// Copy/Paste/Clear of the current base node asset
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("CurrentAssetSection", "Current Asset"));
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

			MenuBuilder.AddMenuEntry(
				LOCTEXT("ClearBaseNodeEntry", "Clear"),
				LOCTEXT("ClearBaseNodeEntryTooltip", "Clear the base node"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Delete"),
				FUIAction(FExecuteAction::CreateSP(this, &FUAFAnimNodeDescExDetails::OnClearBaseNode)));
		}
		MenuBuilder.EndSection();

		// Asset-backed node types are picked by selecting their asset from the content browser
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("BrowseAssets", "Browse"));
		{
			MenuBuilder.AddWidget(MakeBaseNodeAssetPickerWidget(), FText::GetEmpty(), /*bNoIndent*/ true);
		}
		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	void FUAFAnimNodeDescExDetails::BuildOtherNodesSubMenu(FMenuBuilder& MenuBuilder)
	{
		for (const TSoftObjectPtr<const UScriptStruct>& StructPtr : GetBaseNodeAllowedStructs())
		{
			const UScriptStruct* StructType = StructPtr.Get();
			if (StructType == nullptr || IsAssetBackedNodeType(StructType))
			{
				continue; // asset-backed types are selected via the asset picker
			}

			if (StructType->HasMetaData(TEXT("Hidden")))
			{
				continue; // node types opted out of the selector via meta = (Hidden)
			}

			MenuBuilder.AddMenuEntry(
				StructType->GetDisplayNameText(),
				StructType->GetToolTipText(),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &FUAFAnimNodeDescExDetails::OnBaseNodeTypePicked, static_cast<const UScriptStruct*>(StructType))));
		}
	}

	TSharedRef<SWidget> FUAFAnimNodeDescExDetails::MakeBaseNodeAssetPickerWidget()
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));

		FAssetData CurrentAssetData;
		GetCommonBaseNodeAssetData(CurrentAssetData);

		const TSharedPtr<IAssetReferenceFilter> LocalReferenceFilter = AssetReferenceFilter;

		// The picker is rebuilt each time the dropdown opens; start with no asset-type quick filter applied
		ActiveAssetTypeFilter = nullptr;
		bRecentFilterActive = false;

		FAssetPickerConfig AssetPickerConfig;
		// No class filter (registered asset classes are arbitrary); narrow via OnShouldFilterAsset instead.
		// The asset-type buttons push a class filter at runtime through SetFilterDelegates.
		AssetPickerConfig.Filter.bRecursiveClasses = true;
		AssetPickerConfig.OnShouldFilterAsset = FOnShouldFilterAsset::CreateLambda([LocalReferenceFilter](const FAssetData& AssetData)
			{
				// Filter out assets that can't be referenced (e.g. unrelated game feature plugins)
				if (LocalReferenceFilter.IsValid() && !LocalReferenceFilter->PassesFilter(AssetData))
				{
					return true;
				}

				// Only allow assets that have a registered anim node factory
				const UClass* AssetClass = AssetData.GetClass();
				return AssetClass == nullptr || !FUAFAnimNodeDataFactory::IsAssetRegistered(AssetClass);
			});
		AssetPickerConfig.OnAssetSelected = FOnAssetSelected::CreateSP(this, &FUAFAnimNodeDescExDetails::OnBaseNodeAssetPicked);
		AssetPickerConfig.OnAssetEnterPressed = FOnAssetEnterPressed::CreateSP(this, &FUAFAnimNodeDescExDetails::OnBaseNodeAssetEnterPressed);
		AssetPickerConfig.InitialAssetViewType = EAssetViewType::List;
		AssetPickerConfig.InitialAssetSelection = CurrentAssetData;
		AssetPickerConfig.bAllowNullSelection = false; // clearing is handled by the explicit Clear entry
		AssetPickerConfig.bFocusSearchBoxWhenOpened = true;
		AssetPickerConfig.bAllowDragging = false;
		AssetPickerConfig.SaveSettingsName = TEXT("UAFBaseNodeAssetPicker");
		AssetPickerConfig.PropertyHandle = DataListHandle;
		// Lets the asset-type buttons replace the class filter after the picker is created
		AssetPickerConfig.SetFilterDelegates.Add(&SetBaseNodeAssetFilter);

		return SNew(SBox)
			.WidthOverride(300.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2.0f)
				[
					// Row of asset-type quick filters above the asset list
					MakeAssetTypeFilterBar()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
						.HeightOverride(300.0f)
						[
							ContentBrowserModule.Get().CreateAssetPicker(AssetPickerConfig)
						]
				]
			];
	}

	TSharedRef<SWidget> FUAFAnimNodeDescExDetails::MakeAssetTypeFilterBar()
	{
		TSharedRef<SHorizontalBox> FilterBar = SNew(SHorizontalBox);

		for (const FAssetFilterButtonInfo& Button : GetBaseNodeAssetTypeButtons())
		{
			const UClass* AssetClass = Button.AssetClass;
			FilterBar->AddSlot()
				.Padding(2.0)
				.AutoWidth()
				[
					SNew(SCheckBox)
						.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
						.Padding(FMargin(2.0f))
						.ToolTipText(Button.Label)
						.IsChecked_Lambda([this, AssetClass]()
							{
								return ActiveAssetTypeFilter.Get() == AssetClass ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							})
						.OnCheckStateChanged_Lambda([this, AssetClass](ECheckBoxState NewState)
							{
								OnAssetTypeFilterToggled(AssetClass, NewState);
							})
						[
							SNew(SBox)
								.WidthOverride(16.0f)
								.HeightOverride(16.0f)
								[
									SNew(SImage)
										.Image(FSlateIconFinder::FindIconBrushForClass(AssetClass))
								]
						]
				];
		}

		// Recent assets filter
		FilterBar->AddSlot()
			.Padding(2.0)
			.AutoWidth()
			[
				SNew(SCheckBox)
					.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
					.Padding(FMargin(2.0f))
					.ToolTipText(LOCTEXT("FilterRecent", "Recently accessed assets"))
					.IsChecked_Lambda([this]()
						{
							return bRecentFilterActive ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
						{
							OnRecentFilterToggled(NewState);
						})
					[
						SNew(SBox)
							.WidthOverride(16.0f)
							.HeightOverride(16.0f)
							[
								SNew(SImage)
									.Image(FAppStyle::GetBrush("Icons.Recent"))
							]
					]
			];

		return FilterBar;
	}

	void FUAFAnimNodeDescExDetails::OnAssetTypeFilterToggled(const UClass* AssetClass, ECheckBoxState NewState)
	{
		// Acts like a radio group: checking a type replaces any active one (including Recent), unchecking clears to all
		if (NewState == ECheckBoxState::Checked)
		{
			ActiveAssetTypeFilter = AssetClass;
			bRecentFilterActive = false;
		}
		else
		{
			ActiveAssetTypeFilter = nullptr;
		}
		ApplyBaseNodeAssetTypeFilter();
	}

	void FUAFAnimNodeDescExDetails::OnRecentFilterToggled(ECheckBoxState NewState)
	{
		// Part of the same radio group as the type buttons
		bRecentFilterActive = (NewState == ECheckBoxState::Checked);
		if (bRecentFilterActive)
		{
			ActiveAssetTypeFilter = nullptr;
		}
		ApplyBaseNodeAssetTypeFilter();
	}

	void FUAFAnimNodeDescExDetails::ApplyBaseNodeAssetTypeFilter()
	{
		// SetFilterDelegates replaces the picker's class filter; OnShouldFilterAsset (registered + referenceable) still
		// applies on top, so an empty filter still shows only valid base node assets.
		FARFilter Filter;
		Filter.bRecursiveClasses = true;

		if (bRecentFilterActive)
		{
			Filter.PackageNames = GetRecentAssetPackageNames();
			if (Filter.PackageNames.IsEmpty())
			{
				// No recent assets: restrict to a package that can't exist so the picker shows nothing rather than all
				Filter.PackageNames.Add(FName(TEXT("/UAFAnimNode/__NoRecentAssets__")));
			}
		}
		else if (const UClass* ActiveClass = ActiveAssetTypeFilter.Get())
		{
			Filter.ClassPaths.Add(ActiveClass->GetClassPathName());
		}

		SetBaseNodeAssetFilter.ExecuteIfBound(Filter);
	}

	TArray<FName> FUAFAnimNodeDescExDetails::GetRecentAssetPackageNames() const
	{
		// The UAF Browser's "Recent" section is backed by the editor's global recently-opened assets MRU list
		TArray<FName> PackageNames;
		if (GEditor != nullptr)
		{
			if (const UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
			{
				if (const FMainMRUFavoritesList* RecentList = AssetEditorSubsystem->GetRecentlyOpenedAssets())
				{
					const int32 NumItems = RecentList->GetNumItems();
					PackageNames.Reserve(NumItems);
					for (int32 Index = 0; Index < NumItems; ++Index)
					{
						PackageNames.Add(FName(*RecentList->GetMRUItem(Index)));
					}
				}
			}
		}
		return PackageNames;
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

}

#undef LOCTEXT_NAMESPACE
