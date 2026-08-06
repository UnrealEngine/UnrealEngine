// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeEditorModule.h"

#include "Features/IModularFeatures.h"
#include "IAnimNextEditorModule.h"
#include "IDetailsView.h"
#include "IWorkspaceEditorModule.h"
#include "IWorkspaceEditor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "RewindDebugger/UAFAnimNodeTraceModule.h"
#include "RewindDebugger/UAFAnimOpTrack.h"
#include "RewindDebugger/UAFAnimStructDebugProperties.h"
#include "RewindDebugger/UAFSequenceInfoTrack.h"
#include "UAFAnimNodeDescFactory.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescExDetails.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "RewindDebugger/UAFAnimNodeTrack.h"
#include "Styling/SlateIconFinder.h"
#include "UAF/AnimNodes/UAFBlendSpacePlayerNode.h"
#include "Styling/SlateIconFinder.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAFEditor/Private/Workspace/AnimNextWorkspaceEditorMode.h"

#define LOCTEXT_NAMESPACE "UAFAnimNodeEditorModule"

namespace
{
	FUAFAnimNodeTraceModule GUAFAnimNodeTraceModule;
	UE::UAF::Editor::FUAFAnimOpTrackCreator GUAFAnimOpTrackCreator;
	UE::UAF::Editor::FUAFSequenceInfoTrackCreator GUAFSequenceInfoTrackCreator;
	UE::UAF::Editor::FUAFAnimNodeTrackCreator GUAFAnimNodeTrackCreator;
}

namespace UE::UAF::AnimNodeEditor
{

void FModule::StartupModule()
{
	AnimSequenceClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFSequencePlayerNodeDesc, UAnimSequence>(
		[](UAnimSequence* AnimSequence)
			{
				FUAFSequencePlayerNodeDesc SequencePlayer;
				SequencePlayer.Sequence = AnimSequence;
				return SequencePlayer;
			});
	
	BlendSpaceClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFBlendSpacePlayerNodeDesc, UBlendSpace>(
		[](UBlendSpace* BlendSpace)
			{
				FUAFBlendSpacePlayerNodeDesc BlendSpacePlayer;
				BlendSpacePlayer.BlendSpace.SetConstantValue(BlendSpace);
				return BlendSpacePlayer;
			});
	
	UAFAnimTreeClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFAnimTreeNodeDesc, UUAFAnimTree>(
	[](UUAFAnimTree* Asset)
		{
			FUAFAnimTreeNodeDesc NodeDesc;
			NodeDesc.AnimTree = Asset;
			return NodeDesc;
		});

	Editor::IAnimNextEditorModule& AnimNextEditorModule = FModuleManager::Get().LoadModuleChecked<Editor::IAnimNextEditorModule>("UAFEditor");	
	AnimNextEditorModule.AddWorkspaceSupportedAssetClass(UUAFAnimTree::StaticClass()->GetClassPathName());
	
	Workspace::IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::Get().LoadModuleChecked<Workspace::IWorkspaceEditorModule>("WorkspaceEditor");
	// UAFAnimTree document editing setup
	{
		Workspace::FObjectDocumentArgs DocumentArgs;
		DocumentArgs.DocumentEditorMode = UAnimNextWorkspaceEditorMode::EM_AnimNextWorkspace;
		DocumentArgs.bShouldAutoDismissEditorMode = false;

		DocumentArgs.OnMakeDocumentWidget = Workspace::FOnMakeDocumentWidget::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext) -> TSharedRef<SWidget>
			{
				FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>( "PropertyEditor" );
				FDetailsViewArgs DetailsViewArgs;
				DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
				TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView( DetailsViewArgs );
				DetailsView->SetObject(InContext.Document.GetObject());
				return DetailsView;
			});

		DocumentArgs.OnGetTabIcon = Workspace::FOnGetTabIcon::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext) -> const FSlateBrush*
			{
				return FSlateIconFinder::FindIconForClass(UUAFSharedVariables::StaticClass()).GetIcon();
			});

		DocumentArgs.OnGetTabName = Workspace::FOnGetTabName::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext) -> FText
			{
				if (UUAFAnimTree* AnimTree = InContext.Document.GetTypedObject<UUAFAnimTree>())
				{
					return FText::FromName(AnimTree->GetFName());
				}
				else
				{
					return LOCTEXT("AnimTree_EmptyTabName", "Anim Tree");
				}
			});

		DocumentArgs.OnGetDocumentBreadcrumbTrail = Workspace::FOnGetDocumentBreadcrumbTrail::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext, TArray<TSharedPtr<Workspace::FWorkspaceBreadcrumb>>& OutBreadcrumbs)
			{
				if (UUAFAnimTree* AnimTree = InContext.Document.GetTypedObject<UUAFAnimTree>())
				{
					const TSharedPtr<Workspace::FWorkspaceBreadcrumb>& Crumb = OutBreadcrumbs.Add_GetRef(MakeShared<Workspace::FWorkspaceBreadcrumb>());
					
					Crumb->OnGetLabel = Workspace::FWorkspaceBreadcrumb::FOnGetBreadcrumbLabel::CreateLambda([AssetName = AnimTree->GetFName()]
						{
							return FText::FromName(AssetName);
						});

					Crumb->CanSave = Workspace::FWorkspaceBreadcrumb::FCanSaveBreadcrumb::CreateLambda([AnimTree]
						{
							return AnimTree->GetPackage()->IsDirty();
						}
					);
				}
			});

		UAFAnimTreeAssetPath = UUAFAnimTree::StaticClass()->GetClassPathName();
		WorkspaceEditorModule.RegisterObjectDocumentType(UAFAnimTreeAssetPath, DocumentArgs);
	}
	
	// Register UAFAnimNodeDescEx details customization with the Workspace
	WorkspaceEditorModule.OnRegisterWorkspaceDetailsCustomization().AddLambda(
		[](const TWeakPtr<Workspace::IWorkspaceEditor>& InWeakWorkspaceEditor, TSharedPtr<IDetailsView>& InDetailsView)
		{
			if (InDetailsView.IsValid())
			{
				InDetailsView->RegisterInstancedCustomPropertyTypeLayout(FUAFAnimNodeDescEx::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateLambda([InWeakWorkspaceEditor]
					{
						return FUAFAnimNodeDescExDetails::MakeInstance(InWeakWorkspaceEditor);
					}));
			}
		});
	
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertiesToUnregisterOnShutdown.Add(FUAFSequenceTraceInfo::StaticStruct()->GetFName());
	PropertyModule.RegisterCustomPropertyTypeLayout(
		PropertiesToUnregisterOnShutdown.Last(),
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<UE::UAF::Editor::FUAFSequenceTraceInfoCustomization>(); }));

	PropertiesToUnregisterOnShutdown.Add(FUAFAnimNodeDescEx::StaticStruct()->GetFName());
	PropertyModule.RegisterCustomPropertyTypeLayout(PropertiesToUnregisterOnShutdown.Last(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FUAFAnimNodeDescExDetails::MakeInstance));
	
	PropertiesToUnregisterOnShutdown.Add(FUAFAnimStructDebugProperties::StaticStruct()->GetFName());
	PropertyModule.RegisterCustomPropertyTypeLayout(
		PropertiesToUnregisterOnShutdown.Last(),
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<UE::UAF::Editor::FUAFAnimStructDebugPropertiesCustomization>(); }));


	IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &GUAFAnimNodeTraceModule);
	IModularFeatures::Get().RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFAnimOpTrackCreator);
	IModularFeatures::Get().RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFSequenceInfoTrackCreator);
	IModularFeatures::Get().RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFAnimNodeTrackCreator);
}

void FModule::ShutdownModule()
{
	if (Workspace::IWorkspaceEditorModule* WorkspaceEditorModule = static_cast<Workspace::IWorkspaceEditorModule*>(FModuleManager::Get().LoadModule(TEXT("WorkspaceEditor"))))
	{
		WorkspaceEditorModule->UnregisterObjectDocumentType(UAFAnimTreeAssetPath);
	}
	
	IModularFeatures::Get().UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFSequenceInfoTrackCreator);
	IModularFeatures::Get().UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFAnimOpTrackCreator);
	IModularFeatures::Get().UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFAnimNodeTrackCreator);
	IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &GUAFAnimNodeTraceModule);

	if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		for (const FName& PropertyName : PropertiesToUnregisterOnShutdown)
		{
			PropertyModule->UnregisterCustomPropertyTypeLayout(PropertyName);
		}
	}

	FUAFAnimNodeDataFactory::UnregisterAsset(AnimSequenceClassPath);
	FUAFAnimNodeDataFactory::UnregisterAsset(BlendSpaceClassPath);
	FUAFAnimNodeDataFactory::UnregisterAsset(UAFAnimTreeClassPath);
}
	
}

IMPLEMENT_MODULE(UE::UAF::AnimNodeEditor::FModule, UAFAnimNodeEditor);

#undef LOCTEXT_NAMESPACE