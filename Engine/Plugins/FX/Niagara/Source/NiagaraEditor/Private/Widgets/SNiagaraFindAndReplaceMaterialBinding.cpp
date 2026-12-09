// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SNiagaraFindAndReplaceMaterialBinding.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "IContentBrowserSingleton.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraEditorStyle.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystem.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SNiagaraFindAndReplaceMaterialBinding"

namespace NiagaraFindAndReplaceMaterialBindingLocal
{
	static bool ParameterNameMatches(FName BindingName, const FString& Pattern, ENiagaraMaterialBindingMatchMode Mode)
	{
		if (Pattern.IsEmpty()) { return true; }
		const FString BindingStr = BindingName.ToString();
		switch (Mode)
		{
		case ENiagaraMaterialBindingMatchMode::Substring:
		{
			TArray<FString> Tokens;
			Pattern.ParseIntoArrayWS(Tokens);
			for (const FString& Token : Tokens)
			{
				if (!BindingStr.Contains(Token, ESearchCase::IgnoreCase))
				{
					return false;
				}
			}
			return true;
		}
		case ENiagaraMaterialBindingMatchMode::Wildcard:
			return BindingStr.MatchesWildcard(Pattern, ESearchCase::IgnoreCase);
		case ENiagaraMaterialBindingMatchMode::Exact:
		default:
			return BindingStr.Equals(Pattern, ESearchCase::IgnoreCase);
		}
	}

	// Drop candidate paths whose package isn't under one of the supplied roots. Empty roots = keep all.
	static void FilterPathsBySearchRoots(TArray<FSoftObjectPath>& Paths, const TArray<FString>& SearchRoots)
	{
		if (SearchRoots.IsEmpty())
		{
			return;
		}
		Paths.RemoveAll([&SearchRoots](const FSoftObjectPath& Path)
		{
			const FString PackageName = Path.GetLongPackageName();
			for (const FString& Root : SearchRoots)
			{
				if (PackageName == Root || PackageName.StartsWith(Root + TEXT("/")))
				{
					return false;
				}
			}
			return true;
		});
	}

	// True when the renderer material is the target itself or any UMaterialInstance ancestor chain leads to it.
	static bool MaterialMatchesTarget(const UMaterialInterface* RendererMaterial, const UMaterialInterface* Target)
	{
		if (RendererMaterial == nullptr || Target == nullptr)
		{
			return false;
		}

		const UMaterialInterface* Current = RendererMaterial;
		while (Current != nullptr)
		{
			if (Current == Target)
			{
				return true;
			}
			const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current);
			if (Instance == nullptr)
			{
				break;
			}
			Current = Instance->Parent;
		}
		return false;
	}

	// First material a renderer uses at asset time (GetUsedMaterials with no instance).
	static UMaterialInterface* GetRendererDirectMaterial(UNiagaraRendererProperties* Renderer)
	{
		if (Renderer == nullptr)
		{
			return nullptr;
		}

		TArray<UMaterialInterface*> Materials;
		Renderer->GetUsedMaterials(nullptr, Materials);
		for (UMaterialInterface* Material : Materials)
		{
			if (Material != nullptr)
			{
				return Material;
			}
		}
		return nullptr;
	}

	static void ScanRenderer(
		UObject* OwningAsset,
		UNiagaraEmitter* Emitter,
		UNiagaraRendererProperties* Renderer,
		const FNiagaraMaterialBindingScanCriteria& Criteria,
		TArray<FNiagaraMaterialBindingHit>& OutHits)
	{
		if (Renderer == nullptr)
		{
			return;
		}

		FNiagaraRendererMaterialParameters* Params = FNiagaraFindAndReplaceMaterialBinding::FindMaterialParametersStruct(Renderer);
		if (Params == nullptr || Params->Parameters.Num() == 0)
		{
			return;
		}

		UMaterialInterface* RendererMaterial = GetRendererDirectMaterial(Renderer);

		if (Criteria.TargetMaterial.IsValid() && !MaterialMatchesTarget(RendererMaterial, Criteria.TargetMaterial.Get()))
		{
			return;
		}

		for (int32 Index = 0; Index < Params->Parameters.Num(); ++Index)
		{
			const FNiagaraRendererMaterialParameter& Parameter = Params->Parameters[Index];
			if (!Parameter.Binding.IsBound() || !ParameterNameMatches(Parameter.MaterialParameterName, Criteria.OldParameterNamePattern, Criteria.MatchMode))
			{
				continue;
			}

			FNiagaraMaterialBindingHit Hit;
			Hit.OwningAsset = OwningAsset;
			Hit.Emitter = Emitter;
			Hit.Renderer = Renderer;
			Hit.BindingIndex = Index;
			Hit.MaterialParameterName = Parameter.MaterialParameterName;
			Hit.NiagaraVariable = Parameter.Binding.AliasedParameter;
			Hit.RendererMaterial = RendererMaterial;
			OutHits.Add(MoveTemp(Hit));
		}
	}

	static void ScanEmitter(
		UObject* OwningAsset,
		UNiagaraEmitter* Emitter,
		FVersionedNiagaraEmitterData* Data,
		const FNiagaraMaterialBindingScanCriteria& Criteria,
		TArray<FNiagaraMaterialBindingHit>& OutHits)
	{
		if (Emitter == nullptr || Data == nullptr)
		{
			return;
		}

		for (UNiagaraRendererProperties* Renderer : Data->GetRenderers())
		{
			ScanRenderer(OwningAsset, Emitter, Renderer, Criteria, OutHits);
		}
	}

	// Walk referencers out from TargetMaterial: material referencers extend the MIC chain, Niagara
	// referencers of the chain become scan candidates — avoids loading Niagara assets that don't touch it.
	static void CollectNiagaraReferencersOfMaterialChain(
		IAssetRegistry& AssetRegistry,
		const UMaterialInterface* TargetMaterial,
		bool bIncludeSystems,
		bool bIncludeEmitters,
		TArray<FSoftObjectPath>& OutPaths)
	{
		if (TargetMaterial == nullptr)
		{
			return;
		}
		const UPackage* TargetPackage = TargetMaterial->GetOutermost();
		if (TargetPackage == nullptr)
		{
			return;
		}

		TSet<FTopLevelAssetPath> MaterialClassPaths;
		AssetRegistry.GetDerivedClassNames({ UMaterialInterface::StaticClass()->GetClassPathName() }, {}, MaterialClassPaths);

		TArray<FTopLevelAssetPath> NiagaraBaseClasses;
		if (bIncludeSystems) { NiagaraBaseClasses.Add(UNiagaraSystem::StaticClass()->GetClassPathName()); }
		if (bIncludeEmitters) { NiagaraBaseClasses.Add(UNiagaraEmitter::StaticClass()->GetClassPathName()); }
		TSet<FTopLevelAssetPath> NiagaraClassPaths;
		if (!NiagaraBaseClasses.IsEmpty())
		{
			AssetRegistry.GetDerivedClassNames(NiagaraBaseClasses, {}, NiagaraClassPaths);
		}

		TSet<FName> VisitedMaterialPackages;
		TSet<FName> NiagaraPackages;
		TArray<FName> Queue;
		const FName StartPackage = TargetPackage->GetFName();
		Queue.Add(StartPackage);
		VisitedMaterialPackages.Add(StartPackage);

		while (!Queue.IsEmpty())
		{
			const FName PackageName = Queue.Pop(EAllowShrinking::No);
			TArray<FName> Referencers;
			AssetRegistry.GetReferencers(PackageName, Referencers);

			for (const FName ReferencerPackage : Referencers)
			{
				if (VisitedMaterialPackages.Contains(ReferencerPackage) || NiagaraPackages.Contains(ReferencerPackage))
				{
					continue;
				}

				TArray<FAssetData> Datas;
				AssetRegistry.GetAssetsByPackageName(ReferencerPackage, Datas);
				for (const FAssetData& Data : Datas)
				{
					if (MaterialClassPaths.Contains(Data.AssetClassPath))
					{
						bool bAlreadySeen = false;
						VisitedMaterialPackages.Add(ReferencerPackage, &bAlreadySeen);
						if (!bAlreadySeen)
						{
							Queue.Add(ReferencerPackage);
						}
					}
					else if (NiagaraClassPaths.Contains(Data.AssetClassPath))
					{
						NiagaraPackages.Add(ReferencerPackage);
					}
				}
			}
		}

		for (const FName NiagaraPackage : NiagaraPackages)
		{
			TArray<FAssetData> Datas;
			AssetRegistry.GetAssetsByPackageName(NiagaraPackage, Datas);
			for (const FAssetData& Data : Datas)
			{
				if (NiagaraClassPaths.Contains(Data.AssetClassPath))
				{
					OutPaths.Add(Data.GetSoftObjectPath());
				}
			}
		}
	}
}

FNiagaraRendererMaterialParameters* FNiagaraFindAndReplaceMaterialBinding::FindMaterialParametersStruct(UNiagaraRendererProperties* Renderer)
{
	if (Renderer == nullptr)
	{
		return nullptr;
	}

	for (TFieldIterator<FStructProperty> It(Renderer->GetClass()); It; ++It)
	{
		FStructProperty* StructProp = *It;
		if (StructProp->Struct == FNiagaraRendererMaterialParameters::StaticStruct())
		{
			return StructProp->ContainerPtrToValuePtr<FNiagaraRendererMaterialParameters>(Renderer);
		}
	}
	return nullptr;
}

TArray<FSoftObjectPath> FNiagaraFindAndReplaceMaterialBinding::CollectAssetPathsToScan(const FNiagaraMaterialBindingScanCriteria& Criteria)
{
	TArray<FSoftObjectPath> Paths;

	if (!Criteria.bIncludeSystems && !Criteria.bIncludeEmitters)
	{
		return Paths;
	}

	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
	AssetRegistry.WaitForCompletion();

	// Targeted: walk the material-referencer graph so we only load Niagara assets that touch the chain.
	if (const UMaterialInterface* TargetMaterial = Criteria.TargetMaterial.Get())
	{
		NiagaraFindAndReplaceMaterialBindingLocal::CollectNiagaraReferencersOfMaterialChain(AssetRegistry, TargetMaterial, Criteria.bIncludeSystems, Criteria.bIncludeEmitters, Paths);
	}
	else
	{
		// Untargeted: the whole Niagara asset set is the candidate set.
		TArray<FAssetData> AssetDatas;
		if (Criteria.bIncludeSystems)
		{
			AssetRegistry.GetAssetsByClass(UNiagaraSystem::StaticClass()->GetClassPathName(), AssetDatas);
		}
		if (Criteria.bIncludeEmitters)
		{
			AssetRegistry.GetAssetsByClass(UNiagaraEmitter::StaticClass()->GetClassPathName(), AssetDatas);
		}
		Paths.Reserve(AssetDatas.Num());
		for (const FAssetData& Data : AssetDatas)
		{
			Paths.Add(Data.GetSoftObjectPath());
		}
	}

	NiagaraFindAndReplaceMaterialBindingLocal::FilterPathsBySearchRoots(Paths, Criteria.SearchPaths);
	return Paths;
}

void FNiagaraFindAndReplaceMaterialBinding::ScanLoadedAsset(UObject* Asset, const FNiagaraMaterialBindingScanCriteria& Criteria, TArray<FNiagaraMaterialBindingHit>& OutHits)
{
	if (Asset == nullptr)
	{
		return;
	}

	if (UNiagaraSystem* System = Cast<UNiagaraSystem>(Asset))
	{
		for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
		{
			const FVersionedNiagaraEmitter VersionedEmitter = Handle.GetInstance();
			NiagaraFindAndReplaceMaterialBindingLocal::ScanEmitter(System, VersionedEmitter.Emitter, VersionedEmitter.GetEmitterData(), Criteria, OutHits);
		}
	}
	else if (UNiagaraEmitter* Emitter = Cast<UNiagaraEmitter>(Asset))
	{
		NiagaraFindAndReplaceMaterialBindingLocal::ScanEmitter(Emitter, Emitter, Emitter->GetEmitterData(FGuid()), Criteria, OutHits);
	}
}

TArray<FNiagaraMaterialBindingHit> FNiagaraFindAndReplaceMaterialBinding::Scan(const FNiagaraMaterialBindingScanCriteria& Criteria)
{
	TArray<FNiagaraMaterialBindingHit> Hits;

	const TArray<FSoftObjectPath> Paths = CollectAssetPathsToScan(Criteria);
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		ScanLoadedAsset(Asset, Criteria, Hits);
	}

	return Hits;
}

int32 FNiagaraFindAndReplaceMaterialBinding::ApplyRename(const TArray<FNiagaraMaterialBindingHit>& Hits, FName NewName)
{
	if (Hits.Num() == 0 || NewName.IsNone())
	{
		return 0;
	}

	FScopedTransaction Transaction(LOCTEXT("RenameMaterialParameterBinding", "Rename Niagara material-parameter binding"));

	TSet<UObject*> ModifiedAssets;
	int32 RenamedCount = 0;

	for (const FNiagaraMaterialBindingHit& Hit : Hits)
	{
		if (!Hit.IsValid())
		{
			continue;
		}

		UObject* OwningAsset = Hit.OwningAsset.Get();
		UNiagaraRendererProperties* Renderer = Hit.Renderer.Get();
		if (OwningAsset == nullptr || Renderer == nullptr)
		{
			continue;
		}

		FNiagaraRendererMaterialParameters* Params = FindMaterialParametersStruct(Renderer);
		if (Params == nullptr || !Params->Parameters.IsValidIndex(Hit.BindingIndex))
		{
			continue;
		}

		FNiagaraRendererMaterialParameter& Parameter = Params->Parameters[Hit.BindingIndex];
		if (Parameter.MaterialParameterName != Hit.MaterialParameterName)
		{
			// Array shifted underneath us between scan and apply — skip rather than mis-rename.
			continue;
		}

		// Only the last entry for a name is applied, so as in the details panel a name already set by another entry is refused
		if (Params->Parameters.ContainsByPredicate([&Parameter, NewName](const FNiagaraRendererMaterialParameter& Other) { return &Other != &Parameter && Other.MaterialParameterName == NewName; }))
		{
			continue;
		}

		bool bAlreadyModified;
		ModifiedAssets.Add(OwningAsset, &bAlreadyModified);
		if (!bAlreadyModified)
		{
			OwningAsset->Modify();
		}
		Renderer->Modify();

		Parameter.MaterialParameterName = NewName;

		FProperty* ParametersProperty = FNiagaraRendererMaterialParameters::StaticStruct()->FindPropertyByName(
			GET_MEMBER_NAME_CHECKED(FNiagaraRendererMaterialParameters, Parameters));
		FPropertyChangedEvent ChangedEvent(ParametersProperty, EPropertyChangeType::ValueSet);
		// Renderers rebuild their material instances and bindings on changes to their MaterialParameters member
		for (TFieldIterator<FStructProperty> It(Renderer->GetClass()); It; ++It)
		{
			if (It->Struct == FNiagaraRendererMaterialParameters::StaticStruct())
			{
				ChangedEvent.SetActiveMemberProperty(*It);
				break;
			}
		}
		Renderer->PostEditChangeProperty(ChangedEvent);

		++RenamedCount;
	}

	for (UObject* Asset : ModifiedAssets)
	{
		if (Asset != nullptr)
		{
			Asset->MarkPackageDirty();
		}
	}

	return RenamedCount;
}

namespace NiagaraFindAndReplaceMaterialBindingUI
{
	static const FName ColumnId_Checked("Checked");
	static const FName ColumnId_Asset("Asset");
	static const FName ColumnId_Parameter("Parameter");
	static const FName ColumnId_BoundTo("BoundTo");
	static const FName ColumnId_Location("Location");
	static const FName ColumnId_Browse("Browse");

	static FText FormatAssetName(const FNiagaraMaterialBindingHit& Hit)
	{
		const UObject* OwningAsset = Hit.OwningAsset.Get();
		return FText::FromString(OwningAsset != nullptr ? OwningAsset->GetName() : TEXT("(missing asset)"));
	}

	static FText FormatLocation(const FNiagaraMaterialBindingHit& Hit)
	{
		const UNiagaraEmitter* Emitter = Hit.Emitter.Get();
		const UNiagaraRendererProperties* Renderer = Hit.Renderer.Get();
		const FString EmitterName = Emitter != nullptr ? Emitter->GetUniqueEmitterName() : TEXT("(missing emitter)");
		const FString RendererName = Renderer != nullptr ? Renderer->GetClass()->GetName() : TEXT("(missing renderer)");
		return FText::Format(LOCTEXT("LocationFormat", "{0} / {1} #{2}"),
			FText::FromString(EmitterName), FText::FromString(RendererName), FText::AsNumber(Hit.BindingIndex));
	}

	class SBindingTableRow : public SMultiColumnTableRow<TSharedPtr<SNiagaraFindAndReplaceMaterialBinding::FHitRow>>
	{
	public:
		SLATE_BEGIN_ARGS(SBindingTableRow) {}
			SLATE_ARGUMENT(TSharedPtr<SNiagaraFindAndReplaceMaterialBinding::FHitRow>, Row)
			SLATE_ARGUMENT(TWeakPtr<SNiagaraFindAndReplaceMaterialBinding>, Owner)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
		{
			Row = InArgs._Row;
			Owner = InArgs._Owner;
			SMultiColumnTableRow<TSharedPtr<SNiagaraFindAndReplaceMaterialBinding::FHitRow>>::Construct(FSuperRowType::FArguments(), InOwnerTableView);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			const TSharedPtr<SNiagaraFindAndReplaceMaterialBinding> Pinned = Owner.Pin();
			const FNiagaraMaterialBindingHit* Hit = Pinned.IsValid() && Row.IsValid() ? Pinned->GetHit(Row->HitIndex) : nullptr;
			if (Hit == nullptr)
			{
				return SNullWidget::NullWidget;
			}

			if (ColumnName == ColumnId_Checked)
			{
				TWeakPtr<SNiagaraFindAndReplaceMaterialBinding::FHitRow> WeakRow = Row;
				return SNew(SBox).Padding(2.0f, 0.0f).HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda(
							[WeakRow]
							{
								const TSharedPtr<SNiagaraFindAndReplaceMaterialBinding::FHitRow> P = WeakRow.Pin();
								return P.IsValid() && P->bChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							})
						.OnCheckStateChanged_Lambda(
							[WeakRow](ECheckBoxState NewState)
							{
								const TSharedPtr<SNiagaraFindAndReplaceMaterialBinding::FHitRow> P = WeakRow.Pin();
								if (P.IsValid()) { P->bChecked = (NewState == ECheckBoxState::Checked); }
							})
					];
			}
			if (ColumnName == ColumnId_Asset)
			{
				const int32 HitIndex = Row->HitIndex;
				TWeakPtr<SNiagaraFindAndReplaceMaterialBinding> WeakOwner = Owner;
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[
						SNew(SHyperlink).Text(FormatAssetName(*Hit))
						.ToolTipText(LOCTEXT("OpenAssetTooltip", "Open this asset in its editor"))
						.OnNavigate_Lambda(
							[WeakOwner, HitIndex]
							{
								if (const TSharedPtr<SNiagaraFindAndReplaceMaterialBinding> P = WeakOwner.Pin()) { P->OpenAssetEditorFor(HitIndex); }
							})
					];
			}
			if (ColumnName == ColumnId_Parameter)
			{
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[ SNew(STextBlock).Text(FText::FromName(Hit->MaterialParameterName)) ];
			}
			if (ColumnName == ColumnId_BoundTo)
			{
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[ SNew(STextBlock).Text(FText::FromName(Hit->NiagaraVariable.GetName())) ];
			}
			if (ColumnName == ColumnId_Location)
			{
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[ SNew(STextBlock).Text(FormatLocation(*Hit)) ];
			}
			if (ColumnName == ColumnId_Browse)
			{
				const int32 HitIndex = Row->HitIndex;
				TWeakPtr<SNiagaraFindAndReplaceMaterialBinding> WeakOwner = Owner;
				return SNew(SBox).Padding(2.0f, 0.0f).HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ToolTipText(LOCTEXT("BrowseTooltip", "Sync the Content Browser to this asset"))
						.OnClicked_Lambda(
							[WeakOwner, HitIndex]
							{
								if (const TSharedPtr<SNiagaraFindAndReplaceMaterialBinding> P = WeakOwner.Pin()) { P->BrowseToAssetFor(HitIndex); }
								return FReply::Handled();
							})
						[
							SNew(SImage).Image(FAppStyle::Get().GetBrush("Icons.BrowseContent"))
							.DesiredSizeOverride(FVector2D(14.0f, 14.0f)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					];
			}
			return SNullWidget::NullWidget;
		}

	private:
		TSharedPtr<SNiagaraFindAndReplaceMaterialBinding::FHitRow> Row;
		TWeakPtr<SNiagaraFindAndReplaceMaterialBinding> Owner;
	};
}

void SNiagaraFindAndReplaceMaterialBinding::Construct(const FArguments& InArgs)
{
	TargetMaterial = InArgs._InitialTargetMaterial;
	StatusText = LOCTEXT("StatusIdle", "Press Scan. Leave the old name blank to find every binding; choose how it's matched with the dropdown.");

	ChildSlot
	[
		SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(8.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[ SNew(STextBlock).Text(LOCTEXT("TargetMaterialLabel", "Target Material (optional):")) ]
				+ SHorizontalBox::Slot().FillWidth(1.0f) [ MakeTargetMaterialPicker() ]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[ SNew(STextBlock).Text(LOCTEXT("SearchPathsLabel", "Search paths (optional):")) ]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SEditableTextBox).HintText(LOCTEXT("SearchPathsHint", "/Game/FX, /Game/Foo — comma-separated; empty searches everything"))
					.OnTextChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnSearchPathsChanged)
					.OnTextCommitted(this, &SNiagaraFindAndReplaceMaterialBinding::OnSearchPathsCommitted)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[ SNew(STextBlock).Text(LOCTEXT("OldNameLabel", "Old parameter name:")) ]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SAssignNew(OldNameBox, SSearchBox).HintText(LOCTEXT("OldNameHint", "ParamA — empty matches all"))
					.OnTextCommitted(this, &SNiagaraFindAndReplaceMaterialBinding::OnOldNameCommitted)
					.OnTextChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnOldNameChanged)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.0f, 0.0f, 0.0f, 0.0f)
				[ MakeMatchModeCombo() ]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[ SNew(STextBlock).Text(LOCTEXT("NewNameLabel", "New parameter name:")) ]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SAssignNew(NewNameBox, SSearchBox).HintText(LOCTEXT("NewNameHint", "e.g. ParamB"))
					.OnTextCommitted(this, &SNiagaraFindAndReplaceMaterialBinding::OnNewNameCommitted)
					.OnTextChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnNewNameChanged)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(SCheckBox).IsChecked(this, &SNiagaraFindAndReplaceMaterialBinding::GetIncludeSystemsState)
					.OnCheckStateChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnIncludeSystemsChanged)
					[ SNew(STextBlock).Text(LOCTEXT("IncludeSystems", "Niagara Systems")) ]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SCheckBox).IsChecked(this, &SNiagaraFindAndReplaceMaterialBinding::GetIncludeEmittersState)
					.OnCheckStateChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnIncludeEmittersChanged)
					[ SNew(STextBlock).Text(LOCTEXT("IncludeEmitters", "Niagara Emitters")) ]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("ScanButton", "Scan"))
					.Visibility(this, &SNiagaraFindAndReplaceMaterialBinding::GetScanButtonVisibility)
					.IsEnabled(this, &SNiagaraFindAndReplaceMaterialBinding::IsScanReady)
					.OnClicked(this, &SNiagaraFindAndReplaceMaterialBinding::OnScanClicked)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("CancelButton", "Cancel"))
					.Visibility(this, &SNiagaraFindAndReplaceMaterialBinding::GetCancelButtonVisibility)
					.OnClicked(this, &SNiagaraFindAndReplaceMaterialBinding::OnCancelClicked)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("ApplyButton", "Apply Rename"))
					.IsEnabled(this, &SNiagaraFindAndReplaceMaterialBinding::IsApplyReady)
					.OnClicked(this, &SNiagaraFindAndReplaceMaterialBinding::OnApplyClicked)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[ SNew(SThrobber).Visibility(this, &SNiagaraFindAndReplaceMaterialBinding::GetCancelButtonVisibility) ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[ SNew(STextBlock).Text(this, &SNiagaraFindAndReplaceMaterialBinding::GetStatusText) ]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f) [ SNew(SSeparator) ]
			+ SVerticalBox::Slot().FillHeight(1.0f).Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SAssignNew(ListView, SListView<TSharedPtr<FHitRow>>).ListItemsSource(&Rows)
				.OnGenerateRow(this, &SNiagaraFindAndReplaceMaterialBinding::OnGenerateRow).SelectionMode(ESelectionMode::None)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column(NiagaraFindAndReplaceMaterialBindingUI::ColumnId_Checked).FixedWidth(28.0f)
						.HAlignHeader(HAlign_Center).VAlignHeader(VAlign_Center)
						.HeaderContent()
						[
							SNew(SCheckBox)
							.ToolTipText(LOCTEXT("SelectAllTooltip", "Select or deselect all results"))
							.IsChecked(this, &SNiagaraFindAndReplaceMaterialBinding::GetSelectAllState)
							.OnCheckStateChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnSelectAllChanged)
						]
					+ SHeaderRow::Column(NiagaraFindAndReplaceMaterialBindingUI::ColumnId_Asset).DefaultLabel(LOCTEXT("ColAsset", "Asset")).FillWidth(1.0f)
					+ SHeaderRow::Column(NiagaraFindAndReplaceMaterialBindingUI::ColumnId_Parameter).DefaultLabel(LOCTEXT("ColParameter", "Parameter")).FillWidth(0.7f)
					+ SHeaderRow::Column(NiagaraFindAndReplaceMaterialBindingUI::ColumnId_BoundTo).DefaultLabel(LOCTEXT("ColBoundTo", "Bound To")).FillWidth(0.7f)
					+ SHeaderRow::Column(NiagaraFindAndReplaceMaterialBindingUI::ColumnId_Location).DefaultLabel(LOCTEXT("ColLocation", "Location")).FillWidth(1.2f)
					+ SHeaderRow::Column(NiagaraFindAndReplaceMaterialBindingUI::ColumnId_Browse).DefaultLabel(FText::GetEmpty()).FixedWidth(28.0f)
				)
			]
		]
	];
}

TSharedRef<SWidget> SNiagaraFindAndReplaceMaterialBinding::MakeTargetMaterialPicker()
{
	return SNew(SObjectPropertyEntryBox)
		.AllowedClass(UMaterialInterface::StaticClass())
		.ObjectPath(this, &SNiagaraFindAndReplaceMaterialBinding::GetTargetMaterialObjectPath)
		.AllowClear(true)
		.DisplayBrowse(true)
		.DisplayUseSelected(true)
		.DisplayThumbnail(true)
		.EnableContentPicker(true)
		.OnObjectChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnTargetMaterialSelected);
}

FString SNiagaraFindAndReplaceMaterialBinding::GetTargetMaterialObjectPath() const
{
	const UMaterialInterface* Material = TargetMaterial.Get();
	return Material != nullptr ? Material->GetPathName() : FString();
}

void SNiagaraFindAndReplaceMaterialBinding::OnTargetMaterialSelected(const FAssetData& AssetData)
{
	TargetMaterial = Cast<UMaterialInterface>(AssetData.GetAsset());
	RebuildMaterialParameterCache();
}

void SNiagaraFindAndReplaceMaterialBinding::RebuildMaterialParameterCache()
{
	CachedMaterialParameterNames.Reset();
	UMaterialInterface* Material = TargetMaterial.Get();
	if (Material == nullptr)
	{
		return;
	}

	TSet<FString> Seen;
	auto AppendType = [&](EMaterialParameterType Type)
	{
		TArray<FMaterialParameterInfo> ParamInfos;
		TArray<FGuid> ParamGuids;
		Material->GetAllParameterInfoOfType(Type, ParamInfos, ParamGuids);
		for (const FMaterialParameterInfo& Info : ParamInfos)
		{
			FString Name = Info.Name.ToString();
			if (Name.IsEmpty()) { continue; }
			bool bAlready = false;
			Seen.Add(Name, &bAlready);
			if (!bAlready) { CachedMaterialParameterNames.Add(MoveTemp(Name)); }
		}
	};
	AppendType(EMaterialParameterType::Scalar);
	AppendType(EMaterialParameterType::Vector);
	AppendType(EMaterialParameterType::DoubleVector);
	AppendType(EMaterialParameterType::Texture);
	AppendType(EMaterialParameterType::Font);
	AppendType(EMaterialParameterType::RuntimeVirtualTexture);
	AppendType(EMaterialParameterType::SparseVolumeTexture);
	AppendType(EMaterialParameterType::StaticSwitch);
	CachedMaterialParameterNames.Sort();
}

void SNiagaraFindAndReplaceMaterialBinding::OnShowingParameterSuggestions(const FString& Text, TArray<FString>& OutSuggestions)
{
	if (CachedMaterialParameterNames.IsEmpty())
	{
		return;
	}
	if (Text.IsEmpty())
	{
		OutSuggestions = CachedMaterialParameterNames;
		return;
	}
	const bool bWildcard = Text.Contains(TEXT("*")) || Text.Contains(TEXT("?"));
	if (bWildcard)
	{
		for (const FString& Name : CachedMaterialParameterNames)
		{
			if (Name.MatchesWildcard(Text, ESearchCase::IgnoreCase))
			{
				OutSuggestions.Add(Name);
			}
		}
		return;
	}
	const FString TextLower = Text.ToLower();
	for (const FString& Name : CachedMaterialParameterNames)
	{
		if (Name.ToLower().Contains(TextLower))
		{
			OutSuggestions.Add(Name);
		}
	}
}

FText SNiagaraFindAndReplaceMaterialBinding::GetStatusText() const
{
	return StatusText;
}

namespace NiagaraFindAndReplaceMaterialBindingLocal
{
	static FText GetMatchModeLabel(ENiagaraMaterialBindingMatchMode Mode)
	{
		switch (Mode)
		{
		case ENiagaraMaterialBindingMatchMode::Substring:
			return LOCTEXT("MatchModeSubstring", "Substring Match");
		case ENiagaraMaterialBindingMatchMode::Wildcard:
			return LOCTEXT("MatchModeWildcard", "Wildcard Match");
		case ENiagaraMaterialBindingMatchMode::Exact:
		default:
			return LOCTEXT("MatchModeExact", "Exact Match");
		}
	}
}

TSharedRef<SWidget> SNiagaraFindAndReplaceMaterialBinding::MakeMatchModeCombo()
{
	if (MatchModeOptions.IsEmpty())
	{
		MatchModeOptions.Add(MakeShared<ENiagaraMaterialBindingMatchMode>(ENiagaraMaterialBindingMatchMode::Exact));
		MatchModeOptions.Add(MakeShared<ENiagaraMaterialBindingMatchMode>(ENiagaraMaterialBindingMatchMode::Substring));
		MatchModeOptions.Add(MakeShared<ENiagaraMaterialBindingMatchMode>(ENiagaraMaterialBindingMatchMode::Wildcard));
	}

	return SNew(SComboBox<TSharedPtr<ENiagaraMaterialBindingMatchMode>>)
		.OptionsSource(&MatchModeOptions)
		.InitiallySelectedItem(MatchModeOptions[0])
		.OnGenerateWidget_Lambda([](TSharedPtr<ENiagaraMaterialBindingMatchMode> Item)
		{
			return SNew(STextBlock).Text(NiagaraFindAndReplaceMaterialBindingLocal::GetMatchModeLabel(*Item));
		})
		.OnSelectionChanged(this, &SNiagaraFindAndReplaceMaterialBinding::OnMatchModeChanged)
		[
			SNew(STextBlock).Text(this, &SNiagaraFindAndReplaceMaterialBinding::GetMatchModeLabelText)
		];
}

FText SNiagaraFindAndReplaceMaterialBinding::GetMatchModeLabelText() const
{
	return NiagaraFindAndReplaceMaterialBindingLocal::GetMatchModeLabel(MatchMode);
}

void SNiagaraFindAndReplaceMaterialBinding::OnMatchModeChanged(TSharedPtr<ENiagaraMaterialBindingMatchMode> NewMode, ESelectInfo::Type)
{
	if (NewMode.IsValid())
	{
		MatchMode = *NewMode;
	}
}

void SNiagaraFindAndReplaceMaterialBinding::OnSearchPathsChanged(const FText& NewText)
{
	SearchPaths = NewText.ToString().TrimStartAndEnd();
}

void SNiagaraFindAndReplaceMaterialBinding::OnSearchPathsCommitted(const FText& NewText, ETextCommit::Type)
{
	SearchPaths = NewText.ToString().TrimStartAndEnd();
}

void SNiagaraFindAndReplaceMaterialBinding::OnOldNameCommitted(const FText& NewText, ETextCommit::Type)
{
	OldName = NewText.ToString().TrimStartAndEnd();
}

void SNiagaraFindAndReplaceMaterialBinding::OnOldNameChanged(const FText& NewText)
{
	OldName = NewText.ToString().TrimStartAndEnd();
}

FText SNiagaraFindAndReplaceMaterialBinding::GetOldNameText() const
{
	return FText::FromString(OldName);
}

void SNiagaraFindAndReplaceMaterialBinding::OnNewNameCommitted(const FText& NewText, ETextCommit::Type)
{
	const FString Trimmed = NewText.ToString().TrimStartAndEnd();
	NewName = Trimmed.IsEmpty() ? NAME_None : FName(*Trimmed);
}

void SNiagaraFindAndReplaceMaterialBinding::OnNewNameChanged(const FText& NewText)
{
	const FString Trimmed = NewText.ToString().TrimStartAndEnd();
	NewName = Trimmed.IsEmpty() ? NAME_None : FName(*Trimmed);
}

FText SNiagaraFindAndReplaceMaterialBinding::GetNewNameText() const
{
	return NewName.IsNone() ? FText::GetEmpty() : FText::FromName(NewName);
}

ECheckBoxState SNiagaraFindAndReplaceMaterialBinding::GetIncludeSystemsState() const
{
	return bIncludeSystems ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraFindAndReplaceMaterialBinding::OnIncludeSystemsChanged(ECheckBoxState NewState)
{
	bIncludeSystems = (NewState == ECheckBoxState::Checked);
}

ECheckBoxState SNiagaraFindAndReplaceMaterialBinding::GetIncludeEmittersState() const
{
	return bIncludeEmitters ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraFindAndReplaceMaterialBinding::OnIncludeEmittersChanged(ECheckBoxState NewState)
{
	bIncludeEmitters = (NewState == ECheckBoxState::Checked);
}

bool SNiagaraFindAndReplaceMaterialBinding::IsScanReady() const
{
	return !SearchTask.IsActive() && (bIncludeSystems || bIncludeEmitters);
}

bool SNiagaraFindAndReplaceMaterialBinding::IsApplyReady() const
{
	if (SearchTask.IsActive() || Hits.Num() == 0 || NewName.IsNone() || MatchMode != ENiagaraMaterialBindingMatchMode::Exact)
	{
		return false;
	}
	// Apply on a literal-equal old/new would be a no-op; renaming across phrase/wildcard matches would fold many distinct
	// names into one, which is almost certainly not intended — that's why those modes are find-only.
	if (!OldName.IsEmpty() && FName(*OldName) == NewName)
	{
		return false;
	}
	for (const TSharedPtr<FHitRow>& Row : Rows)
	{
		if (Row.IsValid() && Row->bChecked)
		{
			return true;
		}
	}
	return false;
}

EVisibility SNiagaraFindAndReplaceMaterialBinding::GetScanButtonVisibility() const
{
	return SearchTask.IsActive() ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility SNiagaraFindAndReplaceMaterialBinding::GetCancelButtonVisibility() const
{
	return SearchTask.IsActive() ? EVisibility::Visible : EVisibility::Collapsed;
}

FReply SNiagaraFindAndReplaceMaterialBinding::OnScanClicked()
{
	StartAsyncScan();
	return FReply::Handled();
}

FReply SNiagaraFindAndReplaceMaterialBinding::OnCancelClicked()
{
	StopAsyncScan(true);
	return FReply::Handled();
}

void SNiagaraFindAndReplaceMaterialBinding::StartAsyncScan()
{
	if (SearchTask.IsActive())
	{
		StopAsyncScan(true);
	}

	PendingCriteria = FNiagaraMaterialBindingScanCriteria();
	PendingCriteria.TargetMaterial = TargetMaterial;
	PendingCriteria.OldParameterNamePattern = OldName;
	PendingCriteria.MatchMode = MatchMode;
	PendingCriteria.bIncludeSystems = bIncludeSystems;
	PendingCriteria.bIncludeEmitters = bIncludeEmitters;

	// Normalize the comma-separated roots: trim, drop trailing slash, skip empties.
	TArray<FString> PathTokens;
	SearchPaths.ParseIntoArray(PathTokens, TEXT(","), true);
	for (FString& Token : PathTokens)
	{
		Token.TrimStartAndEndInline();
		while (Token.RemoveFromEnd(TEXT("/"))) {}
		if (!Token.IsEmpty())
		{
			PendingCriteria.SearchPaths.Add(MoveTemp(Token));
		}
	}

	Hits.Reset();
	Rows.Reset();
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}

	const TArray<FSoftObjectPath> Paths = FNiagaraFindAndReplaceMaterialBinding::CollectAssetPathsToScan(PendingCriteria);
	if (Paths.IsEmpty())
	{
		StatusText = LOCTEXT("StatusNothingToScan", "No matching Niagara assets in this project.");
		return;
	}

	SearchTask.OnAssetReady = FNiagaraAssetSearchTask::FOnAssetReady::CreateSP(this, &SNiagaraFindAndReplaceMaterialBinding::OnAssetReady);
	SearchTask.OnComplete = FNiagaraAssetSearchTask::FOnSearchComplete::CreateSP(this, &SNiagaraFindAndReplaceMaterialBinding::OnScanComplete);
	SearchTask.Start(Paths);

	StatusText = FText::Format(LOCTEXT("StatusScanStarting", "Scanning 0 / {0} assets..."), FText::AsNumber(SearchTask.GetTotal()));
	ActiveTimerHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SNiagaraFindAndReplaceMaterialBinding::TickAsyncScan));
}

void SNiagaraFindAndReplaceMaterialBinding::StopAsyncScan(bool bUserCancelled)
{
	if (!SearchTask.IsActive())
	{
		return;
	}
	const int32 Processed = SearchTask.GetProcessed();
	const int32 Total = SearchTask.GetTotal();
	SearchTask.Cancel();
	if (TSharedPtr<FActiveTimerHandle> Timer = ActiveTimerHandle.Pin())
	{
		UnRegisterActiveTimer(Timer.ToSharedRef());
		ActiveTimerHandle.Reset();
	}
	if (bUserCancelled)
	{
		StatusText = FText::Format(LOCTEXT("StatusCancelled", "Scan cancelled at {0} / {1} assets ({2} match(es) so far)."),
			FText::AsNumber(Processed), FText::AsNumber(Total), FText::AsNumber(Hits.Num()));
	}
}

void SNiagaraFindAndReplaceMaterialBinding::OnAssetReady(UObject* Asset)
{
	const int32 PriorHitCount = Hits.Num();
	FNiagaraFindAndReplaceMaterialBinding::ScanLoadedAsset(Asset, PendingCriteria, Hits);
	if (Hits.Num() > PriorHitCount)
	{
		// Append rows for the new hits only; existing rows (and any checkboxes the user toggled mid-scan) are kept.
		Rows.Reserve(Hits.Num());
		for (int32 i = PriorHitCount; i < Hits.Num(); ++i)
		{
			TSharedPtr<FHitRow> Row = MakeShared<FHitRow>();
			Row->HitIndex = i;
			Row->bChecked = true;
			Rows.Add(MoveTemp(Row));
		}
		if (ListView.IsValid())
		{
			ListView->RequestListRefresh();
		}
	}
	StatusText = FText::Format(LOCTEXT("StatusScanProgress", "Scanning {0} / {1} assets... {2} match(es) found."),
		FText::AsNumber(SearchTask.GetProcessed()), FText::AsNumber(SearchTask.GetTotal()), FText::AsNumber(Hits.Num()));
}

void SNiagaraFindAndReplaceMaterialBinding::OnScanComplete(int32 NumProcessed)
{
	StatusText = FText::Format(LOCTEXT("StatusScanComplete", "Scan complete: {0} match(es) across {1} asset(s)."),
		FText::AsNumber(Hits.Num()), FText::AsNumber(NumProcessed));
}

EActiveTimerReturnType SNiagaraFindAndReplaceMaterialBinding::TickAsyncScan(double, float)
{
	if (SearchTask.Tick())
	{
		return EActiveTimerReturnType::Continue;
	}
	ActiveTimerHandle.Reset();
	return EActiveTimerReturnType::Stop;
}

FReply SNiagaraFindAndReplaceMaterialBinding::OnApplyClicked()
{
	TArray<FNiagaraMaterialBindingHit> Selected;
	Selected.Reserve(Hits.Num());
	for (const TSharedPtr<FHitRow>& Row : Rows)
	{
		if (Row.IsValid() && Row->bChecked && Hits.IsValidIndex(Row->HitIndex))
		{
			Selected.Add(Hits[Row->HitIndex]);
		}
	}
	const int32 Renamed = FNiagaraFindAndReplaceMaterialBinding::ApplyRename(Selected, NewName);
	StatusText = FText::Format(LOCTEXT("StatusApplied", "Renamed {0} of {1} binding(s)."),
		FText::AsNumber(Renamed), FText::AsNumber(Selected.Num()));

	// Drop only the bindings we just renamed; keep the unchecked ones so they can still be applied to.
	TArray<FNiagaraMaterialBindingHit> Remaining;
	Remaining.Reserve(Hits.Num());
	for (const TSharedPtr<FHitRow>& Row : Rows)
	{
		if (Row.IsValid() && !Row->bChecked && Hits.IsValidIndex(Row->HitIndex))
		{
			Remaining.Add(Hits[Row->HitIndex]);
		}
	}
	Hits = MoveTemp(Remaining);

	Rows.Reset();
	Rows.Reserve(Hits.Num());
	for (int32 i = 0; i < Hits.Num(); ++i)
	{
		TSharedPtr<FHitRow> Row = MakeShared<FHitRow>();
		Row->HitIndex = i;
		Row->bChecked = true;
		Rows.Add(MoveTemp(Row));
	}

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
	return FReply::Handled();
}

ECheckBoxState SNiagaraFindAndReplaceMaterialBinding::GetSelectAllState() const
{
	bool bAnyChecked = false;
	bool bAnyUnchecked = false;
	for (const TSharedPtr<FHitRow>& Row : Rows)
	{
		if (!Row.IsValid())
		{
			continue;
		}
		if (Row->bChecked)
		{
			bAnyChecked = true;
		}
		else
		{
			bAnyUnchecked = true;
		}
	}
	if (bAnyChecked && bAnyUnchecked)
	{
		return ECheckBoxState::Undetermined;
	}
	return bAnyChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraFindAndReplaceMaterialBinding::OnSelectAllChanged(ECheckBoxState NewState)
{
	// Tri-state header resolves a click to all-on unless the user is explicitly clearing everything.
	const bool bCheck = NewState != ECheckBoxState::Unchecked;
	for (const TSharedPtr<FHitRow>& Row : Rows)
	{
		if (Row.IsValid()) { Row->bChecked = bCheck; }
	}
	if (ListView.IsValid()) { ListView->RequestListRefresh(); }
}

TSharedRef<ITableRow> SNiagaraFindAndReplaceMaterialBinding::OnGenerateRow(TSharedPtr<FHitRow> Row, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(NiagaraFindAndReplaceMaterialBindingUI::SBindingTableRow, OwnerTable)
		.Row(Row).Owner(StaticCastSharedRef<SNiagaraFindAndReplaceMaterialBinding>(AsShared()));
}

const FNiagaraMaterialBindingHit* SNiagaraFindAndReplaceMaterialBinding::GetHit(int32 HitIndex) const
{
	return Hits.IsValidIndex(HitIndex) ? &Hits[HitIndex] : nullptr;
}

void SNiagaraFindAndReplaceMaterialBinding::OpenAssetEditorFor(int32 HitIndex)
{
	const FNiagaraMaterialBindingHit* Hit = GetHit(HitIndex);
	UObject* Asset = Hit != nullptr ? Hit->OwningAsset.Get() : nullptr;
	if (Asset == nullptr || GEditor == nullptr)
	{
		return;
	}
	if (UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
	{
		Subsystem->OpenEditorForAsset(Asset);
	}
}

void SNiagaraFindAndReplaceMaterialBinding::BrowseToAssetFor(int32 HitIndex)
{
	const FNiagaraMaterialBindingHit* Hit = GetHit(HitIndex);
	UObject* Asset = Hit != nullptr ? Hit->OwningAsset.Get() : nullptr;
	if (Asset == nullptr)
	{
		return;
	}
	FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	const TArray<FAssetData> AssetsToBrowse = { FAssetData(Asset) };
	ContentBrowser.Get().SyncBrowserToAssets(AssetsToBrowse);
}

#undef LOCTEXT_NAMESPACE
