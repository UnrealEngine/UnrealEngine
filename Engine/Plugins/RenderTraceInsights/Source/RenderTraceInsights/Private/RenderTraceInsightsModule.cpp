// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderTraceInsightsModule.h"
#include "Modules/ModuleManager.h"
#include "Features/IModularFeatures.h"
#include "Framework/Docking/LayoutExtender.h"
#include "Framework/Docking/TabManager.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h"
#include "Insights/IUnrealInsightsModule.h"
#include "RenderTraceExportCommand.h"
#include "SRenderTraceMaterialProxyView.h"
#include "SRenderTraceMaterialUpdateView.h"
#include "SRenderTraceUniformBufferView.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "RenderTraceInsightsModule"

namespace UE
{
namespace RenderTraceInsights
{

static const FName UniformBufferTabID(TEXT("RenderTraceUniformBuffers"));
static const FName MaterialProxyTabID(TEXT("RenderTraceMaterialProxies"));
static const FName MaterialUpdateTabID(TEXT("RenderTraceMaterialUpdates"));

FRenderTraceInsightsModule& FRenderTraceInsightsModule::Get()
{
	return FModuleManager::LoadModuleChecked<FRenderTraceInsightsModule>("RenderTraceInsights");
}

void FRenderTraceInsightsModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
	IModularFeatures::Get().RegisterModularFeature(UE::Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);

	IUnrealInsightsModule& InsightsModule = FModuleManager::LoadModuleChecked<IUnrealInsightsModule>(TEXT("TraceInsights"));
	InsightsModule.OnRegisterMajorTabExtension(FInsightsManagerTabs::TimingProfilerTabId).AddRaw(this, &FRenderTraceInsightsModule::RegisterTimingProfilerTabs);

	ExportCommand = MakeShared<FRenderTraceExportCommand>();
	InsightsModule.RegisterComponent(ExportCommand);
}

void FRenderTraceInsightsModule::ShutdownModule()
{
	if (IUnrealInsightsModule* InsightsModule = FModuleManager::GetModulePtr<IUnrealInsightsModule>(TEXT("TraceInsights")))
	{
		InsightsModule->OnRegisterMajorTabExtension(FInsightsManagerTabs::TimingProfilerTabId).RemoveAll(this);
		InsightsModule->UnregisterComponent(ExportCommand);
	}
	ExportCommand.Reset();

	if (const TSharedPtr<FTabManager> TabManager = TimingProfilerTabManager.Pin())
	{
		for (const FName& TabID : { UniformBufferTabID, MaterialProxyTabID, MaterialUpdateTabID })
		{
			if (const TSharedPtr<SDockTab> Tab = TabManager->FindExistingLiveTab(FTabId(TabID)))
			{
				Tab->RequestCloseTab();
			}
			TabManager->UnregisterTabSpawner(TabID);
		}
	}

	IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
	IModularFeatures::Get().UnregisterModularFeature(UE::Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);
}

void FRenderTraceInsightsModule::RegisterTimingProfilerTabs(FInsightsMajorTabExtender& Extender)
{
	TimingProfilerTabManager = Extender.GetTabManager();

	FMinorTabConfig& UniformBufferTab = Extender.AddMinorTabConfig();
	UniformBufferTab.TabId = UniformBufferTabID;
	UniformBufferTab.TabLabel = LOCTEXT("UniformBuffersTab", "Uniform Buffers");
	UniformBufferTab.TabTooltip = LOCTEXT("UniformBuffersTabTooltip", "Uniform buffer instances recorded by the MaterialCache render trace channel.");
	UniformBufferTab.TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search");
	UniformBufferTab.WorkspaceGroup = Extender.GetWorkspaceGroup();
	UniformBufferTab.OnSpawnTab = FOnSpawnTab::CreateRaw(this, &FRenderTraceInsightsModule::SpawnUniformBufferTab);

	FMinorTabConfig& MaterialProxyTab = Extender.AddMinorTabConfig();
	MaterialProxyTab.TabId = MaterialProxyTabID;
	MaterialProxyTab.TabLabel = LOCTEXT("MaterialProxiesTab", "Material Proxies");
	MaterialProxyTab.TabTooltip = LOCTEXT("MaterialProxiesTabTooltip", "Material render proxy instances recorded by the MaterialCache render trace channel.");
	MaterialProxyTab.TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search");
	MaterialProxyTab.WorkspaceGroup = Extender.GetWorkspaceGroup();
	MaterialProxyTab.OnSpawnTab = FOnSpawnTab::CreateRaw(this, &FRenderTraceInsightsModule::SpawnMaterialProxyTab);

	FMinorTabConfig& MaterialUpdateTab = Extender.AddMinorTabConfig();
	MaterialUpdateTab.TabId = MaterialUpdateTabID;
	MaterialUpdateTab.TabLabel = LOCTEXT("MaterialUpdatesTab", "Material Updates");
	MaterialUpdateTab.TabTooltip = LOCTEXT("MaterialUpdatesTabTooltip", "Material updates recorded by the MaterialCache render trace channel.");
	MaterialUpdateTab.TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search");
	MaterialUpdateTab.WorkspaceGroup = Extender.GetWorkspaceGroup();
	MaterialUpdateTab.OnSpawnTab = FOnSpawnTab::CreateRaw(this, &FRenderTraceInsightsModule::SpawnMaterialUpdateTab);

	for (const FName& TabID : { UniformBufferTabID, MaterialProxyTabID, MaterialUpdateTabID })
	{
		Extender.GetLayoutExtender().ExtendLayout(FTimingProfilerTabs::LogViewID, ELayoutExtensionPosition::After, FTabManager::FTab(TabID, ETabState::ClosedTab));
	}
}

TSharedRef<SDockTab> FRenderTraceInsightsModule::SpawnUniformBufferTab(const FSpawnTabArgs& Args)
{
	const TSharedRef<SRenderTraceUniformBufferView> View = SNew(SRenderTraceUniformBufferView)
		.OnNavigate(FOnRenderTraceNavigate::CreateRaw(this, &FRenderTraceInsightsModule::Navigate));
	UniformBufferView = View;

	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			View
		];
}

TSharedRef<SDockTab> FRenderTraceInsightsModule::SpawnMaterialProxyTab(const FSpawnTabArgs& Args)
{
	const TSharedRef<SRenderTraceMaterialProxyView> View = SNew(SRenderTraceMaterialProxyView)
		.OnNavigate(FOnRenderTraceNavigate::CreateRaw(this, &FRenderTraceInsightsModule::Navigate));
	MaterialProxyView = View;

	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			View
		];
}

TSharedRef<SDockTab> FRenderTraceInsightsModule::SpawnMaterialUpdateTab(const FSpawnTabArgs& Args)
{
	const TSharedRef<SRenderTraceMaterialUpdateView> View = SNew(SRenderTraceMaterialUpdateView)
		.OnNavigate(FOnRenderTraceNavigate::CreateRaw(this, &FRenderTraceInsightsModule::Navigate));
	MaterialUpdateView = View;

	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			View
		];
}

void FRenderTraceInsightsModule::Navigate(const FRenderTraceLink& Link)
{
	if (Link.bIsTime)
	{
		if (UE::Insights::Timing::ITimingViewSession* TimingSession = TimingViewExtender.GetTimingProfilerSession())
		{
			TimingSession->SetAndCenterOnTimeMarker(Link.Time);
		}
		return;
	}

	const TSharedPtr<FTabManager> TabManager = TimingProfilerTabManager.Pin();
	if (!TabManager.IsValid())
	{
		return;
	}

	// Invoking the tab spawns the view if it isn't open yet, which sets the weak pointer below.
	TSharedPtr<SRenderTraceObjectView> View;
	switch (Link.Kind)
	{
	case ERenderTraceObjectKind::UniformBuffer:
		TabManager->TryInvokeTab(FTabId(UniformBufferTabID));
		View = UniformBufferView.Pin();
		break;
	case ERenderTraceObjectKind::MaterialProxy:
		TabManager->TryInvokeTab(FTabId(MaterialProxyTabID));
		View = MaterialProxyView.Pin();
		break;
	case ERenderTraceObjectKind::MaterialUpdate:
		TabManager->TryInvokeTab(FTabId(MaterialUpdateTabID));
		View = MaterialUpdateView.Pin();
		break;
	default:
		break;
	}

	if (View.IsValid())
	{
		View->SelectObject(Link.ID);
	}
}

} //namespace RenderTraceInsights
} //namespace UE

IMPLEMENT_MODULE(UE::RenderTraceInsights::FRenderTraceInsightsModule, RenderTraceInsights);

#undef LOCTEXT_NAMESPACE
