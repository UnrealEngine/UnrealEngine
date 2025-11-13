// Copyright Epic Games, Inc. All Rights Reserved.
#include "UAFAnimChooser.h"
#include "UObject/AssetRegistryTagsContext.h"

#if WITH_EDITOR
#include "AnimNextExports.h"
#include "WorkspaceAssetRegistryInfo.h"
#include "UAFAnimChooserOutlinerData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimChooser)

UUAFAnimChooserTable::UUAFAnimChooserTable(const FObjectInitializer& Initializer)
	:Super(Initializer)
{

}

#if WITH_EDITOR
void AddExportsForChooser(const UChooserTable* Chooser, FWorkspaceOutlinerItemExports& Exports, FWorkspaceOutlinerItemExport ParentExport, TArray<const UChooserTable*>& ExportedChoosers);

void AddExportForResult(const FInstancedStruct& ResultStruct, FWorkspaceOutlinerItemExports& Exports, FWorkspaceOutlinerItemExport ParentExport, TArray<const UChooserTable*>& ExportedChoosers)
{
	if (const FObjectChooserBase* Result = ResultStruct.GetPtr<FObjectChooserBase>())
	{
		if (const UObject* Reference = Result->GetReferencedObject()) // todo: this should get a soft object reference!
		{
			FWorkspaceOutlinerItemExport& ReferencedAssetExport = Exports.Exports.Add_GetRef(FWorkspaceOutlinerItemExport(FName(Reference->GetPathName()), ParentExport));
			
			ReferencedAssetExport.GetData().InitializeAs<FWorkspaceOutlinerAssetReferenceItemData>();
			FWorkspaceOutlinerAssetReferenceItemData& RefData = ReferencedAssetExport.GetData().GetMutable<FWorkspaceOutlinerAssetReferenceItemData>();
			RefData.ReferredObjectPath = Reference;
			RefData.bRecursiveReference = false;
			RefData.bShouldExpandReference = true;
		}
	}
}

void AddExportsForChooser(const UChooserTable* Chooser, FWorkspaceOutlinerItemExports& Exports, FWorkspaceOutlinerItemExport ParentExport, TArray<const UChooserTable*>& ExportedChoosers)
{
	for(const FInstancedStruct& ResultStruct : Chooser->ResultsStructs)
	{
		AddExportForResult(ResultStruct, Exports, ParentExport, ExportedChoosers);
	}
	AddExportForResult(Chooser->FallbackResult, Exports, ParentExport, ExportedChoosers);
}

namespace
{
	void MakeParentExport(UObject* Object, FWorkspaceOutlinerItemExport& RootExport, FWorkspaceOutlinerItemExport& Export)
	{
		if (RootExport.GetTopLevelAssetPath() == Object)
		{
			Export = RootExport;
		}
		else
		{
			FWorkspaceOutlinerItemExport ParentExport;
			MakeParentExport(Object->GetOuter(), RootExport, ParentExport);
		
			Export = FWorkspaceOutlinerItemExport(FName(Object->GetPathName()), ParentExport);
		}
	}
}
#endif

void UUAFAnimChooserTable::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
	FWorkspaceOutlinerItemExports Exports;

	FWorkspaceOutlinerItemExport& RootChooserAssetExport = Exports.Exports.Add_GetRef(FWorkspaceOutlinerItemExport(GetFName(), this));

	RootChooserAssetExport.GetData().InitializeAsScriptStruct(FUAFChooserOutlinerItemData::StaticStruct());
	FUAFChooserOutlinerItemData& RootData = RootChooserAssetExport.GetData().GetMutable<FUAFChooserOutlinerItemData>();
	RootData.ChooserPath = this;
	RootData.bIsNestedChooser = false;

	FWorkspaceOutlinerItemExport RootChooserExportCopy = RootChooserAssetExport;
	
	TArray<const UChooserTable*> ExportedChoosers;
	AddExportsForChooser(this, Exports, RootChooserAssetExport, ExportedChoosers);

	// export nested choosers
	for (const UObject* NestedObject : NestedObjects)
	{
		if (const UChooserTable* NestedChooser = Cast<UChooserTable>(NestedObject))
		{
			if (!ExportedChoosers.Contains(NestedChooser))
			{
				ExportedChoosers.Add(NestedChooser);

				FWorkspaceOutlinerItemExport ParentExport;
				MakeParentExport(NestedChooser->GetOuter(), RootChooserExportCopy, ParentExport);
			
				FWorkspaceOutlinerItemExport& ChooserAssetExport = Exports.Exports.Add_GetRef(FWorkspaceOutlinerItemExport(FName(NestedChooser->GetPathName()), ParentExport));
				ChooserAssetExport.GetData().InitializeAsScriptStruct(FUAFChooserOutlinerItemData::StaticStruct());
				FUAFChooserOutlinerItemData& ChooserData = ChooserAssetExport.GetData().GetMutable<FUAFChooserOutlinerItemData>();
				ChooserData.ChooserPath = NestedChooser;
				ChooserData.bIsNestedChooser = true;

				AddExportsForChooser(NestedChooser, Exports, ChooserAssetExport, ExportedChoosers);
			}
		}
	}

	FString TagValue;
	FWorkspaceOutlinerItemExports::StaticStruct()->ExportText(TagValue, &Exports, nullptr, nullptr, PPF_None, nullptr);
	Context.AddTag(FAssetRegistryTag(UE::Workspace::ExportsWorkspaceItemsRegistryTag, TagValue, FAssetRegistryTag::TT_Hidden));
#endif // WITH_EDITOR	
}

