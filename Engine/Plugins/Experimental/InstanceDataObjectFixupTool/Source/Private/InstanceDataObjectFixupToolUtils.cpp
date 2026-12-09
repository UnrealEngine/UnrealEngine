// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstanceDataObjectFixupToolUtils.h"
#include "Component.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "UObject/PropertyBagRepository.h"

#define LOCTEXT_NAMESPACE "InstanceDataObjectFixupToolUtils"


TObjectPtr<UObject> UE::InstanceDataObjectFixupTool::Utils::GetInstanceDataObjectFromSelectedClassPath(const FTopLevelAssetPath& ClassPath,
	TObjectPtr<UObject>* OutOwner)
{
	const UClass* LoadedClass = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), nullptr, ClassPath.ToString()));

	const UObject* FoundInstance = FPropertyBagRepository::Get().FindFirstInstanceThatNeedsFixup(LoadedClass);

	if (OutOwner)
	{
		*OutOwner = const_cast<UObject*>(FoundInstance);
	}

	return FoundInstance ? FPropertyBagRepository::Get().FindInstanceDataObject(FoundInstance) : nullptr;
}

void UE::InstanceDataObjectFixupTool::Utils::ApplyTransforms(const TWeakPtr<TMap<FTopLevelAssetPath, FInstanceDataTransformSet>>& StagedTransformsWeak,
	UObject*& IDO, TNotNull<UObject*> Owner)
{
	const TSharedPtr StagedTransforms = StagedTransformsWeak.Pin();

	if (StagedTransforms == nullptr)
	{
		return;
	}

	for (const TPair<FTopLevelAssetPath, FInstanceDataTransformSet>& TransformPair : *StagedTransforms)
	{
		FInstanceDataTransformSet TransformSet = TransformPair.Value;
		IDO = FInstanceDataTransforms::Get().ApplyTransformSet(TransformPair.Value, IDO, Owner);
	}
}

bool UE::InstanceDataObjectFixupTool::Utils::ContainsPath(const FTopLevelAssetPath& Parent, const FTopLevelAssetPath& Candidate)
{
	const FString ParentPackage = Parent.GetPackageName().ToString();
	const FString CandidatePackage = Candidate.GetPackageName().ToString();

	return CandidatePackage.StartsWith(ParentPackage, ESearchCase::IgnoreCase);
}

bool UE::InstanceDataObjectFixupTool::Utils::Snapshot::IsASnapshot(const UObject* Instance)
{
	return Instance->HasAllFlags(FlagsToAdd);
}

void UE::InstanceDataObjectFixupTool::Utils::UpdateTedsIdoAlertColumn(
	Editor::DataStorage::ICoreProvider* Storage,
	Editor::DataStorage::RowHandle Row,
	const uint32 InstanceWithIdoCount
)
{
	using namespace Editor::DataStorage;
	const FText AlertMessagePattern = LOCTEXT("UnknownPropertiesAlertMessage",
		"Unknown properties found in {InstanceCount} {InstanceCount}|plural(one=instance, other=instances).");

	FFormatNamedArguments AlertMessageArgs;
	AlertMessageArgs.Add(TEXT("InstanceCount"), InstanceWithIdoCount);

	const FText AlertMessage = FText::Format(AlertMessagePattern, AlertMessageArgs);

	static FName AlertName("UnknownPropertiesAlert");

	Alerts::AddAlert(*Storage, Row, AlertName, AlertMessage, Columns::FAlertColumnType::Warning);
}

UObject* UE::InstanceDataObjectFixupTool::Utils::GetOwningObjectForPlaceholder(TNotNull<const UObject*> PlaceholderObject)
{
	if (const verse::entity* PlaceholderEntity = Cast<verse::entity>(PlaceholderObject))
	{
		return PlaceholderEntity->GetParentNative();
	}

	if (const verse::component* PlaceholderComponent = Cast<verse::component>(PlaceholderObject))
	{
		return PlaceholderComponent->GetEntity();
	}

	for (UObject* Outer = PlaceholderObject->GetOuter(); Outer; Outer = Outer->GetOuter())
	{
		if (Outer->IsA<verse::entity>() 
			|| Outer->IsA<verse::component>() 
			|| Outer->IsA<AActor>()		
			|| Outer->IsAsset())
		{
			return Outer;
		}
	}

	return nullptr;
}

AActor* UE::InstanceDataObjectFixupTool::Utils::GetOwningActorForPlaceholder(TNotNull<const UObject*> PlaceholderObject)
{
	return Cast<AActor>(GetOwningObjectForPlaceholder(PlaceholderObject));
}

#undef LOCTEXT_NAMESPACE
