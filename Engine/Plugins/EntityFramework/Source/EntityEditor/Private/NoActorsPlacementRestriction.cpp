// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NoActorsPlacementRestriction.h"

#include "ActorFactories/ActorFactory.h"
#include "AssetRegistry/AssetData.h"
#include "Component.h"
#include "Components/AssetComponentHelpers.h"
#include "Editor.h"
#include "Editor/EditorFeatures.h"
#include "Engine/Texture.h"
#include "EntityPlacementFactory.h"
#include "Factories/AssetFactoryInterface.h"
#include "Internationalization/Text.h"
#include "Materials/MaterialInterface.h"
#include "Operations/DragAndDrop/CVars.h"
#include "Subsystems/PlacementSubsystem.h"
#include "UObject/NameTypes.h"
#include "UObject/UObjectHash.h"

#define LOCTEXT_NAMESPACE "NoActorsPlacementRestriction"

namespace UE::EntityEditor::Private
{
	static const FName PlacementRestrictionOwnerName("EntityEditor");

	static bool CanEntityFactoryPlace(const UPlacementSubsystem& Subsystem, const FAssetData& AssetData)
	{
		// UPlacementSubsystem outers the factory instances it registers and has no public list of them.
		bool bCanPlace = false;
		ForEachObjectWithOuterBreakable(&Subsystem, [&AssetData, &bCanPlace](UObject* Object)
		{
			if (Object->IsA<UEntityPlacementFactory>())
			{
				bCanPlace = CastChecked<IAssetFactoryInterface>(Object)->CanPlaceElementsFromAssetData(AssetData);
			}
			return !bCanPlace;
		}, EGetObjectsFlags::None);
		return bCanPlace;
	}

	// A Scene Graph component class, such as one dragged from a palette, which the PlaceComponentClass drop places as an entity.
	static bool IsComponentClass(const FAssetData& AssetData)
	{
		const UClass* AssetClass = AssetData.GetClass();
		const UClass* Class = AssetClass && AssetClass->IsChildOf<UClass>() ? Cast<UClass>(AssetData.FastGetAsset(/*bLoad*/ false)) : nullptr;
		return Class && Class->IsChildOf(verse::component::StaticClass());
	}

	// With no factory known yet, the placement counts as an actor unless an entity route takes the asset: the callers on
	// that path can pass asset data without registry tags, which actor factories can't be asked with.
	static bool PassesNoActorsRestriction(const FAssetData& AssetData, const UObject* Factory, FText& OutReason)
	{
		if (UE::Editor::Features::IsActorAuthoringEnabled())
		{
			return true;
		}

		bool bPlacesActor = false;
		if (Factory)
		{
			bPlacesActor = Factory->IsA<UActorFactory>();
		}
		else
		{
			const UPlacementSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr;
			const bool bUseDropOperations = UE::Editor::DataStorage::Operations::UseDropOperations();
			const bool bPlacesEntity = (Subsystem && CanEntityFactoryPlace(*Subsystem, AssetData))
				|| (bUseDropOperations && FAssetComponentHelpers::IsAssetComponentAssetClassPath(AssetData.AssetClassPath)
					&& FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(AssetData))
				|| (bUseDropOperations && IsComponentClass(AssetData));
			bPlacesActor = !bPlacesEntity;
		}

		if (bPlacesActor)
		{
			// Materials and textures only apply to a target here (entity meshes are not apply targets yet).
			const UClass* AssetClass = AssetData.GetClass();
			OutReason = AssetClass && (AssetClass->IsChildOf<UMaterialInterface>() || AssetClass->IsChildOf<UTexture>())
				? FText::Format(LOCTEXT("ApplyOnlyWithoutActorAuthoring", "'{0}' can only be dropped onto an actor mesh or surface."), FText::FromName(AssetData.AssetName))
				: FText::Format(LOCTEXT("NoActorsWithoutActorAuthoring", "'{0}' can't be placed: actors can't be placed while actor authoring is off."), FText::FromName(AssetData.AssetName));
		}
		return !bPlacesActor;
	}
}

namespace UE::EntityEditor
{
	void RegisterNoActorsPlacementRestriction()
	{
		if (UPlacementSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr)
		{
			Subsystem->RegisterPlacementRestriction(Private::PlacementRestrictionOwnerName,
				UPlacementSubsystem::FPlacementRestriction::CreateStatic(&Private::PassesNoActorsRestriction));
		}
	}

	void UnregisterNoActorsPlacementRestriction()
	{
		if (UPlacementSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr)
		{
			Subsystem->UnregisterPlacementRestriction(Private::PlacementRestrictionOwnerName);
		}
	}
}

#undef LOCTEXT_NAMESPACE
