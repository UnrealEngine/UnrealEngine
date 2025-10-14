// Copyright Epic Games, Inc. All Rights Reserved.


#include "InstanceDataObjectFixupPanel.h"

#include "AsyncDetailViewDiff.h"
#include "DetailTreeNode.h"
#include "Widgets/Layout/LinkableScrollBar.h"
#include "InstanceDataObjectFixupDetailCustomization.h"
#include "Misc/StringOutputDevice.h"
#include "Modules/ModuleManager.h"
#include "Editor.h"
#include "Editor/PropertyEditor/Private/PropertyNode.h"
#include "TedsAlerts.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/PropertyStateTracking.h"

#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Dom/JsonValue.h"
#include "Dom/JsonObject.h"

#include "UObject/OverriddenPropertySet.h"
#include "UObject/OverridableManager.h"
#include "UObject/TextProperty.h"
#include "UObject/UObjectThreadContext.h"

#include "UObject/PropertyPathNameTree.h"
#include "UObject/InstanceDataTransforms.h"

#define LOCTEXT_NAMESPACE "InstanceDataObjectFixupPanel"

static const FName NAME_IsLooseMetadata(TEXT("IsLoose"));
static const FName NAME_ContainsLoosePropertiesMetadata(ANSITEXTVIEW("ContainsLooseProperties"));


static bool IsPathOverridden(UObject* Object, const FPropertyPath& Path)
{
	FPropertyVisitorPath VisitorPath;
	for (int32 I = 0; I < Path.GetNumProperties(); ++I)
	{
		FProperty* Property = Path.GetPropertyInfo(I).Property.Get();
		int32 Index = Path.GetPropertyInfo(I).ArrayIndex;
		EPropertyVisitorInfoType SegmentType = (Index != INDEX_NONE) ? EPropertyVisitorInfoType::StaticArrayIndex : EPropertyVisitorInfoType::None;
		if (I > 0 && Index != INDEX_NONE)
		{
			FProperty* ParentProperty = Path.GetPropertyInfo(I - 1).Property.Get();
			if (ParentProperty->IsA<FArrayProperty>() || ParentProperty->IsA<FSetProperty>())
			{
				SegmentType = EPropertyVisitorInfoType::ContainerIndex;
			}
			else if (FMapProperty* MapProperty = CastField<FMapProperty>(ParentProperty))
			{
				if (Property == MapProperty->KeyProp)
				{
					SegmentType = EPropertyVisitorInfoType::MapKey;
				}
				else if (Property == MapProperty->ValueProp)
				{
					SegmentType = EPropertyVisitorInfoType::MapValue;
				}
			}
		}
		VisitorPath.Push(FPropertyVisitorInfo(Property, Index, SegmentType));
	}
	EOverriddenPropertyOperation Override = FOverridableManager::Get().GetOverriddenPropertyOperation(Object, VisitorPath);
	return (Override != EOverriddenPropertyOperation::None);
}

FInstanceDataObjectFixupPanel::FInstanceDataObjectFixupPanel(
	TConstArrayView<TObjectPtr<UObject>> InstanceDataObjects, TObjectPtr<UObject> InstanceDataObjectsOwner, EViewFlags InViewFlags)
	: Instances(InstanceDataObjects)
	, InstancesOwner(InstanceDataObjectsOwner)
	, ViewFlags(InViewFlags)
{
}

FInstanceDataObjectFixupPanel::~FInstanceDataObjectFixupPanel()
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	ICompatibilityProvider* DataStorageCompatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	UE::FPropertyBagRepository& Repository = UE::FPropertyBagRepository::Get();

	if (DataStorageCompatibility != nullptr && DataStorage != nullptr)
	{
		for (UObject* Instance : Instances)
		{
			if (!Repository.RequiresFixup(Repository.FindInstanceForDataObject(Instance)))
			{
				static FName AlertName = FName("EntityLoosePropertiesErrorAlert");

				// If a UObject isn't registered with TEDS, there's a chance its parent is registered and is the one
				// with the alert column on it, so search upward until the nearest registered parent is found.
				RowHandle Row = DataStorageCompatibility->FindRowWithCompatibleObject(InstancesOwner ? InstancesOwner.Get() : Instance);
				Alerts::RemoveAlert(*DataStorage, Row, AlertName);
			}
		}
	}
}

int32 FInstanceDataObjectFixupPanel::Find(UObject* Value) const
{
	return Instances.Find(Value);
}

static bool RemoveCustomizationsWithLooseProperties(const FFieldVariant& FieldVariant, const TSharedPtr<IDetailsView>& DetailsView)
{
#if WITH_EDITORONLY_DATA
	if (FStructProperty* AsStructProperty = FieldVariant.Get<FStructProperty>())
	{
		if (RemoveCustomizationsWithLooseProperties(AsStructProperty->Struct, DetailsView))
		{
			return true;
		}
	}
	else if (FObjectProperty* AsObjectProperty = FieldVariant.Get<FObjectProperty>())
	{
		if (AsObjectProperty->HasAnyPropertyFlags(CPF_InstancedReference))
		{
			if (RemoveCustomizationsWithLooseProperties(AsObjectProperty->PropertyClass, DetailsView))
			{
				return true;
			}
		}
	}
	else if (const FArrayProperty* AsArrayProperty = FieldVariant.Get<FArrayProperty>())
	{
		if (RemoveCustomizationsWithLooseProperties(AsArrayProperty->Inner, DetailsView))
		{
			return true;
		}
	}
	else if (const FSetProperty* AsSetProperty = FieldVariant.Get<FSetProperty>())
	{
		if (RemoveCustomizationsWithLooseProperties(AsSetProperty->ElementProp, DetailsView))
		{
			return true;
		}
	}
	else if (const FMapProperty* AsMapProperty = FieldVariant.Get<FMapProperty>())
	{
		if (RemoveCustomizationsWithLooseProperties(AsMapProperty->KeyProp, DetailsView))
		{
			return true;
		}
		if (RemoveCustomizationsWithLooseProperties(AsMapProperty->ValueProp, DetailsView))
		{
			return true;
		}
	}
	else if (UStruct* AsStruct = FieldVariant.Get<UStruct>())
	{
		bool result = false;
		for (const FProperty* Property : TFieldRange<FProperty>(AsStruct))
		{
			if (RemoveCustomizationsWithLooseProperties(Property, DetailsView))
			{
				result = true;
			}
		}
		if (result)
		{
			// register an empty delegate to override the global rule of displaying this type with customizations
			DetailsView->RegisterInstancedCustomPropertyTypeLayout(AsStruct->GetFName(), {});
		}
		return result;
	}
	
	if (const FProperty* Property = FieldVariant.Get<FProperty>())
	{
		if (Property->HasMetaData(NAME_IsLooseMetadata))
		{
			return true;
		}
	}
#endif
	return false;
}

TSharedPtr<IDetailsView>& FInstanceDataObjectFixupPanel::GenerateDetailsView(bool bScrollbarOnLeft)
{
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.ExternalScrollbar = SAssignNew(LinkableScrollBar, SLinkableScrollBar);
	DetailsViewArgs.ScrollbarAlignment = bScrollbarOnLeft ? HAlign_Left : HAlign_Right;
	DetailsViewArgs.DetailsNameWidgetOverrideCustomization = MakeShared<FInstanceDataObjectNameWidgetOverride>(SharedThis(this));
	DetailsViewArgs.bResolveInstanceDataObjects.Emplace(true);
	DetailsViewArgs.bShowLooseProperties = !HasViewFlag(EViewFlags::HideLooseProperties);

	if (HasViewFlag(EViewFlags::IncludeOnlySetBySerialization))
	{
		DetailsViewArgs.ShouldForceHideProperty.BindLambda([this](const TSharedRef<FPropertyNode>& PropertyNode)->bool
		{
			return !IsPathOverridden(Instances[0], *FPropertyNode::CreatePropertyPath(PropertyNode));
		});
	}
	
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	for (const UObject* Instance : Instances)
	{
		RemoveCustomizationsWithLooseProperties(Instance->GetClass(), DetailsView);
	}
	
	DetailsView->SetObjects(Instances, true);

	FCoreUObjectDelegates::OnObjectsReinstanced.AddSPLambda(this,
		[this](const TMap<UObject*, UObject*>& ObjectMap)
		{
			bool bFound = false;
			for (TObjectPtr<UObject>& Ido : Instances)
			{
				if (UObject* const* Found = ObjectMap.Find(Ido))
				{
					Ido = TObjectPtr<UObject>(*Found);
					bFound = true;
				}
			}

			if (bFound)
			{
				DetailsView->SetObjects(Instances, true);
			}
		});
	return DetailsView;
}

void FInstanceDataObjectFixupPanel::SetDiffAgainstLeft(const TSharedPtr<FAsyncDetailViewDiff>& InDiffAgainstLeft)
{
	DiffAgainstLeft = InDiffAgainstLeft;
}

void FInstanceDataObjectFixupPanel::SetDiffAgainstRight(const TSharedPtr<FAsyncDetailViewDiff>& InDiffAgainstRight)
{
	DiffAgainstRight = InDiffAgainstRight;
}

TSharedPtr<FAsyncDetailViewDiff> FInstanceDataObjectFixupPanel::GetDiffAgainstLeft() const
{
	return DiffAgainstLeft.Pin();
}

TSharedPtr<FAsyncDetailViewDiff> FInstanceDataObjectFixupPanel::GetDiffAgainstRight() const
{
	return DiffAgainstRight.Pin();
}

bool FInstanceDataObjectFixupPanel::ShouldSplitterIgnoreRow(const TWeakPtr<FDetailTreeNode>& WeakDetailTreeNode) const
{
	if (const TSharedPtr<FDetailTreeNode> DetailTreeNode = WeakDetailTreeNode.Pin())
	{
		if (const TSharedPtr<IPropertyHandle> Handle = DetailTreeNode->CreatePropertyHandle())
		{
			if (MarkedForDelete.Contains(*Handle->CreateFPropertyPath()))
			{
				return true;
			}
		}
	}
	return false;
}

bool FInstanceDataObjectFixupPanel::AreAllConflictsRedirected() const
{
	UE::FPropertyBagRepository& Repository = UE::FPropertyBagRepository::Get();
	for (UObject* Instance : Instances)
	{
		if (Repository.RequiresFixup(Repository.FindInstanceForDataObject(Instance)))
		{
			return false;
		}
	}
	return true;
}

void FInstanceDataObjectFixupPanel::AutoApplyMarkDeletedActions()
{
	const TSharedPtr<FAsyncDetailViewDiff> Diff = DiffAgainstRight.Pin();
	if (!Diff)
	{
		return;
	}

	Diff->ForEach(ETreeTraverseOrder::PreOrder,
		[this] (const TUniquePtr<FAsyncDetailViewDiff::DiffNodeType>& DiffNode)->ETreeTraverseControl
		{
			if (DiffNode->DiffResult == ETreeDiffResult::MissingFromTree2)
			{
				if (const TSharedPtr<FDetailTreeNode> LeftTreeNode = DiffNode->ValueA.Pin())
				{
					const FPropertyPath Path = LeftTreeNode->GetPropertyPath();
					if (Path.IsValid())
					{
						MarkForDelete(Path);

						return ETreeTraverseControl::SkipChildren;
					}
				}
			}
			
			return ETreeTraverseControl::Continue;
		});
}

bool FInstanceDataObjectFixupPanel::HasViewFlag(EViewFlags Flag)
{
	return static_cast<uint8>(Flag) & static_cast<uint8>(ViewFlags);
}

static void* ResolvePath(const FPropertyPath& Path, void* Value)
{
	const int32 LastPathIndex = Path.GetNumProperties() - 1;
	for(int32 PathIndex = 0; PathIndex < Path.GetNumProperties(); ++PathIndex)
	{
		const FPropertyInfo& PropertyInfo = Path.GetPropertyInfo(PathIndex);
		const FProperty* Property = PropertyInfo.Property.Get();
		if (!Property)
		{
			return nullptr;
		}

		Value = Property->ContainerPtrToValuePtr<void>(Value, PropertyInfo.ArrayIndex != INDEX_NONE ? PropertyInfo.ArrayIndex : 0);

		if (PathIndex < LastPathIndex)
		{
			if (const FObjectProperty* AsObjectProperty = CastField<FObjectProperty>(Property))
			{
				UObject* Object = AsObjectProperty->GetObjectPropertyValue(Value);
				UE::FPropertyBagRepository& PropertyBagRepository = UE::FPropertyBagRepository::Get();
				if (UObject* Found = PropertyBagRepository.FindInstanceDataObject(Object))
				{
					Object = Found;
				}
				Value = Object;
			}
			if (const FArrayProperty* AsArrayProperty = CastField<FArrayProperty>(Property))
			{
				FScriptArrayHelper Helper(AsArrayProperty, Value);
				Value = Helper.GetElementPtr(Path.GetPropertyInfo(++PathIndex).ArrayIndex);
			}
			if (const FSetProperty* AsSetProperty = CastField<FSetProperty>(Property))
			{
				FScriptSetHelper Helper(AsSetProperty, Value);
				Value = Helper.FindNthElementPtr(Path.GetPropertyInfo(++PathIndex).ArrayIndex);
			}
			if (const FMapProperty* AsMapProperty = CastField<FMapProperty>(Property))
			{
				FScriptMapHelper Helper(AsMapProperty, Value);
				Value = Helper.FindNthValuePtr(Path.GetPropertyInfo(++PathIndex).ArrayIndex);
			}
		}
	}
	
	return Value;
}

static FPropertyChangedEvent ConstructChangeEventForRedirect(const FPropertyPath& Path, FEditPropertyChain& OutChain, TMap<FString, int32>& OutArrayIndices)
{
	FPropertyChangedEvent OutEvent = FPropertyChangedEvent(Path.GetLeafMostProperty().Property.Get(), EPropertyChangeType::ValueSet);
	for (int32 I = 0; I < Path.GetNumProperties(); ++I)
	{
		const FPropertyInfo& Info = Path.GetPropertyInfo(I);
		OutChain.AddTail(Info.Property.Get()); // only the head is used in OverrideProperty
		if (Info.ArrayIndex != INDEX_NONE)
		{
			OutArrayIndices.Add(Info.Property->GetName(), Info.ArrayIndex);
		}
		if (Info.Property->IsA<FArrayProperty>() || Info.Property->IsA<FSetProperty>() || Info.Property->IsA<FMapProperty>())
		{
			if (++I < Path.GetNumProperties())
			{
				OutArrayIndices.Add(Info.Property->GetName(), Path.GetPropertyInfo(I).ArrayIndex);
			}
		}
	}
	OutEvent.SetArrayIndexPerObject(MakeArrayView(&OutArrayIndices, 1));
	return OutEvent;
}

static UStruct* ExtractStructFromType(UE::FPropertyTypeName Type, const UE::FPropertyPathName& Path, int32 SegmentIndex)
{
	static const FName NAME_Key(ANSITEXTVIEW("Key"));
	static const FName NAME_Value(ANSITEXTVIEW("Value"));
	if (Type.GetName() == NAME_StructProperty)
	{
		UE::FPropertyTypeName StructType = Type.GetParameter(0);
		FName StructName = StructType.GetName();
		FName PackageName = StructType.GetParameter(0).GetName();
		FTopLevelAssetPath StructAssetPath(PackageName, StructName);
		if (UScriptStruct* Struct = Cast<UScriptStruct>(StaticFindObject(UStruct::StaticClass(), StructAssetPath)))
		{
			return Struct;
		}
	}
	else if (Type.GetName() == NAME_ArrayProperty || Type.GetName() == NAME_SetProperty)
	{
		UE::FPropertyTypeName InnerType = Type.GetParameter(0);
		return ExtractStructFromType(InnerType, Path, SegmentIndex);
	}
	else if (Type.GetName() == NAME_MapProperty)
	{
		if (SegmentIndex + 1 < Path.GetSegmentCount())
		{
			UE::FPropertyPathNameSegment MapInternalSegment = Path.GetSegment(SegmentIndex + 1);
			if (MapInternalSegment.Name == NAME_Key)
			{
				UE::FPropertyTypeName KeyType = Type.GetParameter(0);
				return ExtractStructFromType(KeyType, Path, SegmentIndex);
			}
			else if (MapInternalSegment.Name == NAME_Value)
			{
				UE::FPropertyTypeName ValType = Type.GetParameter(1);
				return ExtractStructFromType(ValType.GetParameter(0), Path, SegmentIndex);
			}
		}

	}
	return nullptr;
}

static int32 GetLastSharedStructSegment(const UE::FPropertyPathName& PathA, const UE::FPropertyPathName& PathB, UStruct*& OutStruct)
{
	int32 LastStructIndex = INDEX_NONE;
	const int32 Size = FMath::Min(PathA.GetSegmentCount(), PathB.GetSegmentCount());
	for (int32 SegmentIndex = 0; SegmentIndex < Size; ++SegmentIndex)
	{
		UE::FPropertyPathNameSegment SegmentA = PathA.GetSegment(SegmentIndex);
		UE::FPropertyPathNameSegment SegmentB = PathB.GetSegment(SegmentIndex);
		if (SegmentA.Index != SegmentB.Index || SegmentA.Name != SegmentB.Name || SegmentA.Type != SegmentB.Type)
		{
			break;
		}

		if (UStruct* Found = ExtractStructFromType(SegmentA.Type, PathA, SegmentIndex))
		{
			OutStruct = Found;
			LastStructIndex = SegmentIndex;
		}
	}
	return LastStructIndex;
}

void FInstanceDataObjectFixupPanel::RedirectProperty(const FPropertyPath& From, const FPropertyPath& To)
{
	FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
	TGuardValue<bool> ScopedImpersonateProperties(SerializeContext->bImpersonateProperties, true);
	TArray<UE::FPropertyPathName> FromPathNames = From.ToPropertyPathName();
	TArray<UE::FPropertyPathName> ToPathNames = To.ToPropertyPathName();

	if (FromPathNames.Num() != 1 || ToPathNames.Num() != 1)
	{
		ensureMsgf(false, TEXT("Redirecting into or out of subobjects is not supported yet!"));
		return;
	}

	// So that this IDT operation can be used on as many struct instances as possible, find the inner-most struct that's shared by both paths and chop them to be relative
	// to that struct. So for example 'From' is "Foo (MyFooStruct) -> Bar (MyBarStruct) -> X (Float)" and 'To' is "Foo (MyFooStruct) -> Bar (MyBarStruct) -> Y (Float)"
	// then we'll create an IDT for ALL instances of MyBarStruct that remaps "X (Float)" to "Y (Float)" instead of only remapping the full path.
	const UObject* Owner = UE::FPropertyBagRepository::Get().FindInstanceForDataObject(Instances[0]);
	UStruct* BaseStruct = Owner->GetClass();
	int32 StructIndex = GetLastSharedStructSegment(FromPathNames[0], ToPathNames[0], BaseStruct);

	UE::FPropertyPathName SrcPath;
	UE::FPropertyPathName DstPath;
	for (int32 SegmentIndex = StructIndex + 1; SegmentIndex < FromPathNames[0].GetSegmentCount() || SegmentIndex < ToPathNames[0].GetSegmentCount(); ++SegmentIndex)
	{
		if (SegmentIndex < ToPathNames[0].GetSegmentCount())
		{
			DstPath.Push(ToPathNames[0].GetSegment(SegmentIndex));
		}
		if (SegmentIndex < FromPathNames[0].GetSegmentCount())
		{
			SrcPath.Push(FromPathNames[0].GetSegment(SegmentIndex));
		}
	}

	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetField(TEXT("src"), SrcPath.ToJsonValue());
	Params->SetField(TEXT("dst"), DstPath.ToJsonValue());
	UE::FInstanceDataTransforms::Get().WriteInstanceDataTransform(*BaseStruct, TEXT("RedirectProperty"), Params);
	TObjectPtr<UObject> OwnerObjectPtr = const_cast<UObject*>(Owner);

	// this will likely trigger a IDO reinstance which will cause a details panel refresh for the new object!
	UE::FInstanceDataTransforms::Get().PatchInstanceDataObject(Instances[0], OwnerObjectPtr);
}

void FInstanceDataObjectFixupPanel::OnRedirectProperty(FPropertyPath From, FPropertyPath To)
{
	RedirectProperty(From, To);
}

bool FInstanceDataObjectFixupPanel::PropertyNeedsRedirect(const FPropertyPath& Path) const
{
	if (Path.GetLeafMostProperty().Property->HasAnyPropertyFlags(CPF_SkipSerialization))
	{
		return false;
	}

	if (!IsPathOverridden(Instances[0], Path))
	{
		return false;
	}

	FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
	TGuardValue<bool> ScopedImpersonateProperties(SerializeContext->bImpersonateProperties, true);
	TArray<UE::FPropertyPathName> PathNames = Path.ToPropertyPathName();
	if (PathNames.Num() != 1)
	{
		return false;
	}

	const UObject* Owner = UE::FPropertyBagRepository::Get().FindInstanceForDataObject(Instances[0]);
	return UE::FPropertyBagRepository::Get().RequiresFixup(Owner, PathNames[0]);
}

const FPropertyPath& FInstanceDataObjectFixupPanel::GetOriginalPath(const FPropertyPath& Path) const
{
	if (const FRevertInfo* Found = RevertInfo.Find(Path))
	{
		return Found->OriginalPath;
	}
	return Path;
}

void FInstanceDataObjectFixupPanel::MarkForDelete(const FPropertyPath& CurrentPath)
{
	FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
	TGuardValue<bool> ScopedImpersonateProperties(SerializeContext->bImpersonateProperties, true);
	TArray<UE::FPropertyPathName> srcPathNames = CurrentPath.ToPropertyPathName();

	if (srcPathNames.Num() != 1)
	{
		ensureMsgf(false, TEXT("out of subobjects is not supported yet!"));
		return;
	}
	const UObject* Owner = UE::FPropertyBagRepository::Get().FindInstanceForDataObject(Instances[0]);
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetField(TEXT("src"), srcPathNames[0].ToJsonValue());
	UE::FInstanceDataTransforms::Get().WriteInstanceDataTransform(*Owner->GetClass(), TEXT("RemoveProperty"), Params);
	TObjectPtr<UObject> OwnerObjectPtr = const_cast<UObject*>(Owner);
	UE::FInstanceDataTransforms::Get().PatchInstanceDataObject(Instances[0], OwnerObjectPtr);
}

void FInstanceDataObjectFixupPanel::OnMarkForDelete(FPropertyPath Path)
{
	MarkForDelete(Path);
}

#undef LOCTEXT_NAMESPACE
