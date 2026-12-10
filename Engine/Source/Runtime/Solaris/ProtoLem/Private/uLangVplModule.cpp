// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "uLangVplModule.h"
#include "VplStyle.h"
#include "SVplWidget.h"
#include "SVplHost.h"
#include "VplModel.h"
#include "ULangUEUtils.h"
#include "VplModel.h"
#include "IVplIde.h"
#include "VplModel.h"
#include "SVstTreeWidget.h"
#include "VersaTilesIde.h"
#include "ISolarisIde.h"
#include "Framework/MetaData/DriverMetaData.h"
#include "ULangUE.h"

/* FULangVplModule
 ******************************************************************************/

class FULangVplModule : public IULangVplModule
{    
	TSharedPtr<ISolarisIde> DevEnv;

public:
	void StartupModule() override
	{
#if WITH_EDITOR
		if (!ensureMsgf(uLang::IsInitialized(), TEXT("`uLang` has not yet been initialized; this should have happened already by `Solaris::StartupModule`!")))
		{
			uLangUE::Initialize();
		}
#else  // If running Visual Verse standalone
		if (!uLang::IsInitialized())
		{
			uLang::SSystemParams uLangSysParams = {ULANG_API_VERSION, &malloc, &realloc, &free, &FULangVplModule::OnULangAssert};
			uLang::Initialize(uLangSysParams);
		}
#endif	  // WITH_EDITOR

		FVplStyle::Initialize();
	}

	void ShutdownModule() override
    {
        FVplStyle::Shutdown();
    }

	TSharedRef<IVersaTilesIde> MakeVplIdeWidget(const uLang::CUTF8String& ProjectFilePath, const uLang::CUTF8String& Document, const uLang::EVersaTilesIdeLayout InDisplayType, const TSharedRef<SDockTab>& ConstructUnderMajorTab, const FVisualVerseBuildDelegates& Config, const TSharedPtr<SWindow> ConstructUnderWindow) override
	{
		VersaTilesIde = SNew(SVersaTilesIde, ProjectFilePath, Document, InDisplayType, ConstructUnderMajorTab, Config).AddMetaData(FDriverMetaData::Id(IVersaTilesIde::VisualVerseIDEName)).ConstructUnderWindow(ConstructUnderWindow);
		return VersaTilesIde.ToSharedRef();
	}

	TSharedRef<IVplHost> MakeVplWidget(const TSharedRef<ISolIdeDataSource>& DataSource) override
	{
		TSharedRef<Verse::CVplModel> VplModel = FindOrAddModel_ForDataSource(DataSource);

		FVplHostSchemaConfig DefaultVplConfig;
		return CreateNewVplHost(VplModel, DataSource->GetOwningEnvironment(), DefaultVplConfig);
	}

	TSharedRef<SWidget> MakeVstTreeWidget(const TSharedRef<ISolIdeDataSource>& DataSource) override
	{
		TSharedRef<Verse::CVplModel> VplModel = FindOrAddModel_ForDataSource(DataSource);

		FVplHostSchemaConfig DefaultVplConfig;
		return CreateNewVstTreeWidget(VplModel)->AsWidget();
	}

	TSharedRef<IVstTreeView> MakeVstTree(const TSharedRef<ISolIdeDataSource>& DataSource) override
	{
		TSharedRef<Verse::CVplModel> VplModel = FindOrAddModel_ForDataSource(DataSource);

		FVplHostSchemaConfig DefaultVplConfig;
		return CreateNewVstTreeWidget(VplModel);
	}

	virtual TSharedRef<ICodeOutliner> MakeCodeOutliner(const TSharedPtr<ISolIdeDataSource>& DataSource, const Verse::Vst::TNodePtr<Verse::Vst::Project>& ProjectVst, const TSharedRef<FVersaTileSourceControlHelpers>& InSourceControlHelper, FOnVerseExplorerSelected InOnSelected, FOnVstNodeRequested InOnVstNodeRequested, const ECodeOutlinerViewType InView) override
	{
		TSharedPtr<Verse::CVplModel> VplModel = nullptr;
		if (DataSource.IsValid())
		{
			VplModel = FindOrAddModel_ForDataSource(DataSource.ToSharedRef());
		}

		FVplHostSchemaConfig DefaultVplConfig;
		return CreateNewCodeOutlinerWidget(VplModel, ProjectVst, InSourceControlHelper, InOnSelected, InOnVstNodeRequested, InView);
	}

	static uLang::EErrorAction OnULangAssert(uLang::EAssertSeverity Severity, const char* ExprText, const char* FileText, int32_t Line, const char* Format, ...)
	{
		return (Severity == uLang::EAssertSeverity::Fatal || FPlatformMisc::IsDebuggerPresent())
			? uLang::EErrorAction::Break
			: uLang::EErrorAction::Continue;
	}

	void SetDevEnv(const TSharedRef<ISolarisIde> InDevEnv) override
	{
		DevEnv = InDevEnv;
	}

	virtual TSharedPtr<ISolarisIde> GetDevEnv() override 
	{
		return DevEnv; 
	}

	TSharedRef<Verse::CVplModel> FindOrAddModel_ForDataSource(const TSharedRef<ISolIdeDataSource>& DataSource) override
	{
		for (auto ModelIt = ActiveModels.CreateIterator(); ModelIt; ++ModelIt)
		{
			if (ModelIt->IsValid() && ModelIt->Pin()->GetDataSource() == DataSource)
			{
				return ModelIt->Pin().ToSharedRef();
			}
		}

		TSharedRef<Verse::CVplModel> NewModel = MakeShared<Verse::CVplModel>(DataSource);
		ActiveModels.Add(NewModel);

		return NewModel;
	}

	void BlockDirectoryWatcher(const bool bBlock) override
	{
		if (VersaTilesIde.IsValid())
		{
			VersaTilesIde->BlockDirectoryWatcher(bBlock);
		}
	}

	void OnAllModuleLoadingPhasesComplete()
	{
#if WITH_EDITOR
		if (VersaTilesIde.IsValid())
		{
			VersaTilesIde->NotifyEditorLoadingComplete(true);
		}
#endif
	}

private: 
	TArray<TWeakPtr<Verse::CVplModel>> ActiveModels;
	TSharedPtr<SVersaTilesIde> VersaTilesIde;
};

IMPLEMENT_MODULE(FULangVplModule, ProtoLem)

