// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosRigidAssetEditorModule.h"
#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "ContentBrowserModule.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowAttachment.h"
#include "DataflowRendering.h"
#include "Dataflow/DataflowRenderingFactory.h"
#include "Features/IModularFeatures.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Framework/Notifications/NotificationManager.h"
#include "PhysicsAssetDataflowAttachment.h"
#include "DataflowEditBodyShapesTool.h"
#include "Dataflow/DataflowToolRegistry.h"
#include "EditBodyShapesNode.h"
#include "PhysicsAssetStateRenderableType.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "ChaosRigidAssetEditorModule"

IMPLEMENT_MODULE(FChaosRigidAssetEditorModule, ChaosRigidAssetEditor);

namespace UE::Chaos::RigidAsset::Private
{
	/** The shape editing tool binds no hotkeys of its own. */
	class FEditBodyShapesToolActionCommands : public UE::Dataflow::FDataflowToolRegistry::IDataflowToolActionCommands
	{
	public:

		virtual void UnbindActiveCommands(const TSharedPtr<FUICommandList>& UICommandList) const override
		{
		}

		virtual void BindCommandsForCurrentTool(const TSharedPtr<FUICommandList>& UICommandList, UInteractiveTool* Tool) const override
		{
		}
	};
}

bool GRigidAssetModuleOverridePhysicsAssetEditor = false;
static FAutoConsoleVariableRef GRigidAssetModuleOverridePhysicsAssetEditorCVar(
	TEXT("p.rigidasset.enableeditoroverride"),
	GRigidAssetModuleOverridePhysicsAssetEditor,
	TEXT("Whether to enable the editor override for physics asset such that physics assets using dataflow will no longer open in the base physics asset editor, preferring the dataflow editor instead"));

/** 
 * Override for physics asset editor to instead route to the dataflow editor if there
 * is a dataflow attachment present in the asset.
 */
class FDataflowPhysicsAssetEditorOverride : public IPhysicsAssetEditorOverride
{
public:

	virtual ~FDataflowPhysicsAssetEditorOverride() = default;

	bool OpenAsset(UPhysicsAsset* InAsset) override;
};

UPhysicsAssetDataflowAttachment* GetDataflowAttachment(IInterface_AssetUserData* UserDataHolder)
{
	if(!UserDataHolder)
	{
		return nullptr;
	}

	return UserDataHolder->GetAssetUserData<UPhysicsAssetDataflowAttachment>();
}

void SpawnEditorFor(UPhysicsAsset* InAsset)
{
	UDataflowAttachment* Attachment = GetDataflowAttachment(InAsset);
	if(Attachment)
	{
		if(!Attachment->GetDataflowInstance().GetDataflowAsset())
		{
			Attachment->GetDataflowInstance().SetDataflowAsset(Cast<UDataflow>(UE::DataflowAssetDefinitionHelpers::NewOrOpenDataflowAsset(InAsset)));
		}

		if(!Attachment->GetDataflowInstance().GetDataflowAsset())
		{
			// User opted to not create a dataflow
			FNotificationInfo NotifyInfo(NSLOCTEXT("RigidAssetEditorModule", "NoDataflow", "No Dataflow asset available to edit."));
			NotifyInfo.ExpireDuration = 5.0f;
			FSlateNotificationManager::Get().AddNotification(NotifyInfo);
		}
		else
		{
			UAssetEditorSubsystem* const AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();

			UDataflowEditor* const AssetEditor = NewObject<UDataflowEditor>(AssetEditorSubsystem, NAME_None, RF_Transient);
			AssetEditor->RegisterToolCategories({ "General" });
			const TSubclassOf<AActor> ActorClass = StaticLoadClass(AActor::StaticClass(), nullptr, TEXT("/ChaosRigidAsset/BP_PhysicsAssetPreview.BP_PhysicsAssetPreview_C"), nullptr, LOAD_None, nullptr);

			AssetEditor->Initialize({ GetDataflowAttachment(InAsset) }, ActorClass);
		}
	}
}

void FChaosRigidAssetEditorModule::StartupModule()
{
	EditorFeature = MakeUnique<FDataflowPhysicsAssetEditorOverride>();

	IModularFeatures::Get().RegisterModularFeature(IPhysicsAssetEditorOverride::ModularFeatureName, EditorFeature.Get());

	UE::Dataflow::FRenderingFactory::GetInstance()->RegisterCallbacks(MakeUnique<UE::Chaos::RigidAsset::FAggregateGeometryGeomRenderCallbacks>());
	UE::Dataflow::FRenderingFactory::GetInstance()->RegisterCallbacks(MakeUnique<UE::Chaos::RigidAsset::FBoneSelectionRenderCallbacks>());
	UE::Dataflow::FRenderingFactory::GetInstance()->RegisterCallbacks(MakeUnique<UE::Chaos::RigidAsset::FPhysAssetStateRenderCallbacks>());

	// Draws the asset state's bodies as translucent solids over the skeletal mesh. Nodes that output
	// a state reach this by declaring no render type of their own.
	UE::Chaos::RigidAsset::RegisterPhysicsAssetStateRenderableTypes();

	FDataflowAttachmentFactory::Get().Register(UPhysicsAsset::StaticClass()->GetFName(), [](UObject* Owner) { return NewObject<UPhysicsAssetDataflowAttachment>(Owner); });
	DataflowMenusHandle = UE::DataflowAssetDefinitionHelpers::RegisterDataflowAssetMenus(UPhysicsAsset::StaticClass());

	// Has to happen here: FDataflowEditorCommandsImpl::RegisterCommands walks the registry once and
	// builds a UI command per entry, so a tool registered later never gets a button.
	UE::Dataflow::FDataflowToolRegistry::Get().AddNodeToToolMapping(
		FDataflowEditBodyShapes::StaticType(),
		NewObject<UDataflowEditBodyShapesToolBuilder>(),
		MakeShared<const UE::Chaos::RigidAsset::Private::FEditBodyShapesToolActionCommands>(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
		LOCTEXT("AddEditBodyShapesNodeButtonText", "Edit Body Shapes"),
		FName("General"),
		// Lets the toolbar button drop a node straight onto an upstream State output.
		FName("FPhysicsAssetDataflowState"),
		FName("State"));
}

void FChaosRigidAssetEditorModule::ShutdownModule()
{
	UE::Dataflow::FDataflowToolRegistry::Get().RemoveNodeToToolMapping(FDataflowEditBodyShapes::StaticType());

	IModularFeatures::Get().UnregisterModularFeature(IPhysicsAssetEditorOverride::ModularFeatureName, EditorFeature.Get());
	EditorFeature = nullptr;

	UE::Dataflow::FRenderingFactory::GetInstance()->DeregisterCallbacks(UE::Chaos::RigidAsset::FPhysAssetStateRenderCallbacks::StaticGetRenderKey());
	UE::Dataflow::FRenderingFactory::GetInstance()->DeregisterCallbacks(UE::Chaos::RigidAsset::FBoneSelectionRenderCallbacks::StaticGetRenderKey());
	UE::Dataflow::FRenderingFactory::GetInstance()->DeregisterCallbacks(UE::Chaos::RigidAsset::FAggregateGeometryGeomRenderCallbacks::StaticGetRenderKey());

	UE::DataflowAssetDefinitionHelpers::UnregisterDataflowAssetMenus(DataflowMenusHandle);
}

bool FDataflowPhysicsAssetEditorOverride::OpenAsset(UPhysicsAsset* InAsset)
{
	if(!GRigidAssetModuleOverridePhysicsAssetEditor)
	{
		return false;
	}

	UDataflowAttachment* Attachment = GetDataflowAttachment(InAsset);
	if(Attachment)
	{
		SpawnEditorFor(InAsset);

		return true;
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
