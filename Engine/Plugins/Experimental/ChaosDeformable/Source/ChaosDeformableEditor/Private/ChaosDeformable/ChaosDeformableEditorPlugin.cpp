// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "ChaosDeformable/Asset/AssetDefinition_DeformableAsset.h"
#include "ChaosDeformable/Asset/DeformableAssetTemplateRewrite.h"
#include "ChaosDeformable/Asset/DeformableAssetThumbnailRenderer.h"
#include "ChaosDeformable/Asset/DeformableDataflowSimulationVisualization.h"
#include "ChaosDeformable/Asset/DeformableSKMClothingAssetFactory.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosClothAsset/ClothAssetTemplateUtils.h"
#include "Dataflow/AssetDefinition_DataflowAsset.h"
#include "Dataflow/DataflowTemplateRegistry.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include "Editor/DeformableEditorStyle.h"
#include "Textures/SlateIcon.h"
#include "ThumbnailRendering/ThumbnailManager.h"

#define LOCTEXT_NAMESPACE "DeformableEditor"

using namespace UE::Chaos::Deformable;

TOptional<FChaosDeformableEditorStyle> FChaosDeformableEditorStyle::Singleton;

namespace UE::Chaos::Deformable::Private
{
	/** Lets the Skeletal Mesh editor create UDeformableSKMClothingAsset clothing data from a Deformable Asset. */
	static UE::Chaos::Deformable::TClothingAssetFactoryProvider<UDeformableSKMClothingAssetFactory> DeformableClothingAssetFactoryProvider;
}

/** Editor module for the ChaosDeformable plugin. */
class FChaosDeformableEditorModule final : public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface

private:
	// Handle returned by RegisterDataflowAssetMenus; used to unregister on shutdown.
	FDelegateHandle DataflowMenusHandle;
};

void FChaosDeformableEditorModule::StartupModule()
{
	FChaosDeformableEditorStyle::Get();

	if (GIsEditor && !IsRunningCommandlet())
	{
		/*EditorCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("ChaosDeformable.ImportFile"),
			TEXT("Creates a DeformableAsset from the input file"),
			FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FChaosDeformableCommands::ImportFile),
			ECVF_Default
		));

		EditorCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("ChaosDeformable.FindQualifyingTetrahedra"),
			TEXT("From the selected actor's deformable components, prints indices of tetrahedra matching our search criteria. "
				"Use arg 'MinVol <value>' to specify a minimum tet volume; "
				"use arg 'MaxAR <value>' to specify a maximum aspect ratio; "
				"use 'XCoordGT <value>', 'YCoordGT <value>', 'ZCoordGT <value>' to select tets with all vertices greater than the specified value; "
				"use 'XCoordLT <value>', 'YCoordLT <value>', 'ZCoordLT <value>' to select tets with all vertices less than the specified value; "
				"use 'HideTets' to add indices to the deformable component's list of tets to skip drawing."),
			FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FChaosDeformableCommands::FindQualifyingTetrahedra),
			ECVF_Default
		));*/
	}

	// register details customization
	/*
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyModule.RegisterCustomClassLayout(
		ADeformableCollisionsActor::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FDeformableInterfaceDetails::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(
		ADeformableConstraintsActor::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FDeformableInterfaceDetails::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(
		ADeformableSolverActor::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FDeformableInterfaceDetails::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(
		ADeformableActor::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FDeformableInterfaceDetails::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(
		UDeformablePhysicsComponent::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FDeformableInterfaceDetails::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(
		UDeformableSolverComponent::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FDeformableInterfaceDetails::MakeInstance));
	*/

	UE::Dataflow::FDataflowSimulationVisualizationRegistry::GetInstance().RegisterVisualization(MakeUnique<FDeformableDataflowSimulationVisualization>());

	const FSlateIcon DeformableAssetIcon("ChaosDeformableEditorStyle", "ClassThumbnail.DeformableAsset");

	// Folder pickup for deformable-specific templates landed in /ChaosDeformable/Templates.
	FDataflowTemplateRegistry::Get().RegisterTemplateFolder(UDeformableAsset::StaticClass(),
		{ TEXT("/ChaosDeformable/Templates"), DeformableAssetIcon });

	// Inherit cloth's four templates so deformable's picker offers Empty/StaticMesh/SkelMesh/USD cloth.
	UE::Chaos::ClothAsset::RegisterClothAssetTemplates(UDeformableAsset::StaticClass());

	// Inherit flesh's templates so deformable's picker also offers the flesh dataflow templates.
	FDataflowTemplateRegistry::Get().RegisterTemplateFolder(UDeformableAsset::StaticClass(),
		{ TEXT("/ChaosFlesh/Templates"), FSlateIcon("ChaosFleshEditorStyle", "ClassThumbnail.FleshAsset") });

	UE::Chaos::Deformable::ValidateTemplateTypeNames();

	DataflowMenusHandle = UE::DataflowAssetDefinitionHelpers::RegisterDataflowAssetMenus(UDeformableAsset::StaticClass());

	UThumbnailManager::Get().RegisterCustomRenderer(UDeformableAsset::StaticClass(), UDeformableAssetThumbnailRenderer::StaticClass());

	// Let the Skeletal Mesh editor create deformable clothing data from a Deformable Asset
	IModularFeatures::Get().RegisterModularFeature(IClothingAssetFactoryProvider::FeatureName, &UE::Chaos::Deformable::Private::DeformableClothingAssetFactoryProvider);
}

void FChaosDeformableEditorModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(IClothingAssetFactoryProvider::FeatureName, &UE::Chaos::Deformable::Private::DeformableClothingAssetFactoryProvider);
	if (UObjectInitialized())
	{
		UThumbnailManager::Get().UnregisterCustomRenderer(UDeformableAsset::StaticClass());
	}
	UE::DataflowAssetDefinitionHelpers::UnregisterDataflowAssetMenus(DataflowMenusHandle);
	UE::Dataflow::FDataflowSimulationVisualizationRegistry::GetInstance().DeregisterVisualization(FDeformableDataflowSimulationVisualization::Name);
}

IMPLEMENT_MODULE(FChaosDeformableEditorModule, ChaosDeformableEditor)

#undef LOCTEXT_NAMESPACE
